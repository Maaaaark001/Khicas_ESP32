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
#include <stdbool.h>
#include <stddef.h>
#include <time.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The CE surface is 320x240 landscape, the opposite orientation to this
 * project's own UI. */
#define CE_LCD_W 320
#define CE_LCD_H 240
/* Rows owned by the Studio status bar overlay while KhiCAS is active. */
#define CE_STATUS_BAR_ROWS 20

/* ---- screen / display services ------------------------------------------ */

/* Bring up SPI2 + the ST7789 and allocate the palette buffer. Call once at
 * boot, before the shell starts. */
esp_err_t ce_screen_init(void);

/* Push the whole palette buffer to the panel, or a row range of it. */
void ce_screen_flush(void);
void ce_screen_flush_rows(int y0, int y1);
uint8_t *ce_screen_vram(void);

/* Serialise access to the framebuffer / panel. Drawing code (KhiCAS, the CE UI)
 * may bracket a complete frame with lock/unlock; the driver itself takes the
 * lock for flushes and snapshots. */
void ce_screen_lock(void);
void ce_screen_unlock(void);

/* Copy the current 8-bit framebuffer and the themed RGB565 palette under a
 * short lock. Both buffers are caller supplied (pal may be NULL). */
void ce_screen_snapshot(uint8_t *dst_indices, uint16_t *pal_out);
void ce_screen_snapshot_palette(uint16_t *pal_out);
/* Convert the current themed palette to RGB888 for PNG / web clients. */
void ce_screen_palette_rgb(uint8_t rgb[256 * 3]);
/* Force the next flush to resend every band (palette/theme changed). */
void ce_screen_force_redraw(void);

/* A palette transform hook lets the UI layer remap the CE 2-3-2 palette
 * (TI-84 CE style / dark / high contrast) without touching KhiCAS. The hook
 * receives the raw CE RGB565 palette and writes the displayed RGB565 palette. */
typedef void (*ce_palette_hook_t)(const uint16_t *raw, uint16_t *out);
void ce_screen_set_palette_hook(ce_palette_hook_t hook);

/* Called for every band that actually changes and is written to the panel.
 * Used by the web mirror to coalesce dirty 16-row strips. */
typedef void (*ce_frame_hook_t)(int y0, int y1, const uint8_t *indices, void *ctx);
void ce_screen_set_frame_hook(ce_frame_hook_t hook, void *ctx);

/* Called at the start of a screen flush while the screen lock is held. The UI
 * uses it to paint the global status bar into the top 18 rows. */
typedef void (*ce_overlay_hook_t)(uint8_t *vram);
void ce_screen_set_overlay_hook(ce_overlay_hook_t hook);

/* KhiCAS draws its F1-F5 legend with Printmini() at the bottom of the screen.
 * The ESP32 port forwards that legend to a UI hook so the bar can be drawn in
 * the Studio theme.  The hook returns non-zero when it handled the legend. */
typedef int (*ce_menubar_hook_t)(const char *menu);
void ce_port_set_khicas_menubar_hook(ce_menubar_hook_t hook);
int ce_port_khicas_menubar(const char *menu);

/* KhiCAS popup menus (File/Config/...) are themed and clipped above the
 * Studio bottom bar.  The shell calls these three primitives per redraw;
 * when no hook is registered they return 0 and the shell draws its own menu. */
typedef void (*ce_menu_panel_hook_t)(int x, int y, int w, int h, const char *title);
typedef void (*ce_menu_row_hook_t)(int x, int y, int w, int h, const char *text,
                                   int selected, int check, int is_separator);
typedef void (*ce_menu_scrollbar_hook_t)(int x, int y, int w, int h,
                                         int total, int visible, int top);
void ce_port_set_khicas_menu_hooks(ce_menu_panel_hook_t panel,
                                   ce_menu_row_hook_t row,
                                   ce_menu_scrollbar_hook_t scrollbar);
int ce_port_khicas_menu_available(void);
int ce_port_khicas_menu_panel(int x, int y, int w, int h, const char *title);
int ce_port_khicas_menu_row(int x, int y, int w, int h, const char *text,
                            int selected, int check, int is_separator);
int ce_port_khicas_menu_scrollbar(int x, int y, int w, int h,
                                  int total, int visible, int top);

/* Backlight: plain GPIO on/off (no PWM dimming). */
/* Idle blank timeout in milliseconds (0 = never); consumed by KhiCAS'
 * getkey() idle loop and by the CE UI launcher. */
void ce_screen_set_idle_timeout_ms(uint32_t ms);
uint32_t ce_screen_get_idle_timeout_ms(void);
int ce_screen_idle_joff(void);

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

/* Encode the current 320x240 framebuffer as a palette PNG and write it to a
 * mounted path (for example /storage/plot3d.png). Returns the PNG byte count,
 * or a negative error code. Used by the native 3D viewer's STO> shortcut. */
int ce_screen_export_png(const char *path, unsigned *out_size);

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
/* Queue a ready-made KhiCAS KEY_* code (web keyboard, virtual keys). */
void ce_input_push_key(int key);

/* Translate one ASCII byte from the serial line into a KhiCAS key code and a
 * scan code, and queue both. */
void ce_input_feed_ascii(int ch);

/* The next KhiCAS key code (KEY_*), or 0 when idle. The shell's getkey() reads
 * this before its own scan-code table. */
int ce_input_key(void);

/* Mount the FATFS partition the AppVars live in. */
esp_err_t ce_fs_init(void);
void ce_fs_info(uint64_t *total, uint64_t *free_bytes);
/* Write every dirty cached AppVar back to /storage.  KhiCAS keeps session
 * saves in the cache, so the supervisor calls this when the shell exits. */
void ce_fs_flush_all(void);
/* Drop a cached AppVar without writing it back.  Call before the UI
 * overwrites or deletes the backing file so KhiCAS cannot see stale bytes. */
void ce_fs_forget(const char *name);

/* ---- clock --------------------------------------------------------------- */

/* Start the 1 Hz RTC tick task and restore the persisted wall clock. */
esp_err_t ce_time_init(void);
time_t ce_time_get_epoch(void);
void ce_time_set_epoch(time_t epoch);
bool ce_time_is_valid(void);

#ifdef __cplusplus
}
#endif

#endif
