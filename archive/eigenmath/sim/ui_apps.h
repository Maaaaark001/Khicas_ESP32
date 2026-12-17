// ui_apps.h - application screens layered on the CAS screen: the home menu, the
// flash file browser and the script runner. Drawing goes into the same 240x320
// RGB565 framebuffer as calc_ui.c; platform differences (filesystem, engine) sit
// behind the hooks below, which the simulator and the firmware each implement.
#pragma once

#include <stdint.h>

#include "calc_ui.h"
#include "cas_render.h"

#ifdef __cplusplus
extern "C" {
#endif

enum { APP_CAS = 0, APP_HOME, APP_PLOT, APP_FILES };

// ---- palette and primitives shared with calc_ui.c --------------------------
#define UI_COL_BG    0xFFFF
#define UI_COL_TEXT  0x1947
#define UI_COL_DIM   0x9517
#define UI_COL_ACC   0x231D
#define UI_COL_ERR   0xD924
#define UI_COL_BAR   0xE75E
#define UI_COL_TITLE 0x2AD6
#define UI_COL_SEP   0xDEDB
#define UI_COL_MENU  0xEF5E
#define UI_COL_MENUB 0xBE19

void ui_fill(uint16_t *fb, int x, int y, int w, int h, uint16_t c);
void ui_text(uint16_t *fb, int x, int ybase, const char *s, int small, uint16_t c);
void ui_clipset(int x0, int y0, int x1, int y1);
void ui_clipall(void);
void ui_status_bar(uint16_t *fb, const char *title, const char *right);
void ui_round(uint16_t *fb, int x, int y, int w, int h, int r, uint16_t c);
int ui_angle_is_deg(void);

// ---- platform: the flash filesystem ---------------------------------------
// The device mounts FATFS on the "storage" partition (about 12 MB); the simulator
// uses a directory. Names are plain 8.3-ish names, no paths.
typedef struct {
	char name[40];
	long size;
} ui_file_t;

int  ui_fs_list(int idx, ui_file_t *out);            // 0 = entry, 1 = end, -1 = error
int  ui_fs_read(const char *name, char *buf, int cap);   // bytes read, or -1
int  ui_fs_write(const char *name, const char *data, int len); // 0 ok
int  ui_fs_remove(const char *name);                 // 0 ok
long ui_fs_free(void);                               // bytes free, -1 unknown

// ---- engine bridge, implemented by calc_ui.c ------------------------------
void ui_apps_switch(int app);                        // change the visible screen
int  ui_eval_submit(const char *expr);               // evaluate without touching history
void ui_apps_script_start(const char *name);         // read a file and run its lines
int  ui_apps_script_busy(void);

// Called by calc_ui.c when a silent (ui_eval_submit) evaluation finishes.
// Returns 1 when an app consumed the result.
int  ui_apps_eval_done(const char *expr, const char *text, int status);

// The plotter consumes the values it sampled one at a time.
int  ui_plot_eval_done(const char *expr, const char *text, int status);

// ---- screens ---------------------------------------------------------------
void ui_home_draw(uint16_t *fb);
void ui_home_key(int key);

void ui_files_init(void);
void ui_files_set_mode(int mode);
void ui_files_draw(uint16_t *fb);
void ui_files_key(int key);
int  ui_files_busy(void);

void ui_plot_init(void);
void ui_plot_draw(uint16_t *fb);
void ui_plot_key(int key);
int  ui_plot_busy(void);

#ifdef __cplusplus
}
#endif
