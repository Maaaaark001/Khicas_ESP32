/* ce_ui.c - a small TI-84 CE style launcher, settings app, splash screen,
 * palette themes and global status overlay for the ESP32-S3 KhiCAS board.
 *
 * Everything is drawn into the same 320x240 8-bit palette framebuffer that
 * KhiCAS uses (lcd_Ram), so the launcher, settings and KhiCAS share one display
 * pipeline. Themes are implemented as a palette transform hook: KhiCAS keeps
 * writing its native 2-3-2 indices, while ce_screen maps them to the chosen
 * TI-84 CE / dark / high-contrast RGB565 palette before scanout and snapshots.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>
#include <time.h>
#include <sys/time.h>
#include <dirent.h>
#include <strings.h>
#include <sys/stat.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"

#include "sys/lcd.h"
uint8_t boot_GetBatteryStatus(void);
#include "ce_port.h"
#include "ce_ui.h"
#include "k_defs.h"
#include "ti/info.h"
#include "ce_font5x8.h"

static const char *TAG = "ce_ui";

#define UI_W 320
#define UI_H 240

/* Palette indices used by the UI itself. Index 127 is the CE background
 * (white), index 0 is foreground (black); the active theme maps them to
 * cream/navy, dark/light or white/black automatically. */
#define C_BG     127
#define C_FG     0
#define C_BLUE   7
#define C_CYAN   31
#define C_GREEN  28
#define C_RED    96
#define C_YELLOW 124
#define C_ORANGE 100
#define C_MUTED  82

static uint8_t *s_vram;
static bool s_inited;

static int s_theme = CE_THEME_TI84;
static int s_sleep_sec = 120;
static bool s_overlay = true;
static volatile bool s_khicas_active;
static volatile bool s_redraw;
static int s_splash_progress;

static int clamp_i(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

/* ------------------------------------------------------------------------- */
/* Palette themes                                                            */
/* ------------------------------------------------------------------------- */

static uint16_t rgb_to_565(int r, int g, int b)
{
	return (uint16_t) (((r * 32 / 256) << 11) | ((g * 64 / 256) << 5) | (b * 32 / 256));
}

static void palette_transform(const uint16_t *raw, uint16_t *out)
{
	for (int i = 0; i < 256; i++) {
		uint16_t c = raw[i];
		int r = ((c >> 11) & 31) * 255 / 31;
		int g = ((c >> 5) & 63) * 255 / 63;
		int b = (c & 31) * 255 / 31;
		int mx = r > g ? (r > b ? r : b) : (g > b ? g : b);
		int mn = r < g ? (r < b ? r : b) : (g < b ? g : b);
		int sat = mx - mn;
		int nr = r, ng = g, nb = b;

		if (s_theme == CE_THEME_TI84) {
			/* TI-84 Plus CE look: warm LCD white, deep slate black and
			 * slightly richer colour primaries; pure green is untouched so
			 * the plot regression's exact (0,255,0) check keeps working. */
			if (mx == 255 && mn == 255) {
				nr = 248; ng = 246; nb = 236;
			} else if (mx == 0) {
				nr = 11; ng = 19; nb = 32;
			} else if (sat >= 64) {
				bool pure = (mx == 255 && mn == 0);
				if (pure && g == 255 && r == 0 && b == 0) {
					/* keep pure green exactly */
				} else if (pure) {
					/* keep pure red/blue/cyan/yellow primaries clean */
				} else {
					nr = clamp_i(mx - (mx - r) * 88 / 100, 0, 255);
					ng = clamp_i(mx - (mx - g) * 88 / 100, 0, 255);
					nb = clamp_i(mx - (mx - b) * 88 / 100, 0, 255);
				}
			} else if (mx > 40 && mx < 220) {
				/* gently lift shaded UI greys */
				nr = clamp_i(r * 102 / 100, 0, 255);
				ng = clamp_i(g * 102 / 100, 0, 255);
				nb = clamp_i(b * 102 / 100, 0, 255);
			}
		} else if (s_theme == CE_THEME_DARK) {
			/* Near-neutral pixels invert their luminance (white page becomes
			 * a dark page, black text becomes light); saturated colours keep
			 * their hue and are brightened for the dark background. */
			if (sat < 48) {
				int y = (mx + mn) / 2;
				if (y > 238) {
					nr = 13; ng = 18; nb = 27;
				} else if (y < 18) {
					nr = 232; ng = 238; nb = 248;
				} else {
					int inv = 255 - y;
					nr = clamp_i(inv * 94 / 100 + 6, 0, 255);
					ng = clamp_i(inv * 97 / 100 + 10, 0, 255);
					nb = clamp_i(inv + 18, 0, 255);
				}
			} else {
				nr = clamp_i(r * 115 / 100 + 12, 0, 255);
				ng = clamp_i(g * 115 / 100 + 12, 0, 255);
				nb = clamp_i(b * 115 / 100 + 12, 0, 255);
			}
		} else { /* CE_THEME_HIGH_CONTRAST */
			if (sat < 40) {
				int y = (mx + mn) / 2;
				if (y >= 128) {
					nr = ng = nb = 255;
				} else {
					nr = ng = nb = 0;
				}
			} else {
				int mid = (mx + mn) / 2;
				nr = r > mid ? 255 : 0;
				ng = g > mid ? 255 : 0;
				nb = b > mid ? 255 : 0;
			}
		}
		out[i] = rgb_to_565(nr, ng, nb);
	}
}

/* A foreground index that is legible on the accent (blue) selection bar. */
static int sel_text_color(void)
{
	return s_theme == CE_THEME_DARK ? C_FG : C_BG;
}

/* ------------------------------------------------------------------------- */
/* Graphics primitives                                                       */
/* ------------------------------------------------------------------------- */

static void ui_px(int x, int y, int c)
{
	if (x >= 0 && x < UI_W && y >= 0 && y < UI_H)
		s_vram[y * UI_W + x] = (uint8_t) c;
}

static void ui_fill_rect(int x, int y, int w, int h, int c)
{
	int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
	int x1 = x + w > UI_W ? UI_W : x + w;
	int y1 = y + h > UI_H ? UI_H : y + h;

	for (int yy = y0; yy < y1; yy++)
		memset(s_vram + yy * UI_W + x0, c, (size_t) (x1 - x0));
}

static void ui_frame(int x, int y, int w, int h, int c, int t)
{
	ui_fill_rect(x, y, w, t, c);
	ui_fill_rect(x, y + h - t, w, t, c);
	ui_fill_rect(x, y, t, h, c);
	ui_fill_rect(x + w - t, y, t, h, c);
}

static void ui_line(int x0, int y0, int x1, int y1, int c)
{
	int dx = abs(x1 - x0), sx = x0 < x1 ? 1 : -1;
	int dy = -abs(y1 - y0), sy = y0 < y1 ? 1 : -1;
	int err = dx + dy;

	for (;;) {
		ui_px(x0, y0, c);
		if (x0 == x1 && y0 == y1)
			break;
		int e2 = 2 * err;
		if (e2 >= dy) { err += dy; x0 += sx; }
		if (e2 <= dx) { err += dx; y0 += sy; }
	}
}

static void ui_circle(int cx, int cy, int r, int c, bool fill)
{
	for (int y = -r; y <= r; y++) {
		for (int x = -r; x <= r; x++) {
			int d2 = x * x + y * y;
			if (fill) {
				if (d2 <= r * r)
					ui_px(cx + x, cy + y, c);
			} else if (d2 <= r * r && d2 >= (r - 1) * (r - 1)) {
				ui_px(cx + x, cy + y, c);
			}
		}
	}
}

static int ui_text(int x, int y, int scale, int fg, int bg, const char *s)
{
	if (s == NULL)
		return x;
	int cx = x;
	for (; *s; s++) {
		unsigned char ch = (unsigned char) *s;
		if (ch < 32 || ch > 127)
			ch = '?';
		const uint8_t *glyph = ce_font5x8[ch - 32];
		for (int row = 0; row < 8; row++) {
			uint8_t bits = glyph[row];
			for (int col = 0; col < 5; col++) {
				bool on = (bits & (0x80 >> col)) != 0;
				if (on) {
					if (scale == 1)
						ui_px(cx + col, y + row, fg);
					else
						ui_fill_rect(cx + col * scale, y + row * scale,
						             scale, scale, fg);
				} else if (bg >= 0) {
					if (scale == 1)
						ui_px(cx + col, y + row, bg);
					else
						ui_fill_rect(cx + col * scale, y + row * scale,
						             scale, scale, bg);
				}
			}
		}
		cx += 6 * scale;
	}
	return cx;
}

static int ui_text_width(const char *s, int scale)
{
	return (int) strlen(s) * 6 * scale;
}

static void ui_text_center(int cx, int y, int scale, int fg, int bg, const char *s)
{
	ui_text(cx - ui_text_width(s, scale) / 2, y, scale, fg, bg, s);
}

static void ui_text_right(int xr, int y, int scale, int fg, int bg, const char *s)
{
	ui_text(xr - ui_text_width(s, scale), y, scale, fg, bg, s);
}

/* Clip a string into buf with an ellipsis if needed. */
static void ui_fit(char *buf, size_t cap, const char *s, int max_chars)
{
	size_t n = 0;
	if (cap == 0)
		return;
	if ((int) strlen(s) <= max_chars) {
		snprintf(buf, cap, "%s", s);
		return;
	}
	int keep = max_chars > 3 ? max_chars - 3 : max_chars;
	for (; s[n] && (int) n < keep && n + 1 < cap; n++)
		buf[n] = s[n];
	buf[n++] = '.';
	if (n + 1 < cap) buf[n++] = '.';
	if (n + 1 < cap) buf[n++] = '.';
	if (n >= cap) n = cap - 1;
	buf[n] = 0;
}

/* ------------------------------------------------------------------------- */
/* Icons                                                                     */
/* ------------------------------------------------------------------------- */

static void icon_calculator(int cx, int cy, int c, int accent)
{
	ui_frame(cx - 12, cy - 14, 24, 28, c, 2);
	ui_fill_rect(cx - 8, cy - 10, 16, 7, accent);
	for (int r = 0; r < 3; r++)
		for (int k = 0; k < 3; k++)
			ui_fill_rect(cx - 8 + k * 6, cy + 1 + r * 4, 3, 3, c);
}

static void icon_files(int cx, int cy, int c, int accent)
{
	ui_fill_rect(cx - 13, cy - 10, 11, 4, accent);
	ui_frame(cx - 13, cy - 7, 26, 20, c, 2);
	ui_fill_rect(cx - 8, cy - 2, 16, 2, accent);
	ui_fill_rect(cx - 8, cy + 3, 11, 2, c);
}

static void icon_settings(int cx, int cy, int c, int accent)
{
	for (int i = 0; i < 8; i++) {
		int a = i * 45;
		int dx = (int) (cos(a * 3.14159265 / 180.0) * 10);
		int dy = (int) (sin(a * 3.14159265 / 180.0) * 10);
		ui_line(cx, cy, cx + dx, cy + dy, c);
	}
	ui_circle(cx, cy, 8, c, true);
	ui_circle(cx, cy, 4, accent, true);
}

static void icon_theme(int cx, int cy, int c, int accent)
{
	ui_circle(cx, cy, 10, c, false);
	ui_circle(cx, cy, 6, accent, true);
	for (int i = 0; i < 8; i++) {
		int a = i * 45;
		int dx = (int) (cos(a * 3.14159265 / 180.0) * 13);
		int dy = (int) (sin(a * 3.14159265 / 180.0) * 13);
		ui_line(cx + dx, cy + dy, cx + dx * 15 / 13, cy + dy * 15 / 13, c);
	}
}

static void icon_about(int cx, int cy, int c, int accent)
{
	ui_circle(cx, cy, 13, c, false);
	ui_fill_rect(cx - 1, cy - 3, 3, 3, accent);
	ui_fill_rect(cx - 1, cy + 2, 3, 7, accent);
}

static void draw_battery(int x, int y)
{
	int level = boot_GetBatteryStatus();
	if (level > 4) level = 4;
	if (level < 0) level = 0;
	ui_frame(x, y, 18, 10, C_FG, 1);
	ui_fill_rect(x + 18, y + 3, 2, 4, C_FG);
	int w = 14 * level / 4;
	if (w > 0)
		ui_fill_rect(x + 2, y + 2, w, 6, C_GREEN);
}

static void fmt_size(char *buf, size_t cap, uint64_t bytes)
{
	if (bytes < 1024)
		snprintf(buf, cap, "%u B", (unsigned) bytes);
	else if (bytes < 1024 * 1024)
		snprintf(buf, cap, "%u.%u KB", (unsigned) (bytes / 1024),
		         (unsigned) ((bytes % 1024) * 10 / 1024));
	else
		snprintf(buf, cap, "%u.%u MB", (unsigned) (bytes / (1024 * 1024)),
		         (unsigned) ((bytes % (1024 * 1024)) * 10 / (1024 * 1024)));
}

static void ui_time_str(char *buf, size_t cap)
{
	time_t now = ce_time_get_epoch();
	struct tm t;

	localtime_r(&now, &t);
	snprintf(buf, cap, "%02d:%02d", t.tm_hour, t.tm_min);
}

static void draw_statusbar(void)
{
	char tbuf[16];

	ui_fill_rect(0, 0, UI_W, 18, C_BG);
	ui_fill_rect(0, 17, UI_W, 1, C_BLUE);
	ui_text(5, 5, 1, C_FG, C_BG, "KhiCAS");
	ui_time_str(tbuf, sizeof tbuf);
	ui_text(264, 5, 1, C_FG, C_BG, tbuf);
	draw_battery(298, 4);
}

static void draw_softbar(const char *f1, const char *f2, const char *f3,
                         const char *f4, const char *f5)
{
	static const int xs[5] = {2, 66, 130, 194, 258};
	const char *labels[5] = {f1, f2, f3, f4, f5};
	ui_fill_rect(0, 216, UI_W, 24, C_BG);
	ui_fill_rect(0, 215, UI_W, 1, C_BLUE);
	for (int i = 0; i < 5; i++) {
		if (labels[i] != NULL && labels[i][0])
			ui_text(xs[i], 225, 1, C_FG, C_BG, labels[i]);
		if (i < 4)
			ui_fill_rect(xs[i] + 58, 220, 1, 14, C_MUTED);
	}
}

/* ------------------------------------------------------------------------- */
/* Settings persistence                                                      */
/* ------------------------------------------------------------------------- */

static void apply_theme_now(void)
{
	ce_screen_force_redraw();
	s_redraw = true;
}

static void save_settings(void)
{
	nvs_handle_t h;
	if (nvs_open("ce_ui", NVS_READWRITE, &h) != ESP_OK)
		return;
	nvs_set_u8(h, "theme", (uint8_t) s_theme);
	nvs_set_u16(h, "sleep", (uint16_t) s_sleep_sec);
	nvs_set_u8(h, "overlay", s_overlay ? 1 : 0);
	nvs_commit(h);
	nvs_close(h);
}

static void load_settings(void)
{
	nvs_handle_t h;
	uint8_t u8;
	uint16_t u16;

	if (nvs_open("ce_ui", NVS_READONLY, &h) != ESP_OK)
		return;
	if (nvs_get_u8(h, "theme", &u8) == ESP_OK && u8 < CE_THEME_COUNT)
		s_theme = u8;
	if (nvs_get_u16(h, "sleep", &u16) == ESP_OK)
		s_sleep_sec = u16;
	if (nvs_get_u8(h, "overlay", &u8) == ESP_OK)
		s_overlay = u8 != 0;
	nvs_close(h);
}

int ce_ui_theme(void) { return s_theme; }
const char *ce_ui_theme_name(int theme)
{
	switch (theme) {
	case CE_THEME_DARK: return "Dark";
	case CE_THEME_HIGH_CONTRAST: return "High contrast";
	default: return "TI-84 CE";
	}
}

void ce_ui_set_theme(int theme)
{
	if (theme < 0 || theme >= CE_THEME_COUNT)
		theme = 0;
	if (s_theme == theme)
		return;
	s_theme = theme;
	apply_theme_now();
	save_settings();
}

int ce_ui_sleep_sec(void) { return s_sleep_sec; }
void ce_ui_set_sleep_sec(int seconds)
{
	if (seconds < 0)
		seconds = 0;
	s_sleep_sec = seconds;
	ce_screen_set_idle_timeout_ms(seconds == 0 ? 0 : (uint32_t) seconds * 1000);
	save_settings();
}

bool ce_ui_overlay_enabled(void) { return s_overlay; }
void ce_ui_set_overlay_enabled(bool on)
{
	s_overlay = on;
	if (s_khicas_active)
		ce_screen_force_redraw();
	s_redraw = true;
	save_settings();
}

/* ------------------------------------------------------------------------- */
/* Key input helpers                                                         */
/* ------------------------------------------------------------------------- */

static bool key_enter(int k)
{
	return k == KEY_CTRL_EXE || k == KEY_CTRL_OK || k == KEY_CHAR_CR;
}
static bool key_back(int k)
{
	return k == KEY_CTRL_EXIT || k == KEY_CTRL_AC || k == KEY_CTRL_QUIT;
}

/* Wait up to timeout_ms for a KEY_* from any input source (serial, web, ...).
 * Also implements the UI idle blank timeout. Returns 0 on timeout. */
static TickType_t s_last_activity;
static bool s_ui_blanked;

static int ui_wait_key(int timeout_ms)
{
	int waited = 0;
	while (waited < timeout_ms) {
		int k = ce_input_key();
		if (k != 0) {
			s_last_activity = xTaskGetTickCount();
			s_ui_blanked = false;
			return k;
		}
		if (!s_ui_blanked && s_sleep_sec > 0 &&
		    (xTaskGetTickCount() - s_last_activity) >= pdMS_TO_TICKS(s_sleep_sec * 1000))
		{
			ce_screen_backlight(0);
			s_ui_blanked = true;
		}
		vTaskDelay(pdMS_TO_TICKS(10));
		waited += 10;
	}
	return 0;
}

/* ------------------------------------------------------------------------- */
/* Splash screen                                                             */
/* ------------------------------------------------------------------------- */

static void splash_draw(int progress, const char *msg)
{
	char tbuf[16];
	time_t now = ce_time_get_epoch();
	struct tm t;
	localtime_r(&now, &t);
	snprintf(tbuf, sizeof tbuf, "%02d:%02d", t.tm_hour, t.tm_min);

	ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
	/* top hairline and brand mark */
	ui_fill_rect(0, 0, UI_W, 3, C_BLUE);
	ui_fill_rect(0, UI_H - 3, UI_W, 3, C_BLUE);

	/* geometric calculator emblem */
	int cx = UI_W / 2, cy = 74;
	ui_fill_rect(cx - 34, cy - 30, 68, 60, C_BLUE);
	ui_fill_rect(cx - 28, cy - 24, 56, 22, C_BG);
	ui_fill_rect(cx - 25, cy + 4, 12, 8, C_GREEN);
	ui_fill_rect(cx - 8, cy + 4, 12, 8, C_YELLOW);
	ui_fill_rect(cx + 9, cy + 4, 12, 8, C_BG);
	ui_fill_rect(cx - 25, cy + 17, 12, 6, C_BG);
	ui_fill_rect(cx - 8, cy + 17, 12, 6, C_BG);
	ui_fill_rect(cx + 9, cy + 17, 12, 6, C_RED);

	ui_text_center(cx, 118, 3, C_FG, C_BG, "KhiCAS");
	ui_text_center(cx, 150, 1, C_MUTED, C_BG, "TI-84 Plus CE style CAS calculator");

	/* status row: clock + chip + battery */
	ui_time_str(tbuf, sizeof tbuf);
	ui_text(22, 34, 1, C_FG, C_BG, tbuf);
	ui_text(UI_W - 58, 34, 1, C_FG, C_BG, "ESP32-S3");
	draw_battery(UI_W - 96, 34);

	/* progress bar */
	int bx = 60, by = 180, bw = 200, bh = 10;
	ui_frame(bx, by, bw, bh, C_FG, 1);
	if (progress < 0) progress = 0;
	if (progress > 100) progress = 100;
	int fw = (bw - 4) * progress / 100;
	if (fw > 0)
		ui_fill_rect(bx + 2, by + 2, fw, bh - 4, C_GREEN);
	if (msg != NULL && msg[0] != 0)
		ui_text_center(cx, 198, 1, C_MUTED, C_BG, msg);
	ui_text_center(cx, 224, 1, C_MUTED, C_BG, "Launcher  .  KhiCAS  .  Studio");
}

static void splash_present(int progress, const char *msg)
{
	ce_screen_lock();
	splash_draw(progress, msg);
	ce_screen_unlock();
	ce_screen_flush();
}

void ce_ui_splash_begin(void)
{
	s_splash_progress = 0;
	splash_present(0, "Starting up...");
}

void ce_ui_splash_progress(int percent, const char *msg)
{
	s_splash_progress = clamp_i(percent, 0, 100);
	splash_present(s_splash_progress, msg);
}

void ce_ui_splash_finish(void)
{
	/* Animate the remaining progress; any key skips immediately. */
	int p = s_splash_progress;
	const char *steps[] = {"Loading modules...", "Preparing workspace...", "Ready"};
	while (p < 100) {
		int k = ce_input_key();
		if (k != 0)
			break;
		p += 8;
		if (p > 100) p = 100;
		splash_present(p, steps[p < 45 ? 0 : (p < 85 ? 1 : 2)]);
		vTaskDelay(pdMS_TO_TICKS(35));
	}
	vTaskDelay(pdMS_TO_TICKS(120));
	/* Drain any keys pressed during startup so the launcher starts clean. */
	while (ce_input_key() != 0) {}
}

/* ------------------------------------------------------------------------- */
/* Launcher home                                                             */
/* ------------------------------------------------------------------------- */

enum { APP_CALC, APP_FILES, APP_SETTINGS, APP_THEME, APP_ABOUT, APP_COUNT };

static const char *k_app_names[APP_COUNT] = {
	"Calculator", "Files", "Settings", "Theme", "About"
};

static int s_home_sel;

static void draw_app_icon(int app, int cx, int cy, int fg, int accent)
{
	switch (app) {
	case APP_CALC: icon_calculator(cx, cy, fg, accent); break;
	case APP_FILES: icon_files(cx, cy, fg, accent); break;
	case APP_SETTINGS: icon_settings(cx, cy, fg, accent); break;
	case APP_THEME: icon_theme(cx, cy, fg, accent); break;
	default: icon_about(cx, cy, fg, accent); break;
	}
}

static void home_draw(void)
{
	ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
	draw_statusbar();
	ui_text(14, 24, 2, C_FG, C_BG, "KhiCAS CE");
	ui_fill_rect(14, 42, UI_W - 28, 1, C_MUTED);

	for (int i = 0; i < APP_COUNT; i++) {
		int col = i % 3, row = i / 3;
		int x = 14 + col * 99, y = 48 + row * 82, w = 92, h = 76;
		bool sel = i == s_home_sel;
		if (sel) {
			ui_fill_rect(x, y, w, h, C_BLUE);
			ui_fill_rect(x + 2, y + 2, w - 4, h - 4, C_BG);
			ui_frame(x, y, w, h, C_BLUE, 2);
		} else {
			ui_frame(x, y, w, h, C_MUTED, 1);
		}
		int fg = sel ? C_BLUE : C_FG;
		int accent = sel ? C_GREEN : C_BLUE;
		draw_app_icon(i, x + w / 2, y + 28, fg, accent);
		ui_text_center(x + w / 2, y + 54, 1, C_FG, C_BG, k_app_names[i]);
	}
	/* Current theme name sits beside the title, clear of the softkey bar. */
	char th[32];
	snprintf(th, sizeof th, "Theme: %s", ce_ui_theme_name(s_theme));
	ui_text_right(UI_W - 14, 29, 1, C_MUTED, C_BG, th);
	draw_softbar("Calc", "Files", "Settings", "Theme", "About");
}

static void files_run(void);
static void settings_run(void);
static void about_run(void);

static void home_run(void)
{
	for (;;) {
		ce_screen_lock();
		s_vram = ce_screen_vram();
		home_draw();
		ce_screen_unlock();
		ce_screen_flush();

		int k = ui_wait_key(250);
		if (s_redraw) {
			s_redraw = false;
			continue;
		}
		if (k == 0)
			continue;
		bool changed = false;
		if (k == KEY_CTRL_LEFT) { s_home_sel = s_home_sel % 3 == 0 ? s_home_sel + 2 : s_home_sel - 1; changed = true; }
		else if (k == KEY_CTRL_RIGHT) { s_home_sel = s_home_sel % 3 == 2 ? s_home_sel - 2 : s_home_sel + 1; changed = true; }
		else if (k == KEY_CTRL_UP) { s_home_sel = (s_home_sel + 3) % APP_COUNT; changed = true; }
		else if (k == KEY_CTRL_DOWN) { s_home_sel = (s_home_sel + 3) % APP_COUNT; changed = true; }
		else if (key_enter(k)) {
			switch (s_home_sel) {
			case APP_CALC: return;
			case APP_FILES: files_run(); s_redraw = false; break;
			case APP_SETTINGS: settings_run(); s_redraw = false; break;
			case APP_THEME: ce_ui_set_theme((s_theme + 1) % CE_THEME_COUNT); s_redraw = false; break;
			case APP_ABOUT: about_run(); s_redraw = false; break;
			}
			changed = true;
		} else if (k == KEY_CTRL_F1) { return; }
		else if (k == KEY_CTRL_F2) { files_run(); changed = true; }
		else if (k == KEY_CTRL_F3) { settings_run(); changed = true; }
		else if (k == KEY_CTRL_F4) { ce_ui_set_theme((s_theme + 1) % CE_THEME_COUNT); changed = true; }
		else if (k == KEY_CTRL_F5) { about_run(); changed = true; }
		if (changed)
			s_redraw = false;
	}
}

/* ------------------------------------------------------------------------- */
/* Files app                                                                 */
/* ------------------------------------------------------------------------- */

#define FILE_MAX 40
#define FILE_NAME_CAP 48

static struct {
	char name[FILE_MAX][FILE_NAME_CAP];
	uint64_t size[FILE_MAX];
	int count;
	int sel;
	int top;
} s_files;

static int files_cmp(const char *a, const char *b) { return strcasecmp(a, b); }

static void files_refresh(void)
{
	DIR *d = opendir("/storage");
	struct dirent *e;

	s_files.count = 0;
	if (d != NULL) {
		while ((e = readdir(d)) != NULL && s_files.count < FILE_MAX) {
			if (e->d_name[0] == '.')
				continue;
			snprintf(s_files.name[s_files.count], FILE_NAME_CAP, "%.*s", FILE_NAME_CAP - 1, e->d_name);
			char path[96];
			struct stat st;
			snprintf(path, sizeof path, "/storage/%.64s", e->d_name);
			s_files.size[s_files.count] = (stat(path, &st) == 0) ? (uint64_t) st.st_size : 0;
			s_files.count++;
		}
		closedir(d);
	}
	for (int i = 1; i < s_files.count; i++) {
		char n[FILE_NAME_CAP];
		uint64_t sz;
		snprintf(n, sizeof n, "%s", s_files.name[i]);
		sz = s_files.size[i];
		int j = i - 1;
		while (j >= 0 && files_cmp(s_files.name[j], n) > 0) {
			snprintf(s_files.name[j + 1], FILE_NAME_CAP, "%s", s_files.name[j]);
			s_files.size[j + 1] = s_files.size[j];
			j--;
		}
		snprintf(s_files.name[j + 1], FILE_NAME_CAP, "%s", n);
		s_files.size[j + 1] = sz;
	}
	if (s_files.sel >= s_files.count)
		s_files.sel = s_files.count > 0 ? s_files.count - 1 : 0;
	if (s_files.sel < 0)
		s_files.sel = 0;
}

static void files_draw(void)
{
	ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
	draw_statusbar();
	char head[64];
	uint64_t total = 0, freeb = 0;
	ce_fs_info(&total, &freeb);
	snprintf(head, sizeof head, "Files  %u/%u KB free", (unsigned) (freeb / 1024),
	         (unsigned) (total / 1024));
	ui_text(6, 24, 1, C_FG, C_BG, "Files / AppVars");
	ui_text_right(UI_W - 6, 24, 1, C_MUTED, C_BG, head);
	ui_fill_rect(6, 35, UI_W - 12, 1, C_MUTED);

	int rows = 9;
	if (s_files.count == 0) {
		ui_text_center(UI_W / 2, 100, 1, C_MUTED, C_BG, "No files in /storage");
		ui_text_center(UI_W / 2, 116, 1, C_MUTED, C_BG, "Scripts and examples will appear here");
	} else {
		if (s_files.sel < s_files.top) s_files.top = s_files.sel;
		if (s_files.sel >= s_files.top + rows) s_files.top = s_files.sel - rows + 1;
		for (int i = 0; i < rows && s_files.top + i < s_files.count; i++) {
			int idx = s_files.top + i;
			int y = 40 + i * 18;
			bool sel = idx == s_files.sel;
			if (sel)
				ui_fill_rect(4, y - 1, UI_W - 8, 16, C_BLUE);
			int fg = sel ? sel_text_color() : C_FG;
			char name[40], sz[16];
			ui_fit(name, sizeof name, s_files.name[idx], 31);
			fmt_size(sz, sizeof sz, s_files.size[idx]);
			ui_text(10, y + 2, 1, fg, sel ? C_BLUE : C_BG, name);
			ui_text_right(UI_W - 10, y + 2, 1, fg, sel ? C_BLUE : C_BG, sz);
		}
	}
	draw_softbar("Refresh", "Delete", "", "View", "Back");
}

static bool delete_dialog(const char *name)
{
	for (;;) {
		ce_screen_lock();
		ui_fill_rect(36, 78, 248, 84, C_BG);
		ui_frame(36, 78, 248, 84, C_RED, 2);
		ui_text_center(UI_W / 2, 90, 1, C_FG, C_BG, "Delete this file?");
		char nm[40];
		ui_fit(nm, sizeof nm, name, 34);
		ui_text_center(UI_W / 2, 110, 1, C_RED, C_BG, nm);
		ui_text_center(UI_W / 2, 134, 1, C_MUTED, C_BG, "F1: Delete    F5: Cancel");
		ce_screen_unlock();
		ce_screen_flush();
		int k = ui_wait_key(200);
		if (k == KEY_CTRL_F1 || key_enter(k))
			return true;
		if (k == KEY_CTRL_F5 || key_back(k))
			return false;
	}
}

static void file_view(const char *name)
{
	char path[96];
	snprintf(path, sizeof path, "/storage/%s", name);
	FILE *fp = fopen(path, "rb");
	if (fp == NULL)
		return;
	char data[1400];
	size_t n = fread(data, 1, sizeof data - 1, fp);
	fclose(fp);
	data[n] = 0;
	for (;;) {
		ce_screen_lock();
		ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
		draw_statusbar();
		char hdr[48];
		ui_fit(hdr, sizeof hdr, name, 34);
		ui_text(6, 23, 1, C_FG, C_BG, hdr);
		ui_fill_rect(6, 34, UI_W - 12, 1, C_MUTED);
		/* Render up to 14 wrapped lines. */
		ui_fill_rect(6, 38, UI_W - 12, 172, C_BG);
		int l = 0, c = 0, px = 6, py = 40;
		for (size_t i = 0; i < n && l < 14; i++) {
			char ch = data[i];
			if (ch == '\r') continue;
			if (ch == '\n' || c >= 52) {
				l++; c = 0; px = 6; py = 40 + l * 11;
				if (ch == '\n') continue;
				if (l >= 14) break;
			}
			if (ch < 32 || ch > 126) ch = '.';
			char one[2] = {ch, 0};
			ui_text(px + c * 6, py, 1, C_FG, C_BG, one);
			c++;
		}
		draw_softbar("", "", "", "", "Back");
		ce_screen_unlock();
		ce_screen_flush();
		int k = ui_wait_key(200);
		if (k == KEY_CTRL_F5 || key_back(k) || key_enter(k))
			return;
	}
}

static void files_run(void)
{
	files_refresh();
	s_files.sel = 0;
	s_files.top = 0;
	for (;;) {
		ce_screen_lock();
		files_draw();
		ce_screen_unlock();
		ce_screen_flush();
		int k = ui_wait_key(200);
		if (s_redraw) { s_redraw = false; files_refresh(); continue; }
		if (k == 0) continue;
		if (k == KEY_CTRL_UP && s_files.count > 0) { s_files.sel = (s_files.sel + s_files.count - 1) % s_files.count; }
		else if (k == KEY_CTRL_DOWN && s_files.count > 0) { s_files.sel = (s_files.sel + 1) % s_files.count; }
		else if (k == KEY_CTRL_PAGEUP && s_files.count > 0) { s_files.sel = clamp_i(s_files.sel - 9, 0, s_files.count - 1); }
		else if (k == KEY_CTRL_PAGEDOWN && s_files.count > 0) { s_files.sel = clamp_i(s_files.sel + 9, 0, s_files.count - 1); }
		else if (k == KEY_CTRL_F1) { files_refresh(); }
		else if (k == KEY_CTRL_F2 && s_files.count > 0) {
			if (delete_dialog(s_files.name[s_files.sel])) {
				char path[96];
				snprintf(path, sizeof path, "/storage/%s", s_files.name[s_files.sel]);
				remove(path);
				files_refresh();
			}
		} else if ((key_enter(k) || k == KEY_CTRL_F4) && s_files.count > 0) {
			file_view(s_files.name[s_files.sel]);
		} else if (k == KEY_CTRL_F5 || key_back(k)) {
			return;
		}
	}
}

/* ------------------------------------------------------------------------- */
/* Settings app                                                              */
/* ------------------------------------------------------------------------- */

static void time_edit_run(void)
{
	time_t now = ce_time_get_epoch();
	struct tm t;
	localtime_r(&now, &t);
	int hour = t.tm_hour, minute = t.tm_min, field = 0;

	for (;;) {
		ce_screen_lock();
		ui_fill_rect(40, 55, 240, 130, C_BG);
		ui_frame(40, 55, 240, 130, C_BLUE, 2);
		ui_text_center(UI_W / 2, 67, 1, C_FG, C_BG, "Set time (24h)");
		char hbuf[8], mbuf[8], line[16];
		snprintf(hbuf, sizeof hbuf, "%02d", hour);
		snprintf(mbuf, sizeof mbuf, "%02d", minute);
		snprintf(line, sizeof line, "%02d:%02d", hour, minute);
		/* draw two large fields with the active one highlighted */
		int hx = 92, mx = 176;
		if (field == 0) ui_fill_rect(hx - 6, 88, 50, 38, C_BLUE);
		if (field == 1) ui_fill_rect(mx - 6, 88, 50, 38, C_BLUE);
		int fg0 = field == 0 ? sel_text_color() : C_FG;
		int fg1 = field == 1 ? sel_text_color() : C_FG;
		ui_text(hx, 94, 3, fg0, field == 0 ? C_BLUE : C_BG, hbuf);
		ui_text(hx + 54, 94, 3, C_FG, C_BG, ":");
		ui_text(mx, 94, 3, fg1, field == 1 ? C_BLUE : C_BG, mbuf);
		ui_text_center(UI_W / 2, 146, 1, C_MUTED, C_BG, "Up/Down change  Left/Right field");
		ui_text_center(UI_W / 2, 162, 1, C_MUTED, C_BG, "Enter save  F5 cancel");
		(void) line;
		ce_screen_unlock();
		ce_screen_flush();
		int k = ui_wait_key(200);
		if (k == 0) continue;
		if (k == KEY_CTRL_LEFT || k == KEY_CTRL_RIGHT) field = 1 - field;
		else if (k == KEY_CTRL_UP) {
			if (field == 0) hour = (hour + 1) % 24; else minute = (minute + 1) % 60;
		} else if (k == KEY_CTRL_DOWN) {
			if (field == 0) hour = (hour + 23) % 24; else minute = (minute + 59) % 60;
		} else if (key_enter(k)) {
			localtime_r(&now, &t);
			t.tm_hour = hour; t.tm_min = minute; t.tm_sec = 0; t.tm_isdst = -1;
			ce_time_set_epoch(mktime(&t));
			return;
		} else if (k == KEY_CTRL_F5 || key_back(k)) {
			return;
		}
	}
}

static const int k_sleep_opts[] = {0, 30, 60, 120, 300};
static const char *k_sleep_names[] = {"Off", "30 s", "1 min", "2 min", "5 min"};

static int sleep_label_idx(int sec)
{
	for (int i = 0; i < 5; i++)
		if (k_sleep_opts[i] == sec) return i;
	return 3;
}

static void settings_draw(int sel)
{
	char val[40];
	ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
	draw_statusbar();
	ui_text(8, 24, 2, C_FG, C_BG, "Settings");
	ui_fill_rect(8, 43, UI_W - 16, 1, C_MUTED);

	const char *labels[5] = {"Theme", "Sleep", "Set time", "Status bar", "Back"};
	const int y0 = 49, row_h = 21;
	for (int i = 0; i < 5; i++) {
		int y = y0 + i * row_h;
		bool s = i == sel;
		if (s)
			ui_fill_rect(6, y - 2, UI_W - 12, 19, C_BLUE);
		int fg = s ? sel_text_color() : C_FG;
		int bg = s ? C_BLUE : C_BG;
		ui_text(12, y + 2, 1, fg, bg, labels[i]);
		val[0] = 0;
		switch (i) {
		case 0: snprintf(val, sizeof val, "%s", ce_ui_theme_name(s_theme)); break;
		case 1: snprintf(val, sizeof val, "%s", k_sleep_names[sleep_label_idx(s_sleep_sec)]); break;
		case 2: {
			time_t now = ce_time_get_epoch();
			struct tm t;
			localtime_r(&now, &t);
			snprintf(val, sizeof val, "%02d:%02d", t.tm_hour, t.tm_min);
			break;
		}
		case 3: snprintf(val, sizeof val, "%s", s_overlay ? "On" : "Off"); break;
		default: break;
		}
		if (val[0])
			ui_text_right(UI_W - 12, y + 2, 1, fg, bg, val);
	}
	ui_text_center(UI_W / 2, 204, 1, C_MUTED, C_BG, "Up/Down move  Left/Right change  Enter edit");
	draw_softbar("", "", "", "", "Back");
}

static void settings_run(void)
{
	int sel = 0;
	for (;;) {
		ce_screen_lock();
		settings_draw(sel);
		ce_screen_unlock();
		ce_screen_flush();
		int k = ui_wait_key(200);
		if (s_redraw) { s_redraw = false; continue; }
		if (k == 0) continue;
		if (k == KEY_CTRL_UP) sel = (sel + 4) % 5;
		else if (k == KEY_CTRL_DOWN) sel = (sel + 1) % 5;
		else if (k == KEY_CTRL_LEFT || k == KEY_CTRL_RIGHT) {
			int dir = k == KEY_CTRL_RIGHT ? 1 : -1;
			switch (sel) {
			case 0: ce_ui_set_theme((s_theme + dir + CE_THEME_COUNT) % CE_THEME_COUNT); break;
			case 1: {
				int idx = (sleep_label_idx(s_sleep_sec) + dir + 5) % 5;
				ce_ui_set_sleep_sec(k_sleep_opts[idx]);
				break;
			}
			case 2: time_edit_run(); break;
			case 3: ce_ui_set_overlay_enabled(!s_overlay); break;
			default: break;
			}
		} else if (key_enter(k)) {
			switch (sel) {
			case 0: ce_ui_set_theme((s_theme + 1) % CE_THEME_COUNT); break;
			case 1: {
				int idx = (sleep_label_idx(s_sleep_sec) + 1) % 5;
				ce_ui_set_sleep_sec(k_sleep_opts[idx]);
				break;
			}
			case 2: time_edit_run(); break;
			case 3: ce_ui_set_overlay_enabled(!s_overlay); break;
			case 4: return;
			}
		} else if (k == KEY_CTRL_F5 || key_back(k)) {
			return;
		}
	}
}

/* ------------------------------------------------------------------------- */
/* About                                                                     */
/* ------------------------------------------------------------------------- */

static void about_run(void)
{
	for (;;) {
		ce_screen_lock();
		ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
		draw_statusbar();
		ui_text(8, 24, 2, C_FG, C_BG, "About");
		ui_fill_rect(8, 43, UI_W - 16, 1, C_MUTED);
		char buf[96];
		int y = 52;
		ui_text(10, y, 1, C_FG, C_BG, "KhiCAS@ESP32  firmware v0.2.0"); y += 16;
		ui_text(10, y, 1, C_MUTED, C_BG, "ESP32-S3 N16R8, 16 MB flash + 8 MB PSRAM"); y += 14;
		ui_text(10, y, 1, C_MUTED, C_BG, "KhiCAS / giac CAS + CE launcher"); y += 18;
		size_t in_free = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
		size_t ps_free = heap_caps_get_free_size(MALLOC_CAP_SPIRAM);
		snprintf(buf, sizeof buf, "Heap: %u KB internal, %u KB PSRAM",
		         (unsigned) (in_free / 1024), (unsigned) (ps_free / 1024));
		ui_text(10, y, 1, C_FG, C_BG, buf); y += 14;
		uint64_t total = 0, freeb = 0;
		ce_fs_info(&total, &freeb);
		snprintf(buf, sizeof buf, "Storage: %u KB free / %u KB",
		         (unsigned) (freeb / 1024), (unsigned) (total / 1024));
		ui_text(10, y, 1, C_FG, C_BG, buf); y += 14;
		time_t now = ce_time_get_epoch();
		struct tm t;
		localtime_r(&now, &t);
		snprintf(buf, sizeof buf, "Clock: %04d-%02d-%02d %02d:%02d:%02d %s",
		         t.tm_year + 1900, t.tm_mon + 1, t.tm_mday,
		         t.tm_hour, t.tm_min, t.tm_sec,
		         ce_time_is_valid() ? "(synced)" : "(not synced)");
		ui_text(10, y, 1, C_FG, C_BG, buf); y += 14;
		snprintf(buf, sizeof buf, "Build: %s %s", __DATE__, __TIME__);
		ui_text(10, y, 1, C_MUTED, C_BG, buf); y += 18;
		ui_text(10, y, 1, C_CYAN, C_BG, "Serial keyboard + launcher + KhiCAS"); y += 13;
		ui_text(10, y, 1, C_MUTED, C_BG, "WiFi web archived (stable power)");
		draw_softbar("", "", "", "", "Back");
		ce_screen_unlock();
		ce_screen_flush();
		int k = ui_wait_key(200);
		if (k == 0) continue;
		if (k == KEY_CTRL_F5 || key_back(k) || key_enter(k))
			return;
	}
}

/* ------------------------------------------------------------------------- */
/* Public entry points                                                       */
/* ------------------------------------------------------------------------- */

void ce_ui_launcher_run(void)
{
	s_khicas_active = false;
	s_redraw = false;
	home_run(); /* returns when Calculator was chosen */
}

void ce_ui_set_khicas_active(bool active)
{
	s_khicas_active = active;
	if (active)
		ce_screen_force_redraw();
}

void ce_ui_request_redraw(void)
{
	s_redraw = true;
	if (s_khicas_active)
		ce_screen_force_redraw();
}

/* Global top status bar overlay, called by ce_screen_flush while its lock is
 * held. Only active while KhiCAS owns the display, so the launcher/settings
 * screens draw their own identical bar without double work. */
static void overlay_hook(uint8_t *vram)
{
	if (!s_inited || !s_khicas_active || !s_overlay)
		return;
	uint8_t *save = s_vram;
	s_vram = vram;
	draw_statusbar();
	s_vram = save;
}

esp_err_t ce_ui_init(void)
{
	s_vram = ce_screen_vram();
	if (s_vram == NULL)
		return ESP_ERR_INVALID_STATE;

	load_settings();
	ce_screen_set_idle_timeout_ms(s_sleep_sec == 0 ? 0 : (uint32_t) s_sleep_sec * 1000);
	ce_screen_set_palette_hook(palette_transform);
	ce_screen_set_overlay_hook(overlay_hook);
	s_last_activity = xTaskGetTickCount();
	s_ui_blanked = false;
	s_inited = true;
	ESP_LOGI(TAG, "UI ready: theme=%s sleep=%ds overlay=%s",
	         ce_ui_theme_name(s_theme), s_sleep_sec,
	         s_overlay ? "on" : "off");
	return ESP_OK;
}
