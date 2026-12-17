/* ce_port.h - the ESP32-S3 side of the TI CE operating system.
 *
 * KhiCAS is written against the calculator OS: it draws into a palette
 * framebuffer, reads keys through the OS scan-code calls, and stores its
 * variables as AppVars. This component implements that OS on the board:
 *
 *   ce_screen.c  palette VRAM -> ST7789 (320x240 landscape)
 *   ce_input.c   serial keys -> KhiCAS key codes
 *   ce_fs.c      AppVars -> FATFS
 *   ce_misc.c    sprintf, clock, flags, system info, equations
 *
 * The shell sources under ti-ce-main/src are compiled unchanged against it.
 */
#ifndef CE_PORT_H
#define CE_PORT_H

#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The CE surface is 320x240 landscape, the opposite orientation to this
 * project's own UI. */
#define CE_LCD_W 320
#define CE_LCD_H 240

/* Bring up SPI2 + the ST7789 and allocate the palette buffer. Call once at
 * boot, before the shell starts. */
esp_err_t ce_screen_init(void);

/* Push the whole palette buffer to the panel, or a row range of it. */
void ce_screen_flush(void);
void ce_screen_flush_rows(int y0, int y1);
uint8_t *ce_screen_vram(void);

/* Expand one row through the palette into RGB565. */
void ce_screen_snapshot_row(uint16_t *dst, int y);

/* Guard bytes just past the visible framebuffer: paint them once, then check to
 * catch a write that runs off the end of lcd_Ram (returns the offset, 0 = intact). */
void ce_screen_canary_paint(void);
int ce_screen_canary_check(void);

/* Dump the framebuffer over the serial line as a palette PNG encoded on the
 * device (lodepng), base64-wrapped: "#KPNG 320 240 <bytes>", 64-char lines,
 * "#KPNGEND". Bound to Ctrl-], which KhiCAS leaves alone. */
void ce_screen_dump(void);

/* Serialize access to stdout between the screenshot dump (input task) and the
 * evaluation result mirror (KhiCAS task). */
void ce_serial_lock(void);
void ce_serial_unlock(void);

/* Mirror "expression	=>	result" to the serial console after each evaluation,
 * so the PC helper and the verification suite can read results as text. */
void ce_result_report(const char *expr, const char *res);

/* Panel backlight; the shell's turn-off path blanks the screen this way. */
void ce_screen_backlight(int on);

/* Turn the backlight back on after the shell's idle blank (no-op if already
 * lit). Called when any serial or matrix input arrives; the CE's ON key wake
 * path (boot_TurnOn via kb_On) does not exist on this board. */
void ce_screen_wake(void);

/* Key queue. code is a TI scan code (sk_*); 0 means no key. */
void ce_input_init(void);

/* Start reading UART0 and the native USB port; every byte becomes a key.
 * Ctrl-] is reserved for ce_screen_dump(). */
void ce_input_start(void);
void ce_input_push(uint16_t code);
uint16_t ce_input_pop(void);

/* Translate one ASCII byte from the serial line into a KhiCAS key code and a
 * scan code, and queue both. */
void ce_input_feed_ascii(int ch);

/* The next KhiCAS key code (KEY_*), or 0 when idle. The shell's getkey() reads
 * this before its own scan-code table. */
int ce_input_key(void);

/* Mount the FATFS partition the AppVars live in. */
esp_err_t ce_fs_init(void);

#ifdef __cplusplus
}
#endif

#endif