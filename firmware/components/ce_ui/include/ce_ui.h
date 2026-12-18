/* ce_ui.h - CE-style launcher, settings, themes and status overlay. */
#ifndef CE_UI_H
#define CE_UI_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	CE_THEME_TI84 = 0,
	CE_THEME_DARK = 1,
	CE_THEME_HIGH_CONTRAST = 2,
	CE_THEME_COUNT = 3
} ce_theme_t;

esp_err_t ce_ui_init(void);
void ce_ui_splash_begin(void);
void ce_ui_splash_progress(int percent, const char *msg);
void ce_ui_splash_finish(void);
/* Run the launcher/apps until the Calculator icon is chosen. */
void ce_ui_launcher_run(void);
/* Script (in KhiCAS AppVar filename form) that the launcher asked to run via
 * KhiCAS, or NULL when Calculator was chosen normally.  Cleared on the next
 * launcher run. */
const char *ce_ui_take_launch_script(void);
/* Tell the UI whether KhiCAS owns the screen (enables status overlay). */
void ce_ui_set_khicas_active(bool active);
void ce_ui_request_redraw(void);

int ce_ui_theme(void);
void ce_ui_set_theme(int theme);
const char *ce_ui_theme_name(int theme);
int ce_ui_sleep_sec(void);
void ce_ui_set_sleep_sec(int seconds);
bool ce_ui_overlay_enabled(void);
void ce_ui_set_overlay_enabled(bool on);

#ifdef __cplusplus
}
#endif
#endif
