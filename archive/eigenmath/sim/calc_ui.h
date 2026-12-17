// calc_ui.h - the calculator's screen, portable between the PC simulator and the
// ESP32. It draws into a 240x320 RGB565 framebuffer from typeset scenes and knows
// nothing about the platform: keypad, window and engine live behind the hooks at
// the bottom of this file.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "cas_render.h"

#ifdef __cplusplus
extern "C" {
#endif

#define LCD_W 240
#define LCD_H 320

// Vertical bands, in pixels. HP Prime order: title bar, history, entry line, menus -
// the entry line sits right above the keys, results grow upward from it.
#define UI_STATUS_H 20
#define UI_TAPE_Y   20
#define UI_TAPE_H   224
#define UI_INPUT_Y  244
#define UI_INPUT_H  42
#define UI_SOFT_Y   286
#define UI_SOFT_H   20
#define UI_HINT_Y   306

// Longest expression the input line accepts.
#define UI_INPUT_MAX 96
// Ops kept per history entry. A big polynomial needs ~600; 1536 leaves room for
// a matrix of fractions. 1536 * 12 B = 18 KB per entry: put this in PSRAM on the
// device, it is far too big for internal RAM at UI_HISTORY entries.
#define UI_ENTRY_OPS 1536
// Finished results kept for scrollback and the history browser.
#define UI_HISTORY 6

// Status codes mirror cas_status_t so the port can pass them straight through.
enum { UI_OK = 0, UI_ERROR, UI_CANCELLED, UI_TIMEOUT };

// Logical keys. Printable keys are passed as their ASCII code; these are the rest.
enum {
	KEY_NONE = 0,
	KEY_ENTER = 0x0A,
	KEY_BACKSPACE = 0x08,
	KEY_DELETE = 0x7F,
	KEY_LEFT = 0x100, KEY_RIGHT, KEY_UP, KEY_DOWN,
	KEY_HOME, KEY_END, KEY_ESCAPE,
	KEY_F1, KEY_F2, KEY_F3, KEY_F4, KEY_F5,
	KEY_VIEW, // full-screen view of a result, HP Prime's View key
	KEY_AC,   // clear the input and the scrollback
	KEY_APPS, // the app menu (home screen)
};

// A glyph of the built-in bitmap font, for platform code that draws the same font
// outside the LCD area (the simulator's keypad, later a menu bar).
typedef struct {
	int w, h, adv, asc;
	int stride;          // bytes per row: two pixels per byte
	const uint8_t *rows; // 4 bits per pixel of ink coverage, high nibble = left pixel
} ui_glyph_t;

const ui_glyph_t *ui_glyph(int cp, int small);
int ui_text_width(const char *s, int small);

typedef struct {
	char expr[UI_INPUT_MAX];
	char text[192];        // engine text for this entry (errors, echo)
	uint32_t ms;
	int status;
	int is_scene;          // 1 when sc/ops hold a typeset layout
	int nops;
	int pan;               // horizontal pan of a scene wider than the pane
	cr_scene sc;
	cr_op ops[UI_ENTRY_OPS];
} ui_entry_t;

void ui_init(void);
void ui_key(int key);
void ui_tick(uint32_t now_ms);
void ui_draw(uint16_t *fb);

// Reads the newest result (for the platform's own logging); may be NULL.
const ui_entry_t *ui_last(void);
bool ui_busy(void);

// ---- platform hooks, implemented by whoever embeds the UI ----
uint32_t ui_tick_now(void);                // platform millisecond clock
void ui_engine_submit(const char *expr);   // queue the expression, return immediately
void ui_engine_cancel(void);               // ask the engine to stop
void ui_engine_set_angle(int deg);

/* Local time for the title bar as "HH:MM"; return 0 when the platform has no clock
 * (the title bar then shows the angle mode only). */
int ui_clock_text(char *buf, int cap);         // 1 = degrees, 0 = radians
// Call from the UI thread only (the port marshals the worker callback to it).
// sc/ops may be NULL when the engine produced text instead of a layout.
void ui_engine_result(const cr_scene *sc, const cr_op *ops, int nops,
                      const char *text, uint32_t ms, int status);

#ifdef __cplusplus
}
#endif
