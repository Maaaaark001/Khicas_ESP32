/* ui_internal.h - shared drawing/state API for the ce_ui screens. */
#ifndef CE_UI_INTERNAL_H
#define CE_UI_INTERNAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "ce_ui.h"
#include "ce_port.h"
#include "k_defs.h"

#define UI_W 320
#define UI_H 240
#define UI_STATUS_H CE_STATUS_BAR_ROWS
#define UI_SOFT_Y 214

/* Palette indices used by the UI.  When the launcher owns the screen the
 * theme hook maps these to a dedicated, refined UI palette; while KhiCAS is
 * active the CE 2-3-2 transform is used instead. */
#define C_BG      127
#define C_FG      0
#define C_BLUE    7
#define C_CYAN    31
#define C_GREEN   28
#define C_RED     96
#define C_YELLOW  124
#define C_ORANGE  100
#define C_MUTED   82
#define C_SURFACE 126
#define C_SURFACE2 125
#define C_BORDER  119

/* core drawing primitives (ce_ui.c) */
uint16_t ui_rgb565(int r, int g, int b);
void ui_px(int x, int y, int c);
void ui_fill_rect(int x, int y, int w, int h, int c);
void ui_frame(int x, int y, int w, int h, int c, int t);
void ui_line(int x0, int y0, int x1, int y1, int c);
void ui_circle(int cx, int cy, int r, int c, bool fill);
void ui_fill_round_rect(int x, int y, int w, int h, int r, int c);
void ui_frame_round_rect(int x, int y, int w, int h, int r, int c, int t);
int ui_text(int x, int y, int scale, int fg, int bg, const char *s);
int ui_text_bold(int x, int y, int scale, int fg, int bg, const char *s);
int ui_text_width(const char *s, int scale);
void ui_text_center(int cx, int y, int scale, int fg, int bg, const char *s);
void ui_text_right(int xr, int y, int scale, int fg, int bg, const char *s);
void ui_fit(char *buf, size_t cap, const char *s, int max_chars);
void ui_time_str(char *buf, size_t cap);
void ui_date_str(char *buf, size_t cap);
void draw_statusbar(void);
void draw_softbar(const char *f1, const char *f2, const char *f3,
                  const char *f4, const char *f5);
void draw_scrollbar(int x, int y, int h, int total, int visible, int top);

/* keys / settings helpers */
bool key_enter(int k);
bool key_back(int k);
int ui_wait_key(int timeout_ms);
/* Like ui_wait_key(), but returns -2 when the wall-clock minute changed so an
 * idle screen can skip redrawing until its status-bar clock actually differs. */
int ui_wait_key_clock(int timeout_ms);
int ui_clock_24h(void);
void ui_set_clock_24h(bool on);
void ui_save_settings(void);
void ui_set_launch_script(const char *fname);

/* examples (ce_examples.c) */
typedef struct {
	const char *id;      /* AppVar filename (<= 8 chars) */
	const char *ext;     /* "xw" (Xcas) or "py" (giac Python-compat) */
	const char *title;
	const char *category;
	const char *desc;
} ce_example_info_t;

int ce_examples_count(void);
const ce_example_info_t *ce_examples_get(int idx);
int ce_examples_install(bool overwrite);
int ce_examples_read(int idx, char *out, size_t cap);

/* apps (ce_apps.c) */
void ce_apps_launcher_run(void);

#endif
