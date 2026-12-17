// ui_esp.c - the calculator's screen on the ESP32-S3.
//
// Wiring of the 2.8" 240x320 ST7789 module (8 pins, no touch):
//   GND -> GND      VCC -> 3V3      SCL -> GPIO12   SDA -> GPIO11
//   RES -> GPIO14   DC  -> GPIO9    CS  -> GPIO10   BLK -> GPIO13
//
// calc_ui.c draws the whole screen into a 240x320 RGB565 framebuffer; this file owns
// everything below it: the panel, the dirty-row flush, the engine hand-off (the
// worker core typesets the result before the atoms can change) and the serial key
// bridge that stands in for the keypad until the buttons are wired.
#include "ui_esp.h"

#include <stdio.h>
#include <string.h>

#include "driver/gpio.h"
#include "driver/spi_master.h"
#include "esp_heap_caps.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "esp_lcd_panel_st7789.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

#include "calc_ui.h"
#include "cas_port.h"
#include "cas_render.h"
#include "cas_service.h"

static const char *TAG = "ui";

#define PIN_SCLK 12
#define PIN_MOSI 11
#define PIN_CS   10
#define PIN_DC    9
#define PIN_RST  14
#define PIN_BL   13

#define LCD_PCLK_HZ (40 * 1000 * 1000)
#define BAND_ROWS   32 // rows per SPI transfer: 32 * 240 * 2 = 15 KB
#define UI_FPS_MS   20

static esp_lcd_panel_handle_t s_panel;
static esp_lcd_panel_io_handle_t s_io;
static SemaphoreHandle_t s_trans_done;
static uint16_t *s_fb;     // what the UI draws into (PSRAM, 150 KB)
static uint16_t *s_shadow; // last frame the panel has, for dirty-row detection
static bool s_screen_ok;

// Instrumentation: a stalled SPI transfer would block flush_dirty forever, so the
// frame counter is what proves the panel path is alive.
static uint32_t s_frames;
static uint32_t s_flush_us;
static int s_flush_rows;
static uint32_t s_flush_sum, s_flush_max, s_boot_flush_us;
static uint32_t s_hold_until;

// The engine runs on core 1. Its result callback typesets there, into this slot, so
// the UI task only copies pixels: the atom graph is never read after it can change.
static SemaphoreHandle_t s_slot_lock;
static cr_op *s_slot_ops; // UI_ENTRY_OPS * sizeof(cr_op) in PSRAM (18 KB)
static cr_scene s_slot_sc;
static int s_slot_nops;
static char s_slot_text[192];
static uint32_t s_slot_ms;
static int s_slot_status;
static volatile int s_slot_ready;

// Serial keys: 1 = the screen has them, 0 = the REPL does (Ctrl-] toggles).
static volatile int s_ser_ui = 1;
static volatile int s_esc_wait;
static volatile uint32_t s_esc_at;

struct atom *cas_last_result(void);

uint32_t ui_tick_now(void)
{
	return (uint32_t) (esp_timer_get_time() / 1000);
}

// ---- panel ----

static bool on_color_done(esp_lcd_panel_io_handle_t io, esp_lcd_panel_io_event_data_t *ed,
                          void *ctx)
{
	BaseType_t hp = pdFALSE;

	(void) io;
	(void) ed;
	(void) ctx;
	xSemaphoreGiveFromISR(s_trans_done, &hp);
	return hp == pdTRUE;
}

static esp_err_t panel_init(void)
{
	gpio_config_t bl = {
		.pin_bit_mask = 1ULL << PIN_BL,
		.mode = GPIO_MODE_OUTPUT,
	};
	ESP_ERROR_CHECK(gpio_config(&bl));
	gpio_set_level(PIN_BL, 0); // stay dark until the panel is configured

	spi_bus_config_t bus = {
		.mosi_io_num = PIN_MOSI,
		.miso_io_num = -1,
		.sclk_io_num = PIN_SCLK,
		.quadwp_io_num = -1,
		.quadhd_io_num = -1,
		.max_transfer_sz = BAND_ROWS * LCD_W * 2 + 64,
	};
	esp_err_t err = spi_bus_initialize(SPI2_HOST, &bus, SPI_DMA_CH_AUTO);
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
		.on_color_trans_done = on_color_done,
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
		// ST7789 reads 16-bit pixels high byte first by default, but the framebuffer is a
		// uint16 array, so the SPI shifts out the low byte first. Tell the controller to
		// expect little endian, otherwise every pixel is byte-swapped (blue -> yellow).
		.data_endian = LCD_RGB_DATA_ENDIAN_LITTLE,
		.bits_per_pixel = 16,
	};
	err = esp_lcd_new_panel_st7789(s_io, &pd, &s_panel);
	if (err == ESP_OK)
		err = esp_lcd_panel_reset(s_panel);
	if (err == ESP_OK)
		err = esp_lcd_panel_init(s_panel);
	if (err == ESP_OK)
		err = esp_lcd_panel_invert_color(s_panel, true);
	if (err == ESP_OK)
		err = esp_lcd_panel_set_gap(s_panel, 0, 0);
	if (err == ESP_OK)
		err = esp_lcd_panel_disp_on_off(s_panel, true);
	if (err != ESP_OK) {
		ESP_LOGE(TAG, "panel init: %s", esp_err_to_name(err));
		return err;
	}

	gpio_set_level(PIN_BL, 1);
	ESP_LOGI(TAG, "ST7789 240x320 up: sclk=%d mosi=%d cs=%d dc=%d rst=%d bl=%d @%d MHz",
	         PIN_SCLK, PIN_MOSI, PIN_CS, PIN_DC, PIN_RST, PIN_BL, LCD_PCLK_HZ / 1000000);
	return ESP_OK;
}

static void flush_dirty(void)
{
	int y = 0;
	int64_t t0 = esp_timer_get_time();

	s_flush_rows = 0;

	while (y < LCD_H) {
		while (y < LCD_H && memcmp(&s_fb[y * LCD_W], &s_shadow[y * LCD_W], LCD_W * 2) == 0)
			y++;
		if (y >= LCD_H)
			break;
		int y0 = y;
		while (y < LCD_H && memcmp(&s_fb[y * LCD_W], &s_shadow[y * LCD_W], LCD_W * 2) != 0)
			y++;
		int y1 = y;

		for (int yb = y0; yb < y1; yb += BAND_ROWS) {
			int ye = yb + BAND_ROWS;
			if (ye > y1)
				ye = y1;
			esp_lcd_panel_draw_bitmap(s_panel, 0, yb, LCD_W, ye, &s_fb[yb * LCD_W]);
			xSemaphoreTake(s_trans_done, portMAX_DELAY); // the framebuffer may change next frame
		}
		memcpy(&s_shadow[y0 * LCD_W], &s_fb[y0 * LCD_W], (size_t) (y1 - y0) * LCD_W * 2);
		s_flush_rows += y1 - y0;
	}
	s_flush_us = (uint32_t) (esp_timer_get_time() - t0);
	s_flush_sum += s_flush_us;
	if (s_flush_us > s_flush_max)
		s_flush_max = s_flush_us;
}

// ---- self test ----

static void label(int x0, int y0, const char *s, uint16_t color)
{
	int x = x0;

	for (; *s; s++) {
		const ui_glyph_t *g = ui_glyph((unsigned char) *s, 1);
		if (!g) {
			x += 5;
			continue;
		}
		for (int r = 0; r < g->h; r++) {
			int y = y0 + r;
			if (y < 0 || y >= LCD_H)
				continue;
			for (int c = 0; c < g->adv; c++) {
				int a = (g->rows[r * g->stride + (c >> 1)] >> ((c & 1) ? 0 : 4)) & 0x0F;
				int px = x + c;
				if (a >= 8 && px >= 0 && px < LCD_W)
					s_fb[y * LCD_W + px] = color;
			}
		}
		x += g->adv;
	}
}

static void self_test(void)
{
	for (int y = 0; y < LCD_H; y++) {
		uint16_t c = (y < LCD_H / 3) ? 0xF800 : (y < 2 * LCD_H / 3 ? 0x07E0 : 0x001F);
		for (int x = 0; x < LCD_W; x++)
			s_fb[y * LCD_W + x] = c;
	}
	// A white frame: proves the first and last rows/columns are not shifted.
	for (int x = 0; x < LCD_W; x++) {
		s_fb[x] = 0xFFFF;
		s_fb[(LCD_H - 1) * LCD_W + x] = 0xFFFF;
	}
	for (int y = 0; y < LCD_H; y++) {
		s_fb[y * LCD_W] = 0xFFFF;
		s_fb[y * LCD_W + LCD_W - 1] = 0xFFFF;
	}
	label(10, 30, "ST7789 ok", 0xFFFF);
	label(10, 150, "240 x 320", 0xFFFF);
	label(10, 270, "SPI2 40MHz", 0xFFFF);
	flush_dirty();
	s_boot_flush_us = s_flush_us; // full frame: the honest SPI throughput number
	vTaskDelay(pdMS_TO_TICKS(800));
}

// ---- engine hand-off ----

static void on_engine_result(const cas_result_t *r, void *ctx)
{
	int nops = 0;
	cr_scene sc;

	(void) ctx;
	xSemaphoreTake(s_slot_lock, portMAX_DELAY);
	memset(&sc, 0, sizeof sc);
	if (r->status == CAS_OK) {
		struct atom *p = cas_last_result();
		if (p && cas_render(p, LCD_W - 12, &sc, s_slot_ops, UI_ENTRY_OPS))
			nops = sc.n;
	}
	s_slot_sc = sc;
	s_slot_nops = nops;
	snprintf(s_slot_text, sizeof s_slot_text, "%s", r->text ? r->text : "");
	s_slot_ms = r->elapsed_ms;
	s_slot_status = (int) r->status;
	s_slot_ready = 1;
	xSemaphoreGive(s_slot_lock);
}

// ---- platform hooks ----

void ui_engine_submit(const char *expr)
{
	cas_service_submit(expr, 0);
}

void ui_engine_cancel(void)
{
	cas_service_cancel();
}

void ui_engine_set_angle(int deg)
{
	cas_angle_mode_set(deg ? CAS_ANGLE_DEG : CAS_ANGLE_RAD);
}

int ui_clock_text(char *buf, int cap)
{
	(void) buf;
	(void) cap;
	return 0; // no RTC on the board yet
}

// ---- serial keys ----

const uint16_t *ui_esp_framebuffer(void)
{
	return s_fb;
}

bool ui_esp_serial_active(void)
{
	return s_ser_ui != 0;
}

bool ui_esp_serial_key(int ch)
{
	if (ch == 0x1D) { // Ctrl-] toggles between the screen and the REPL
		s_ser_ui = !s_ser_ui;
		printf("\n  [keys -> %s]\n", s_ser_ui ? "screen" : "REPL");
		return true;
	}
	if (ch == 0x0F) { // Ctrl-O: the app / home menu, from the REPL as well
		ui_key(KEY_APPS);
		return true;
	}
	if (!s_ser_ui)
		return false;

	if (s_esc_wait == 1) {
		if (ch == '[') {
			s_esc_wait = 2;
			return true;
		}
		if (ch == 'O') {
			s_esc_wait = 3;
			return true;
		}
		s_esc_wait = 0;
		ui_key(KEY_ESCAPE); // a lone ESC press, then this character is handled below
	} else if (s_esc_wait == 2 || s_esc_wait == 3) {
		int k = KEY_NONE;
		switch (ch) {
		case 'A': k = KEY_UP; break;
		case 'B': k = KEY_DOWN; break;
		case 'C': k = KEY_RIGHT; break;
		case 'D': k = KEY_LEFT; break;
		case 'H': k = KEY_HOME; break;
		case 'F': k = KEY_END; break;
		default: break;
		}
		s_esc_wait = 0;
		if (k != KEY_NONE)
			ui_key(k);
		return true;
	}

	switch (ch) {
	case 0x1B:
		s_esc_wait = 1;
		s_esc_at = ui_tick_now();
		return true;
	case '\r':
	case '\n':
		ui_key(KEY_ENTER);
		return true;
	case 8:
	case 127:
		ui_key(KEY_BACKSPACE);
		return true;
	case 3: // Ctrl-C cancels, like the ESC key on the real keypad
		ui_key(KEY_ESCAPE);
		return true;
	case 9: // Tab opens the history browser
		ui_key(KEY_F4);
		return true;
	case 1: // Ctrl-A clears everything
		ui_key(KEY_AC);
		return true;
	case 4: // Ctrl-D deletes forward
		ui_key(KEY_DELETE);
		return true;
	case 7: // Ctrl-G switches DEG/RAD
		ui_key(KEY_F5);
		return true;
	case 12: // Ctrl-L is F1 (clear the input line)
		ui_key(KEY_F1);
		return true;
	case 14: // Ctrl-N is F2: polar mode on PLOT, a rescan on FILES
		ui_key(KEY_F2);
		return true;
	case 2: // Ctrl-B is F3: parametric mode on PLOT
		ui_key(KEY_F3);
		return true;
	case 22: // Ctrl-V is the full-screen view
		ui_key(KEY_VIEW);
		return true;
	default:
		break;
	}
	if (ch >= 32 && ch < 127) {
		ui_key(ch);
		return true;
	}
	return true; // swallow the remaining control bytes
}

// ---- task ----

static void demo_task(void *arg)
{
	static const char *demo[] = {"2+2", "1/3+1/6", "sqrt(50)", "expand((x+1)^10)"};

	(void) arg;
	vTaskDelay(pdMS_TO_TICKS(900));
	for (int i = 0; i < 4; i++) {
		if (cas_service_submit(demo[i], 0) == 0)
			break;
		cas_service_wait(5000);
		vTaskDelay(pdMS_TO_TICKS(400));
	}
	vTaskDelete(NULL);
}

static void ui_task(void *arg)
{
	(void) arg;
	for (;;) {
		uint32_t now = ui_tick_now();

		if (s_esc_wait == 1 && (int32_t) (now - s_esc_at) > 40) {
			s_esc_wait = 0;
			ui_key(KEY_ESCAPE);
		}
		if (s_slot_ready) {
			xSemaphoreTake(s_slot_lock, portMAX_DELAY);
			int nops = s_slot_nops;
			ui_engine_result(nops ? &s_slot_sc : NULL, nops ? s_slot_ops : NULL, nops,
			                 s_slot_text, s_slot_ms, s_slot_status);
			s_slot_ready = 0;
			xSemaphoreGive(s_slot_lock);
		}
		if ((int32_t) (now - s_hold_until) < 0) { // a test pattern owns the panel
			vTaskDelay(pdMS_TO_TICKS(UI_FPS_MS));
			continue;
		}
		ui_tick(now);
		ui_draw(s_fb);
		flush_dirty();
		if (++s_frames % 150 == 0) {
			ESP_LOGI(TAG, "frames=%u flush avg=%u max=%u us, boot full frame=%u us",
			         (unsigned) s_frames, (unsigned) (s_flush_sum / s_frames),
			         (unsigned) s_flush_max, (unsigned) s_boot_flush_us);
			s_flush_sum = s_flush_max = 0;
		}
		vTaskDelay(pdMS_TO_TICKS(UI_FPS_MS));
	}
}

void ui_esp_test_pattern(int hold_ms)
{
	if (!s_screen_ok || !s_fb)
		return;
	for (int y = 0; y < LCD_H; y++) {
		uint16_t c = (y < LCD_H / 3) ? 0xF800 : (y < 2 * LCD_H / 3 ? 0x07E0 : 0x001F);
		for (int x = 0; x < LCD_W; x++)
			s_fb[y * LCD_W + x] = c;
	}
	label(10, 150, "RED GREEN BLUE", 0xFFFF);
	flush_dirty();
	if (hold_ms > 0)
		s_hold_until = ui_tick_now() + (uint32_t) hold_ms;
	else
		s_hold_until = 0xFFFFFFFFu; // hold until the next call
}

void ui_esp_clear_pattern(void)
{
	s_hold_until = 0;
}

void *ui_esp_panel(void)
{
	return s_screen_ok ? (void *) s_panel : NULL;
}

void ui_esp_release_screen(void)
{
	// Pin the panel away from the UI for good. KhiCAS draws its own 320x240
	// surface through the same handle, so two writers would fight over the bus.
	// The hold is compared as a signed difference, so the value must stay below
	// the sign bit (0xFFFFFFFF would read as "long past" and never hold).
	s_hold_until = 0x7FFFFFFFu;
}

void ui_esp_start(void)
{
	s_trans_done = xSemaphoreCreateBinary();
	s_slot_lock = xSemaphoreCreateMutex();
	if (!s_trans_done || !s_slot_lock) {
		ESP_LOGE(TAG, "no sync objects");
		return;
	}

	s_fb = heap_caps_malloc((size_t) LCD_W * LCD_H * 2, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	s_shadow = heap_caps_calloc((size_t) LCD_W * LCD_H * 2, 1, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	s_slot_ops = heap_caps_malloc(UI_ENTRY_OPS * sizeof(cr_op), MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	if (!s_fb || !s_shadow || !s_slot_ops) {
		ESP_LOGE(TAG, "framebuffer allocation failed (psram free %u KB)",
		         (unsigned) (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
		return;
	}

	if (panel_init() != ESP_OK) {
		ESP_LOGE(TAG, "screen disabled, REPL only");
		return;
	}
	s_screen_ok = true;

	memset(s_fb, 0, (size_t) LCD_W * LCD_H * 2);
	self_test(); // colour bars: the fastest proof that the wiring is right

	ui_init();
	cas_service_set_result_callback(on_engine_result, NULL);

	xTaskCreatePinnedToCore(ui_task, "ui", 8192, NULL, 4, NULL, 0);
	xTaskCreatePinnedToCore(demo_task, "ui_demo", 4096, NULL, 2, NULL, 0);

	printf("\n  screen: serial keys drive the LCD, Ctrl-] switches to the REPL\n");
	ESP_LOGI(TAG, "framebuffer %u KB in PSRAM, %u KB psram free",
	         (unsigned) (LCD_W * LCD_H * 2 / 2 / 1024),
	         (unsigned) (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
}
