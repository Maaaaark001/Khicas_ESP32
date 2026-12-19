/* ce_screen.c - the CE "screen" on an ESP32-S3.
 *
 * KhiCAS draws into a 320x240 8-bit palette buffer (graphic.c writes lcd_Ram
 * directly) and then tells the LCD controller to scan it out. This file is that
 * controller: lcd_Ram is ordinary RAM, and whenever the shell calls
 * Bdisp_PutDisp_DD() / sync_screen() the buffer is expanded through lcd_Palette
 * into RGB565 and handed to the ST7789.
 *
 * The panel is mounted rotated (swap_xy), so its 240x320 glass presents a
 * 320x240 landscape surface - the same geometry as a TI CE, which is why the
 * shell needs no layout changes.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"

#include "esp_heap_caps.h"
#include "esp_memory_utils.h"
#include "esp_log.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_vendor.h"
#include "esp_lcd_panel_ops.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "sdkconfig.h"

#include "sys/lcd.h"
#include "ce_port.h"

/* lodepng wrapper (components/lodepng/kpng_wrap.cc). */
extern unsigned char *kpng_encode_palette8(
	const unsigned char *indices, unsigned width, unsigned height,
	const unsigned char *palette_rgb, unsigned ncolors,
	size_t *out_size, unsigned *err_out);

static const char *TAG = "ce_screen";

/* Space giac's glyph caches occupy directly after the framebuffer: main.cc:1337
 * lays tab11 at lcd_Ram + LCD_WIDTH_PX*LCD_HEIGHT_PX and tab16/tab15/tab36 right
 * after it, 256 entries of 11+16+15+36 bytes = 19 968 B. They must stay
 * contiguous (deletefast identifies a pool by pointer range), so the block below
 * is one allocation: framebuffer, glyph caches, then a canary. */
#define CE_GLYPH_TAIL (256 * (11 + 16 + 15 + 36))
#define CE_VRAM_TAIL  (CE_GLYPH_TAIL + 1024)

/* Rows per SPI transfer. A whole-screen blit is 153 600 B; sending it as 240
 * one-row transactions spends most of the time in per-transaction overhead, so
 * expand into a band buffer and send 32 rows at a time (8 bands per frame). */
#ifndef CONFIG_CE_LCD_SPI_FREQ_MHZ
#define CONFIG_CE_LCD_SPI_FREQ_MHZ 80
#endif
#ifndef CONFIG_CE_LCD_BAND_ROWS
#define CONFIG_CE_LCD_BAND_ROWS 16
#endif
#define CE_BAND_ROWS CONFIG_CE_LCD_BAND_ROWS

#define PIN_SCLK 12
#define PIN_MOSI 11
#define PIN_CS   10
#define PIN_DC    9
#define PIN_RST  14
#define PIN_BL   13
#define LCD_PCLK_HZ (CONFIG_CE_LCD_SPI_FREQ_MHZ * 1000 * 1000)

static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_io;
static SemaphoreHandle_t s_out_lock;
static SemaphoreHandle_t s_disp_lock;

/* The palette buffer the CE code draws into, the RGB565 band used to expand it,
 * and the palette itself. Internal SRAM when it fits (see alloc_screen_mem),
 * PSRAM otherwise. */
static uint8_t *s_vram;
static uint16_t *s_band;       /* two band buffers, used alternately (DMA is async) */
static int s_band_sel;
static uint16_t s_ce_pal[256];   /* raw CE palette written by KhiCAS (lcd_Palette) */
static uint16_t s_pal[256];      /* themed palette actually scanned out */
/* Last frame sent to the panel (PSRAM). ce_screen_flush() compares each band
 * band against it and only expands/transmits changed bands, so a keystroke
 * that edits one line no longer pays a full-frame SPI blit. */
static uint8_t *s_shadow;
static int s_force_full = 1;
static int s_backlight_on = 1;
static uint32_t s_idle_timeout_ms = 120000;
static ce_palette_hook_t s_palette_hook;
static ce_frame_hook_t s_frame_hook;
static void *s_frame_ctx;
static ce_overlay_hook_t s_overlay_hook;
static ce_menubar_hook_t s_menubar_hook;
static ce_menu_panel_hook_t s_menu_panel_hook;
static ce_menu_row_hook_t s_menu_row_hook;
static ce_menu_scrollbar_hook_t s_menu_scrollbar_hook;

/* The CE code writes through these as if they were fixed registers; they are
 * plain variables here and get their storage from ce_screen_init(). */
uint8_t *lcd_Ram;
uint16_t *lcd_Palette;

volatile uint32_t lcd_Control;
volatile uint32_t lcd_Timing0, lcd_Timing1, lcd_Timing2, lcd_Timing3;
volatile uint32_t lcd_UpBase, lcd_LpBase;
volatile uint8_t lcd_EnableInt, lcd_IntStatus, lcd_IntStatusMasked;

static void build_palette(void)
{
	/* The CE palette is a 7-bit RGB (2-3-2) ramp, as graphic.c documents: the
	 * index is rrgggbb, so red and blue have 2 bits and green has 3. Expand it to
	 * RGB565 once at boot; scaling red by /7 instead of /3 turns white into cyan
	 * (index 127 is the background, so the whole screen came out turquoise). */
	for (int i = 0; i < 128; i++) {
		int r = (i >> 5) & 0x3, g = (i >> 2) & 0x7, b = i & 0x3;

		s_ce_pal[i] = (uint16_t) (((r * 31 / 3) << 11) | ((g * 63 / 7) << 5) | (b * 31 / 3));
	}
	for (int i = 128; i < 256; i++)
		s_ce_pal[i] = s_ce_pal[i & 127];
	memcpy(s_pal, s_ce_pal, sizeof s_pal);
}

/* Rebuild the themed palette from the raw CE palette. Called under the screen
 * lock. If any entry changed, mark the whole panel dirty. */
static void refresh_palette(void)
{
	uint16_t out[256];

	if (s_palette_hook != NULL)
		s_palette_hook(s_ce_pal, out);
	else
		memcpy(out, s_ce_pal, sizeof out);
	if (memcmp(out, s_pal, sizeof out) != 0) {
		memcpy(s_pal, out, sizeof out);
		s_force_full = 1;
	}
}

/* The framebuffer is rewritten on every screen flush (76 800 palette lookups +
 * a full-screen SPI blit), and the four glyph/ALLOCSMALL pools at its tail are
 * touched by every gen allocation. Keep them in internal SRAM when it fits (it
 * does: ~108 KB of the ~290 KB free at boot) and fall back to PSRAM otherwise. */
static void *alloc_screen_mem(size_t n, uint32_t caps)
{
	void *p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | caps);

	if (p == NULL)
		p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | caps);
	return p;
}

esp_err_t ce_screen_init(void)
{
	esp_err_t err;

	/* giac does not allocate its glyph caches: main.cc:1337 points tab11 at
	 * lcd_Ram + LCD_WIDTH_PX*LCD_HEIGHT_PX and lays tab16/tab15/tab36 right after
	 * it (256 entries of 11+16+15+36 bytes = 19 968 B). On the CE the framebuffer
	 * sits in a large block so that tail is harmless; here it would run off the
	 * end of this allocation and corrupt the next heap block, which is exactly
	 * how the first session save died (tlsf align_up assert). Reserve it. */
	s_vram = alloc_screen_mem(LCD_SIZE_8BPP + CE_VRAM_TAIL, MALLOC_CAP_8BIT);
	/* DMA-capable internal RAM for the SPI band. */
	s_band = alloc_screen_mem(2 * LCD_WIDTH * CE_BAND_ROWS * sizeof(uint16_t), MALLOC_CAP_DMA);
	s_shadow = heap_caps_malloc(LCD_SIZE_8BPP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	if (s_vram == NULL || s_band == NULL || s_shadow == NULL) {
		ESP_LOGE(TAG, "no memory for the CE framebuffer");
		return ESP_ERR_NO_MEM;
	}
	s_force_full = 1;
	memset(s_vram, 0xFF, LCD_SIZE_8BPP);
	ce_screen_canary_paint();
	build_palette();
	if (s_out_lock == NULL)
		s_out_lock = xSemaphoreCreateMutex();
	if (s_disp_lock == NULL)
		s_disp_lock = xSemaphoreCreateMutex();

	/* The CE code reads these through sys/lcd.h; point them at the buffers. */
	lcd_Ram = s_vram;
	lcd_Palette = s_ce_pal;

	spi_bus_config_t bus = {
		.sclk_io_num = PIN_SCLK,
		.mosi_io_num = PIN_MOSI,
		.miso_io_num = -1,
		.quadwp_io_num = -1,
		.quadhd_io_num = -1,
		.max_transfer_sz = LCD_WIDTH * CE_BAND_ROWS * 2,
	};
	err = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "spi bus: %s", esp_err_to_name(err));
		return err;
	}

	esp_lcd_panel_io_spi_config_t io = {
		.cs_gpio_num = PIN_CS,
		.dc_gpio_num = PIN_DC,
		.spi_mode = 0,
		.pclk_hz = LCD_PCLK_HZ,
		.trans_queue_depth = 4,
		.lcd_cmd_bits = 8,
		.lcd_param_bits = 8,
	};
	err = esp_lcd_new_panel_io_spi((esp_lcd_spi_bus_handle_t) SPI2_HOST, &io, &s_io);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "panel io: %s", esp_err_to_name(err));
		return err;
	}

	esp_lcd_panel_dev_config_t pd = {
		.reset_gpio_num = PIN_RST,
		.rgb_ele_order = LCD_RGB_ELEMENT_ORDER_RGB,
		/* The framebuffer is a uint16 array, so SPI shifts out the low byte
		 * first; tell the controller to expect little endian or every pixel
		 * arrives byte-swapped. */
		.data_endian = LCD_RGB_DATA_ENDIAN_LITTLE,
		.bits_per_pixel = 16,
	};
	err = esp_lcd_new_panel_st7789(s_io, &pd, &s_panel);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "st7789: %s", esp_err_to_name(err));
		return err;
	}

	err = esp_lcd_panel_reset(s_panel);
	if (err == ESP_OK)
		err = esp_lcd_panel_init(s_panel);
	if (err == ESP_OK)
		err = esp_lcd_panel_invert_color(s_panel, true);
	if (err == ESP_OK)
		err = esp_lcd_panel_set_gap(s_panel, 0, 0);
	/* Landscape: swap the axes so the 240x320 glass becomes a 320x240 surface. */
	if (err == ESP_OK)
		err = esp_lcd_panel_swap_xy(s_panel, true);
	if (err == ESP_OK)
		err = esp_lcd_panel_mirror(s_panel, true, false);
	if (err == ESP_OK)
		err = esp_lcd_panel_disp_on_off(s_panel, true);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "panel init: %s", esp_err_to_name(err));
		return err;
	}

	/* GPIO13 backlight: plain on/off, no PWM dimming. */
	gpio_set_direction(PIN_BL, GPIO_MODE_OUTPUT);
	gpio_set_level(PIN_BL, 1);
	s_backlight_on = 1;

	ESP_LOGI(TAG, "ST7789 320x240 landscape @%d MHz, vram %d KB in %s, internal free %u KB",
	         LCD_PCLK_HZ / 1000000, LCD_SIZE_8BPP / 1024,
	         esp_ptr_internal(s_vram) ? "internal SRAM" : "PSRAM",
	         (unsigned) (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));
	return ESP_OK;
}

void ce_screen_backlight(int on)
{
	on = on ? 1 : 0;
	if (s_backlight_on == on)
		return;
	s_backlight_on = on;
	gpio_set_level(PIN_BL, on);
}

void ce_screen_set_idle_timeout_ms(uint32_t ms) { s_idle_timeout_ms = ms; }
uint32_t ce_screen_get_idle_timeout_ms(void) { return s_idle_timeout_ms; }

int ce_screen_idle_joff(void)
{
	if (s_idle_timeout_ms == 0)
		return 0x7fffffff;
	/* getkey() counts iterations of a 10 ms loop. */
	return (int) (s_idle_timeout_ms / 10);
}

/* The shell's getkey() turns the backlight off after ~100 s idle via
 * boot_TurnOff(); on the CE the ON key turns it back on with boot_TurnOn(), but
 * this board has no ON key. Any serial/physical input wakes it instead. */
void ce_screen_wake(void)
{
	if (!s_backlight_on) {
		ce_screen_backlight(1);
	}
}

void ce_screen_lock(void)
{
	if (s_disp_lock != NULL)
		xSemaphoreTake(s_disp_lock, portMAX_DELAY);
}

void ce_screen_unlock(void)
{
	if (s_disp_lock != NULL)
		xSemaphoreGive(s_disp_lock);
}

/* graphic.c:151 clears the panel through the bootcode. */
void boot_ClearVRAM(void)
{
	if (s_vram == NULL)
		return;
	memset(s_vram, 0xFF, LCD_SIZE_8BPP);
}

/* Expand rows [y0,y1) through the palette and push them in one transfer.
 *
 * esp_lcd_panel_draw_bitmap() queues the colour data on DMA and returns; the
 * next call waits for that transfer only in its CASET/RASET command phase. A
 * single band buffer was therefore overwritten by the next band's expansion
 * while the DMA was still reading it, so bands showed shifted/doubled rows on
 * the glass. Alternate between two band buffers: expansion writes buffer B
 * while the DMA drains buffer A, and the next draw_bitmap() waits for A before
 * queueing B. */
static void blit_rows(int y0, int y1)
{
	int n = y1 - y0;
	size_t band_elems = (size_t) LCD_WIDTH * CE_BAND_ROWS;
	uint16_t *band = s_band + (s_band_sel ? band_elems : 0);

	s_band_sel ^= 1;
	for (int y = 0; y < n; y++) {
		const uint8_t *src = s_vram + (size_t) (y0 + y) * LCD_WIDTH;
		uint16_t *dst = band + (size_t) y * LCD_WIDTH;

		for (int x = 0; x < LCD_WIDTH; x++)
			dst[x] = s_pal[src[x]];
	}
	esp_lcd_panel_draw_bitmap(s_panel, 0, y0, LCD_WIDTH, y1, band);
	if (s_shadow != NULL)
		memcpy(s_shadow + (size_t) y0 * LCD_WIDTH, s_vram + (size_t) y0 * LCD_WIDTH,
		       (size_t) n * LCD_WIDTH);
	if (s_frame_hook != NULL)
		s_frame_hook(y0, y1, s_vram + (size_t) y0 * LCD_WIDTH, s_frame_ctx);
}

static int band_changed(int y0, int y1)
{
	size_t off = (size_t) y0 * LCD_WIDTH;
	size_t len = (size_t) (y1 - y0) * LCD_WIDTH;

	return memcmp(s_vram + off, s_shadow + off, len) != 0;
}

void ce_screen_flush(void)
{
	int force;

	if (s_vram == NULL)
		return;
	ce_screen_lock();
	if (s_overlay_hook != NULL)
		s_overlay_hook(s_vram);
	refresh_palette();
	force = s_force_full || s_shadow == NULL;
	s_force_full = 0;
	for (int y = 0; y < LCD_HEIGHT; y += CE_BAND_ROWS) {
		int y1 = y + CE_BAND_ROWS;

		if (y1 > LCD_HEIGHT)
			y1 = LCD_HEIGHT;
		/* Only changed bands go out: a full blit is ~42 ms of SPI. */
		if (force || band_changed(y, y1))
			blit_rows(y, y1);
	}
	ce_screen_unlock();
}

void ce_screen_flush_rows(int y0, int y1)
{
	int force;

	if (s_vram == NULL)
		return;
	if (y0 < 0)
		y0 = 0;
	if (y1 > LCD_HEIGHT)
		y1 = LCD_HEIGHT;
	if (y0 >= y1)
		return;
	ce_screen_lock();
	if (s_overlay_hook != NULL && y0 < CE_STATUS_BAR_ROWS)
		s_overlay_hook(s_vram);
	refresh_palette();
	force = s_force_full || s_shadow == NULL;
	if (y0 == 0 && y1 >= LCD_HEIGHT)
		s_force_full = 0;
	for (int y = y0; y < y1; y += CE_BAND_ROWS) {
		int end = y + CE_BAND_ROWS;

		if (end > y1)
			end = y1;
		if (force || band_changed(y, end))
			blit_rows(y, end);
	}
	ce_screen_unlock();
}

uint8_t *ce_screen_vram(void) { return s_vram; }

void ce_screen_force_redraw(void)
{
	ce_screen_lock();
	s_force_full = 1;
	ce_screen_unlock();
}

void ce_screen_set_palette_hook(ce_palette_hook_t hook)
{
	ce_screen_lock();
	s_palette_hook = hook;
	s_force_full = 1;
	ce_screen_unlock();
}

void ce_screen_set_frame_hook(ce_frame_hook_t hook, void *ctx)
{
	ce_screen_lock();
	s_frame_hook = hook;
	s_frame_ctx = ctx;
	ce_screen_unlock();
}

void ce_screen_set_overlay_hook(ce_overlay_hook_t hook)
{
	s_overlay_hook = hook;
}

void ce_port_set_khicas_menubar_hook(ce_menubar_hook_t hook)
{
	s_menubar_hook = hook;
}

/* Called by the KhiCAS shell when it wants to draw its bottom softkey legend.
 * Returning 0 lets the shell fall back to its original tiny pink strip. */
int ce_port_khicas_menubar(const char *menu)
{
	if (s_menubar_hook == NULL || menu == NULL)
		return 0;
	return s_menubar_hook(menu);
}

void ce_port_set_khicas_menu_hooks(ce_menu_panel_hook_t panel,
                                   ce_menu_row_hook_t row,
                                   ce_menu_scrollbar_hook_t scrollbar)
{
	s_menu_panel_hook = panel;
	s_menu_row_hook = row;
	s_menu_scrollbar_hook = scrollbar;
}

int ce_port_khicas_menu_available(void)
{
	return s_menu_panel_hook != NULL && s_menu_row_hook != NULL;
}

int ce_port_khicas_menu_panel(int x, int y, int w, int h, const char *title)
{
	if (s_menu_panel_hook == NULL)
		return 0;
	s_menu_panel_hook(x, y, w, h, title);
	return 1;
}

int ce_port_khicas_menu_row(int x, int y, int w, int h, const char *text,
                            int selected, int check, int is_separator)
{
	if (s_menu_row_hook == NULL || text == NULL)
		return 0;
	s_menu_row_hook(x, y, w, h, text, selected, check, is_separator);
	return 1;
}

int ce_port_khicas_menu_scrollbar(int x, int y, int w, int h,
                                  int total, int visible, int top)
{
	if (s_menu_scrollbar_hook == NULL)
		return 0;
	s_menu_scrollbar_hook(x, y, w, h, total, visible, top);
	return 1;
}

void ce_screen_snapshot(uint8_t *dst_indices, uint16_t *pal_out)
{
	if (s_vram == NULL || dst_indices == NULL)
		return;
	ce_screen_lock();
	/* KhiCAS repaints its own black status bar into vram on some redraws
	 * (menu close) and only flushes the lower rows, so the vram top strip can
	 * be stale until the next full flush.  The overlay owns those rows: apply
	 * it here so serial screenshots and the web mirror never show that stale
	 * strip, and the next flush sends the corrected band. */
	if (s_overlay_hook != NULL)
		s_overlay_hook(s_vram);
	refresh_palette();
	if (pal_out != NULL)
		memcpy(pal_out, s_pal, sizeof s_pal);
	memcpy(dst_indices, s_vram, LCD_SIZE_8BPP);
	ce_screen_unlock();
}

void ce_screen_snapshot_palette(uint16_t *pal_out)
{
	if (pal_out == NULL)
		return;
	ce_screen_lock();
	refresh_palette();
	memcpy(pal_out, s_pal, sizeof s_pal);
	ce_screen_unlock();
}

void ce_screen_palette_rgb(uint8_t rgb[256 * 3])
{
	ce_screen_lock();
	refresh_palette();
	for (int i = 0; i < 256; i++) {
		uint16_t c = s_pal[i];

		rgb[i * 3 + 0] = (uint8_t) (((c >> 11) & 31) * 255 / 31);
		rgb[i * 3 + 1] = (uint8_t) (((c >> 5) & 63) * 255 / 63);
		rgb[i * 3 + 2] = (uint8_t) ((c & 31) * 255 / 31);
	}
	ce_screen_unlock();
}

/* The CE code indexes lcd_Ram directly (graphic.c:29,54), so a single out-of-range
 * y writes past this buffer and into the heap block that follows it. The symptom
 * is a tlsf assertion much later, in an unrelated malloc. Paint a canary just
 * past the visible area so the overrun is caught where it happens. */
#define CE_CANARY_LEN 256
#define CE_CANARY_BYTE 0xA5

void ce_screen_canary_paint(void)
{
	if (s_vram == NULL)
		return;
	memset(s_vram + LCD_SIZE_8BPP + CE_GLYPH_TAIL, CE_CANARY_BYTE, CE_CANARY_LEN);
}

int ce_screen_canary_check(void)
{
	if (s_vram == NULL)
		return 0;
	for (int i = 0; i < CE_CANARY_LEN; i++) {
		if (s_vram[LCD_SIZE_8BPP + CE_GLYPH_TAIL + i] != CE_CANARY_BYTE)
			return i + 1;
	}
	return 0;
}

void ce_screen_snapshot_row(uint16_t *dst, int y)
{
	const uint8_t *src;

	if (dst == NULL || s_vram == NULL || y < 0 || y >= LCD_HEIGHT)
		return;
	ce_screen_lock();
	if (s_overlay_hook != NULL && y < CE_STATUS_BAR_ROWS)
		s_overlay_hook(s_vram);
	refresh_palette();
	src = s_vram + (size_t) y * LCD_WIDTH;
	for (int x = 0; x < LCD_WIDTH; x++)
		dst[x] = s_pal[src[x]];
	ce_screen_unlock();
}

void ce_serial_lock(void)
{
	if (s_out_lock != NULL)
		xSemaphoreTake(s_out_lock, portMAX_DELAY);
}

void ce_serial_unlock(void)
{
	if (s_out_lock != NULL)
		xSemaphoreGive(s_out_lock);
}

void ce_result_report(const char *expr, const char *res)
{
	if (expr == NULL)
		expr = "";
	if (res == NULL)
		res = "";

	ce_serial_lock();
	fputs("#KRES\t", stdout);
	for (const char *p = expr; *p != '\0'; p++) {
		char c = (*p == '\n' || *p == '\r' || *p == '\t') ? ' ' : *p;

		fputc((unsigned char) c, stdout);
	}
	fputc('\t', stdout);
	size_t n = 0;

	for (const char *p = res; *p != '\0' && n < 8192; p++, n++) {
		char c = (*p == '\n' || *p == '\r' || *p == '\t') ? ' ' : *p;

		fputc((unsigned char) c, stdout);
	}
	fputc('\n', stdout);
	fflush(stdout);
	ce_serial_unlock();
}

/* --- serial screenshot ----------------------------------------------------
 *
 * With no console REPL to type ":fb" into, the dump is triggered by a key
 * instead: Ctrl-] is not used by KhiCAS, so ce_input.c calls this. The raw
 * framebuffer is 320*240 = 76 800 bytes; sending it raw (as base64 RGB888) took
 * ~307 KB and about half a minute at 115200. Encode a palette PNG on the device
 * with lodepng instead: a typical screen compresses to a few KB, so the whole
 * dump finishes in well under a second. Format, 64-char base64 lines:
 *
 *   #KPNG 320 240 <png_bytes>
 *   <base64 ...>
 *   #KPNGEND
 */
void ce_screen_dump(void)
{
	static const char *B64 =
		"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	unsigned char palette_rgb[256 * 3];
	uint16_t pal[256];
	unsigned char *snap = NULL;
	unsigned char *png = NULL;
	size_t pngsize = 0;
	unsigned err = 0;

	if (s_vram == NULL) {
		printf("\nno screen\n");
		return;
	}

	ce_serial_lock();

	/* Take a coherent short-lock snapshot; PNG encoding can then run for
	 * 200 ms without blocking screen flushes. */
	snap = heap_caps_malloc(LCD_SIZE_8BPP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	if (snap == NULL)
		snap = malloc(LCD_SIZE_8BPP);
	if (snap == NULL) {
		printf("\n#KPNGERR 0\n");
		fflush(stdout);
		ce_serial_unlock();
		return;
	}
	ce_screen_snapshot(snap, pal);

	/* Feed the 8-bit palette indices directly; expose the same 256-entry
	 * palette (indices 128..255 mirror 0..127, background is index 127/255). */
	for (int i = 0; i < 256; i++) {
		uint16_t c = pal[i];

		palette_rgb[i * 3 + 0] = (unsigned char) (((c >> 11) & 31) * 255 / 31);
		palette_rgb[i * 3 + 1] = (unsigned char) (((c >> 5) & 63) * 255 / 63);
		palette_rgb[i * 3 + 2] = (unsigned char) ((c & 31) * 255 / 31);
	}
	png = kpng_encode_palette8(snap, LCD_WIDTH, LCD_HEIGHT,
	                           palette_rgb, 256, &pngsize, &err);
	free(snap);

	if (err != 0 || png == NULL) {
		printf("\n#KPNGERR %u\n", err);
		fflush(stdout);
		if (png != NULL)
			free(png);
		ce_serial_unlock();
		return;
	}

	printf("\n#KPNG %d %d %u\n", LCD_WIDTH, LCD_HEIGHT, (unsigned) pngsize);

	/* 48 input bytes -> 64 output chars per line. */
	size_t pos = 0;
	int line = 0;
	char out[68];

	while (pos < pngsize) {
		size_t n = pngsize - pos;
		int olen = 0;

		if (n > 48)
			n = 48;
		for (size_t i = 0; i < n; i += 3) {
			uint32_t v = (uint32_t) png[pos + i] << 16;

			if (i + 1 < n)
				v |= (uint32_t) png[pos + i + 1] << 8;
			if (i + 2 < n)
				v |= png[pos + i + 2];
			out[olen++] = B64[(v >> 18) & 63];
			out[olen++] = B64[(v >> 12) & 63];
			out[olen++] = (i + 1 < n) ? B64[(v >> 6) & 63] : '=';
			out[olen++] = (i + 2 < n) ? B64[v & 63] : '=';
		}
		out[olen++] = '\n';
		fwrite(out, 1, olen, stdout);
		pos += n;
		/* A few KB is fine unpaced, but keep a tiny yield every 16 lines so a
		 * large (low-compressibility) frame cannot overflow the USB console. */
		if (((++line) & 15) == 0) {
			fflush(stdout);
			vTaskDelay(pdMS_TO_TICKS(1));
		}
	}
	printf("#KPNGEND\n");
	fflush(stdout);
	free(png);
	ce_serial_unlock();
}

int ce_screen_export_png(const char *path, unsigned *out_size)
{
	unsigned char palette_rgb[256 * 3];
	uint16_t pal[256];
	unsigned char *snap = NULL;
	unsigned char *png = NULL;
	size_t pngsize = 0;
	unsigned err = 0;
	FILE *fp = NULL;
	size_t written = 0;
	int close_rc = 0;

	if (out_size != NULL)
		*out_size = 0;
	if (path == NULL || s_vram == NULL)
		return -1;
	snap = heap_caps_malloc(LCD_SIZE_8BPP, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	if (snap == NULL)
		snap = malloc(LCD_SIZE_8BPP);
	if (snap == NULL)
		return -2;
	ce_screen_snapshot(snap, pal);
	for (int i = 0; i < 256; i++) {
		uint16_t c = pal[i];
		palette_rgb[i * 3 + 0] = (unsigned char) (((c >> 11) & 31) * 255 / 31);
		palette_rgb[i * 3 + 1] = (unsigned char) (((c >> 5) & 63) * 255 / 63);
		palette_rgb[i * 3 + 2] = (unsigned char) ((c & 31) * 255 / 31);
	}
	png = kpng_encode_palette8(snap, LCD_WIDTH, LCD_HEIGHT,
	                           palette_rgb, 256, &pngsize, &err);
	free(snap);
	if (err != 0 || png == NULL) {
		if (png != NULL)
			free(png);
		return -3;
	}
	fp = fopen(path, "wb");
	if (fp == NULL) {
		free(png);
		return -4;
	}
	written = fwrite(png, 1, pngsize, fp);
	close_rc = fclose(fp);
	free(png);
	if (written != pngsize || close_rc != 0)
		return -5;
	if (out_size != NULL)
		*out_size = (unsigned) pngsize;
	ESP_LOGI(TAG, "exported %s (%u bytes)", path, (unsigned) pngsize);
	return (int) pngsize;
}
