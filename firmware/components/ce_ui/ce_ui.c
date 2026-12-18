/* ce_ui.c - KhiCAS Studio launcher, themes, splash and status overlay. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_system.h"

#include "ce_port.h"
#include "ce_ui.h"
#include "ui_internal.h"
#include "ce_font7x13.h"

static const char *TAG = "ce_ui";

uint8_t boot_GetBatteryStatus(void);

static uint8_t *s_vram;
static bool s_inited;

static int s_theme = CE_THEME_TI84;
static int s_sleep_sec = 120;
static bool s_overlay = true;
static bool s_clock24 = true;
static volatile bool s_khicas_active;
static volatile bool s_redraw;
static int s_splash_progress;
static char s_launch_script[32];

static TickType_t s_last_activity;
static bool s_ui_blanked;

/* Bottom softkey bar shown while KhiCAS owns the screen.  KhiCAS calls
 * Printmini() for its F1-F5 legend; the hook caches the labels so the bar can
 * survive a full-screen clear and be repainted by the overlay hook. */
#define KHICAS_BAR_Y 220
#define KHICAS_BAR_SLOTS 5
#define KHICAS_BAR_LABEL_MAX 8
static char s_khicas_labels[KHICAS_BAR_SLOTS][16];
static bool s_khicas_bar_valid;

static int clamp_i(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

uint16_t ui_rgb565(int r, int g, int b)
{
	return (uint16_t) (((r * 31 / 255) << 11) | ((g * 63 / 255) << 5) | (b * 31 / 255));
}

/* ------------------------------------------------------------------------- */
/* Palette themes                                                            */
/* ------------------------------------------------------------------------- */

static void palette_khicas(const uint16_t *raw, uint16_t *out)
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
			if (mx == 255 && mn == 255) {
				nr = 247; ng = 245; nb = 239;
			} else if (mx == 0) {
				nr = 18; ng = 26; nb = 40;
			} else if (sat >= 64) {
				bool pure = (mx == 255 && mn == 0);
				if (pure && g == 255 && r == 0 && b == 0) {
					/* preserve plot-regression pure green (0,255,0) */
				} else if (pure) {
					/* keep named primaries clean */
				} else {
					nr = clamp_i(mx - (mx - r) * 88 / 100, 0, 255);
					ng = clamp_i(mx - (mx - g) * 88 / 100, 0, 255);
					nb = clamp_i(mx - (mx - b) * 88 / 100, 0, 255);
				}
			} else if (mx > 40 && mx < 220) {
				nr = clamp_i(r * 102 / 100, 0, 255);
				ng = clamp_i(g * 102 / 100, 0, 255);
				nb = clamp_i(b * 102 / 100, 0, 255);
			}
		} else if (s_theme == CE_THEME_DARK) {
			if (sat < 48) {
				int y = (mx + mn) / 2;
				if (y > 238) {
					nr = 12; ng = 17; nb = 26;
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
		} else { /* high contrast */
			if (sat < 40) {
				int y = (mx + mn) / 2;
				nr = ng = nb = y >= 128 ? 255 : 0;
			} else {
				int mid = (mx + mn) / 2;
				nr = r > mid ? 255 : 0;
				ng = g > mid ? 255 : 0;
				nb = b > mid ? 255 : 0;
			}
		}
		out[i] = ui_rgb565(nr, ng, nb);
	}
}

static void palette_ui(const uint16_t *raw, uint16_t *out)
{
	static const int tri[3][12][3] = {
		{ /* TI-84 CE paper */
			{247,245,239}, {23,32,51}, {37,99,235}, {13,148,136},
			{22,163,74}, {220,38,38}, {217,119,6}, {234,88,12},
			{118,129,146}, {255,255,255}, {235,240,247}, {203,213,227}
		},
		{ /* Midnight */
			{12,17,26}, {230,237,247}, {91,140,255}, {45,212,191},
			{52,211,153}, {248,113,113}, {251,191,36}, {251,146,60},
			{139,151,171}, {22,29,42}, {31,40,56}, {48,60,80}
		},
		{ /* High contrast */
			{255,255,255}, {0,0,0}, {0,0,255}, {0,128,128},
			{0,128,0}, {204,0,0}, {160,96,0}, {204,85,0},
			{64,64,64}, {255,255,255}, {238,238,238}, {0,0,0}
		}
	};
	static const int idx[12] = {C_BG, C_FG, C_BLUE, C_CYAN, C_GREEN, C_RED,
	                            C_YELLOW, C_ORANGE, C_MUTED, C_SURFACE,
	                            C_SURFACE2, C_BORDER};
	int t = clamp_i(s_theme, 0, CE_THEME_COUNT - 1);

	palette_khicas(raw, out);
	for (int k = 0; k < 12; k++) {
		out[idx[k]] = ui_rgb565(tri[t][k][0], tri[t][k][1], tri[t][k][2]);
		out[idx[k] + 128] = out[idx[k]];
	}
}

static void palette_hook(const uint16_t *raw, uint16_t *out)
{
	if (s_khicas_active)
		palette_khicas(raw, out);
	else
		palette_ui(raw, out);
}

/* ------------------------------------------------------------------------- */
/* Graphics primitives                                                       */
/* ------------------------------------------------------------------------- */

void ui_px(int x, int y, int c)
{
	if (x >= 0 && x < UI_W && y >= 0 && y < UI_H && s_vram != NULL)
		s_vram[y * UI_W + x] = (uint8_t) c;
}

void ui_fill_rect(int x, int y, int w, int h, int c)
{
	int x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
	int x1 = x + w > UI_W ? UI_W : x + w;
	int y1 = y + h > UI_H ? UI_H : y + h;

	if (s_vram == NULL || x1 <= x0 || y1 <= y0)
		return;
	for (int yy = y0; yy < y1; yy++)
		memset(s_vram + yy * UI_W + x0, c, (size_t) (x1 - x0));
}

void ui_frame(int x, int y, int w, int h, int c, int t)
{
	ui_fill_rect(x, y, w, t, c);
	ui_fill_rect(x, y + h - t, w, t, c);
	ui_fill_rect(x, y, t, h, c);
	ui_fill_rect(x + w - t, y, t, h, c);
}

static int round_inset(int y, int h, int r)
{
	if (r <= 0) return 0;
	if (y >= h - 1 - y)
		y = h - 1 - y;
	if (y >= r)
		return 0;
	int d = r - y;
	int s = (int) sqrt((double) (r * r - d * d));
	return r - s;
}

void ui_fill_round_rect(int x, int y, int w, int h, int r, int c)
{
	if (r > w / 2) r = w / 2;
	if (r > h / 2) r = h / 2;
	for (int yy = 0; yy < h; yy++) {
		int in = round_inset(yy, h, r);
		ui_fill_rect(x + in, y + yy, w - 2 * in, 1, c);
	}
}

void ui_frame_round_rect(int x, int y, int w, int h, int r, int c, int t)
{
	if (r > w / 2) r = w / 2;
	if (r > h / 2) r = h / 2;
	for (int yy = 0; yy < h; yy++) {
		int in = round_inset(yy, h, r);
		if (yy < t || yy >= h - t)
			ui_fill_rect(x + in, y + yy, w - 2 * in, 1, c);
		else {
			ui_fill_rect(x + in, y + yy, t, 1, c);
			ui_fill_rect(x + w - in - t, y + yy, t, 1, c);
		}
	}
}

void ui_line(int x0, int y0, int x1, int y1, int c)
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

void ui_circle(int cx, int cy, int r, int c, bool fill)
{
	for (int y = -r; y <= r; y++) {
		for (int x = -r; x <= r; x++) {
			int d2 = x * x + y * y;
			if (fill) {
				if (d2 <= r * r) ui_px(cx + x, cy + y, c);
			} else if (d2 <= r * r && d2 >= (r - 1) * (r - 1)) {
				ui_px(cx + x, cy + y, c);
			}
		}
	}
}

int ui_text(int x, int y, int scale, int fg, int bg, const char *s)
{
	if (s == NULL || scale <= 0) return x;
	int cx = x;
	for (; *s; s++) {
		unsigned char ch = (unsigned char) *s;
		if (ch < 32 || ch > 127) ch = '?';
		const uint8_t *glyph = ce_font7x13[ch - 32];
		if (bg >= 0)
			ui_fill_rect(cx, y, CE_FONT7X13_W * scale, CE_FONT7X13_H * scale, bg);
		for (int row = 0; row < CE_FONT7X13_H; row++) {
			uint8_t bits = glyph[row];
			for (int col = 0; col < CE_FONT7X13_W; col++) {
				if (bits & (1u << col)) {
					if (scale == 1)
						ui_px(cx + col, y + row, fg);
					else
						ui_fill_rect(cx + col * scale, y + row * scale, scale, scale, fg);
				}
			}
		}
		cx += CE_FONT7X13_W * scale;
	}
	return cx;
}

int ui_text_bold(int x, int y, int scale, int fg, int bg, const char *s)
{
	ui_text(x, y, scale, fg, bg, s);
	ui_text(x + 1, y, scale, fg, -1, s);
	return x + ui_text_width(s, scale) + 1;
}

int ui_text_width(const char *s, int scale)
{
	return (int) strlen(s) * CE_FONT7X13_W * scale;
}

void ui_text_center(int cx, int y, int scale, int fg, int bg, const char *s)
{
	ui_text(cx - ui_text_width(s, scale) / 2, y, scale, fg, bg, s);
}

void ui_text_right(int xr, int y, int scale, int fg, int bg, const char *s)
{
	ui_text(xr - ui_text_width(s, scale), y, scale, fg, bg, s);
}

void ui_fit(char *buf, size_t cap, const char *s, int max_chars)
{
	size_t n = 0;
	if (cap == 0) return;
	if ((int) strlen(s) <= max_chars) {
		snprintf(buf, cap, "%s", s);
		return;
	}
	int keep = max_chars > 3 ? max_chars - 3 : max_chars;
	for (; s[n] && (int) n < keep && n + 1 < cap; n++)
		buf[n] = s[n];
	if (n + 1 < cap) buf[n++] = '.';
	if (n + 1 < cap) buf[n++] = '.';
	if (n + 1 < cap) buf[n++] = '.';
	if (n >= cap) n = cap - 1;
	buf[n] = 0;
}

/* ------------------------------------------------------------------------- */
/* Clock / status bar / soft keys                                            */
/* ------------------------------------------------------------------------- */

int ui_clock_24h(void) { return s_clock24 ? 1 : 0; }

void ui_time_str(char *buf, size_t cap)
{
	time_t now = ce_time_get_epoch();
	struct tm t;
	localtime_r(&now, &t);
	if (s_clock24) {
		snprintf(buf, cap, "%02d:%02d", t.tm_hour, t.tm_min);
	} else {
		int h = t.tm_hour % 12;
		if (h == 0) h = 12;
		snprintf(buf, cap, "%d:%02d %s", h, t.tm_min, t.tm_hour >= 12 ? "PM" : "AM");
	}
}

void ui_date_str(char *buf, size_t cap)
{
	static const char *wd[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
	static const char *mo[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
	                            "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
	time_t now = ce_time_get_epoch();
	struct tm t;
	localtime_r(&now, &t);
	snprintf(buf, cap, "%s %d %s", wd[t.tm_wday % 7], t.tm_mday, mo[t.tm_mon % 12]);
}

static void draw_battery(int x, int y, int fg, int bg)
{
	int level = boot_GetBatteryStatus();
	if (level > 4) level = 4;
	if (level < 0) level = 0;
	ui_frame(x, y, 20, 11, fg, 1);
	ui_fill_rect(x + 20, y + 3, 2, 5, fg);
	int w = 16 * level / 4;
	if (w > 0)
		ui_fill_rect(x + 2, y + 2, w, 7, level <= 1 ? C_RED : C_GREEN);
	(void) bg;
}

void draw_statusbar(void)
{
	char tbuf[16];

	ui_fill_rect(0, 0, UI_W, UI_STATUS_H, C_FG);
	ui_fill_rect(0, UI_STATUS_H - 1, UI_W, 1, C_BLUE);
	ui_fill_rect(6, 5, 4, 10, C_BLUE);
	ui_text_bold(15, 3, 1, C_BG, C_FG, "KhiCAS");
	ui_text(68, 3, 1, C_MUTED, C_FG, "v0.3");
	ui_time_str(tbuf, sizeof tbuf);
	ui_text_right(286, 3, 1, C_BG, C_FG, tbuf);
	draw_battery(296, 4, C_BG, C_FG);
}

void draw_softbar(const char *f1, const char *f2, const char *f3,
                  const char *f4, const char *f5)
{
	static const int xs[5] = {0, 64, 128, 192, 256};
	const char *labels[5] = {f1, f2, f3, f4, f5};

	ui_fill_rect(0, UI_SOFT_Y, UI_W, UI_H - UI_SOFT_Y, C_BG);
	ui_fill_rect(0, UI_SOFT_Y, UI_W, 1, C_BORDER);
	for (int i = 0; i < 5; i++) {
		if (labels[i] == NULL || labels[i][0] == 0) continue;
		char kb[4];
		snprintf(kb, sizeof kb, "F%d", i + 1);
		ui_fill_round_rect(xs[i] + 4, 219, 18, 16, 3, C_BLUE);
		ui_text(xs[i] + 7, 221, 1, C_BG, C_BLUE, kb);
		ui_text(xs[i] + 26, 221, 1, C_FG, C_BG, labels[i]);
	}
}

/* Parse the shell's " label | label | label | label | label " legend into the
 * five slots.  Leading/trailing blanks are dropped; empty slots stay empty. */
static void khicas_parse_menubar(const char *menu)
{
	const char *p = menu;

	for (int i = 0; i < KHICAS_BAR_SLOTS; i++) {
		s_khicas_labels[i][0] = 0;
		if (p == NULL)
			continue;
		const char *bar = strchr(p, '|');
		size_t len = bar ? (size_t) (bar - p) : strlen(p);
		while (len > 0 && (*p == ' ' || *p == '\t')) {
			p++;
			len--;
		}
		while (len > 0 && (p[len - 1] == ' ' || p[len - 1] == '\t'))
			len--;
		if (len > sizeof(s_khicas_labels[i]) - 1)
			len = sizeof(s_khicas_labels[i]) - 1;
		memcpy(s_khicas_labels[i], p, len);
		s_khicas_labels[i][len] = 0;
		p = bar ? bar + 1 : NULL;
	}
	s_khicas_bar_valid = true;
}

static void draw_khicas_menubar(void)
{
	/* Raw CE index 3 is pure blue in all three themes (index 7 maps to
	 * magenta under High contrast because its green component is not zero). */
	const int accent = 3;

	if (!s_khicas_bar_valid)
		return;
	ui_fill_rect(0, KHICAS_BAR_Y, UI_W, UI_H - KHICAS_BAR_Y, C_FG);
	ui_fill_rect(0, KHICAS_BAR_Y, UI_W, 1, accent);
	for (int i = 1; i < KHICAS_BAR_SLOTS; i++)
		ui_fill_rect(i * (UI_W / KHICAS_BAR_SLOTS) - 1, KHICAS_BAR_Y + 5, 1, 11, 86);
	for (int i = 0; i < KHICAS_BAR_SLOTS; i++) {
		if (s_khicas_labels[i][0] == 0)
			continue;
		int x = i * (UI_W / KHICAS_BAR_SLOTS) + 1;
		int y = KHICAS_BAR_Y + 3;
		char key[2] = {(char) ('1' + i), 0};
		char fit[16];

		ui_text(x, y, 1, accent, C_FG, key);
		ui_fit(fit, sizeof fit, s_khicas_labels[i], KHICAS_BAR_LABEL_MAX);
		ui_text(x + 6, y, 1, C_BG, C_FG, fit);
	}
}

/* Themed popup menus for KhiCAS.  These run while KhiCAS owns the screen, so
 * the palette is the CE one: C_BG/C_FG/3 are the white/black/pure-blue CE
 * indices that palette_khicas maps to paper/dark/high-contrast. */
static const int KHICAS_MENU_ACCENT = 3;

static void khicas_menu_panel(int x, int y, int w, int h, const char *title)
{
	if (!s_inited || s_vram == NULL || w <= 0 || h <= 0)
		return;
	/* 1 px border, paper/dark fill, blue top rule. */
	ui_fill_round_rect(x, y, w, h, 5, C_FG);
	ui_fill_round_rect(x + 1, y + 1, w - 2, h - 2, 4, C_BG);
	ui_fill_rect(x + 8, y + 1, w - 16, 2, KHICAS_MENU_ACCENT);
	if (title != NULL && title[0] != 0) {
		char fit[32];
		ui_fit(fit, sizeof fit, title, (w - 20) / 7);
		ui_text_bold(x + 10, y + 4, 1, C_FG, -1, fit);
		ui_fill_rect(x + 10, y + 19, w - 20, 1, KHICAS_MENU_ACCENT);
	}
}

static void khicas_menu_row(int x, int y, int w, int h, const char *text,
                            int selected, int check, int is_separator)
{
	if (!s_inited || s_vram == NULL || text == NULL || w <= 0 || h <= 0)
		return;
	if (is_separator) {
		ui_fill_rect(x + 10, y + h / 2, w - 20, 1, C_FG);
		return;
	}
	if (selected) {
		/* Invert the selected row (theme fg/bg) so it stays high-contrast
		 * in all three themes, including High contrast. */
		ui_fill_round_rect(x + 4, y, w - 8, h - 1, 3, C_FG);
		ui_fill_rect(x + 4, y + 2, 3, h - 5, KHICAS_MENU_ACCENT);
	}
	/* The shell prefixes items with " 1 " / "10 "; draw the number in the
	 * accent colour and right-align it in a 2-digit column. */
	const char *p = text;
	while (*p == ' ') p++;
	const char *d = p;
	while (*d >= '0' && *d <= '9') d++;
	char num[4] = {0};
	const char *label = p;
	if (d > p && *d == ' ') {
		size_t n = (size_t) (d - p);
		if (n > 3) n = 3;
		memcpy(num, p, n);
		num[n] = 0;
		label = d + 1;
		while (*label == ' ') label++;
	}
	if (num[0] != 0)
		ui_text_right(x + 24, y + 2, 1, KHICAS_MENU_ACCENT, -1, num);
	const int label_x = x + 30;
	const int right_pad = (check >= 0) ? 30 : 12;
	int max_chars = (w - 30 - right_pad) / 7;
	if (max_chars < 4) max_chars = 4;
	char fit[48];
	ui_fit(fit, sizeof fit, label, max_chars);
	ui_text(label_x, y + 2, 1, selected ? C_BG : C_FG, -1, fit);
	if (check >= 0) {
		int bx = x + w - 24;
		ui_frame_round_rect(bx, y + 2, 13, 13, 2, KHICAS_MENU_ACCENT, 1);
		if (check)
			ui_text(bx + 3, y + 2, 1, KHICAS_MENU_ACCENT, -1, "x");
	}
}

static void khicas_menu_scrollbar(int x, int y, int w, int h,
                                  int total, int visible, int top)
{
	if (!s_inited || s_vram == NULL || visible <= 0 || total <= visible || h <= 8)
		return;
	int tx = x + w - 8;
	int track = h - 4;
	int th = track * visible / total;
	if (th < 12) th = 12;
	int ty = y + 2 + (track - th) * top / (total - visible);
	ui_fill_rect(tx + 1, y + 2, 1, track, C_FG);
	ui_fill_round_rect(tx, ty, 4, th, 2, KHICAS_MENU_ACCENT);
}

static int khicas_menubar_hook(const char *menu)
{
	if (!s_inited || menu == NULL)
		return 0;
	khicas_parse_menubar(menu);
	uint8_t *save = s_vram;
	s_vram = ce_screen_vram();
	if (s_vram != NULL)
		draw_khicas_menubar();
	s_vram = save;
	return 1;
}

/* Thin list scrollbar on the right edge; hidden when everything fits. */
void draw_scrollbar(int x, int y, int h, int total, int visible, int top)
{
	if (total <= visible || visible <= 0)
		return;
	ui_fill_round_rect(x, y, 3, h, 1, C_SURFACE2);
	int thumb_h = h * visible / total;
	if (thumb_h < 10)
		thumb_h = 10;
	int max_top = total - visible;
	if (top < 0) top = 0;
	if (top > max_top) top = max_top;
	int thumb_y = y + (h - thumb_h) * top / max_top;
	ui_fill_round_rect(x, thumb_y, 3, thumb_h, 1, C_BLUE);
}

/* ------------------------------------------------------------------------- */
/* Settings persistence                                                      */
/* ------------------------------------------------------------------------- */

void ui_save_settings(void)
{
	nvs_handle_t h;
	if (nvs_open("ce_ui", NVS_READWRITE, &h) != ESP_OK) return;
	nvs_set_u8(h, "theme", (uint8_t) s_theme);
	nvs_set_u16(h, "sleep", (uint16_t) s_sleep_sec);
	nvs_set_u8(h, "overlay", s_overlay ? 1 : 0);
	nvs_set_u8(h, "clk24", s_clock24 ? 1 : 0);
	nvs_commit(h);
	nvs_close(h);
}

static void load_settings(void)
{
	nvs_handle_t h;
	uint8_t u8;
	uint16_t u16;

	if (nvs_open("ce_ui", NVS_READONLY, &h) != ESP_OK) return;
	if (nvs_get_u8(h, "theme", &u8) == ESP_OK && u8 < CE_THEME_COUNT)
		s_theme = u8;
	if (nvs_get_u16(h, "sleep", &u16) == ESP_OK)
		s_sleep_sec = u16;
	if (nvs_get_u8(h, "overlay", &u8) == ESP_OK)
		s_overlay = u8 != 0;
	if (nvs_get_u8(h, "clk24", &u8) == ESP_OK)
		s_clock24 = u8 != 0;
	nvs_close(h);
}

static void apply_theme_now(void)
{
	ce_screen_force_redraw();
	s_redraw = true;
}

int ce_ui_theme(void) { return s_theme; }
const char *ce_ui_theme_name(int theme)
{
	switch (theme) {
	case CE_THEME_DARK: return "Midnight";
	case CE_THEME_HIGH_CONTRAST: return "High contrast";
	default: return "TI-84 CE";
	}
}

void ce_ui_set_theme(int theme)
{
	if (theme < 0 || theme >= CE_THEME_COUNT) theme = 0;
	if (s_theme == theme) return;
	s_theme = theme;
	apply_theme_now();
	ui_save_settings();
}

int ce_ui_sleep_sec(void) { return s_sleep_sec; }
void ce_ui_set_sleep_sec(int seconds)
{
	if (seconds < 0) seconds = 0;
	s_sleep_sec = seconds;
	ce_screen_set_idle_timeout_ms(seconds == 0 ? 0 : (uint32_t) seconds * 1000);
	ui_save_settings();
}

bool ce_ui_overlay_enabled(void) { return s_overlay; }
void ce_ui_set_overlay_enabled(bool on)
{
	s_overlay = on;
	if (s_khicas_active) ce_screen_force_redraw();
	s_redraw = true;
	ui_save_settings();
}

void ui_set_clock_24h(bool on)
{
	s_clock24 = on;
	s_redraw = true;
	ui_save_settings();
}

void ui_set_launch_script(const char *fname)
{
	if (fname == NULL) { s_launch_script[0] = 0; return; }
	snprintf(s_launch_script, sizeof s_launch_script, "%.*s", (int) sizeof s_launch_script - 1, fname);
}

const char *ce_ui_take_launch_script(void)
{
	return s_launch_script[0] ? s_launch_script : NULL;
}

/* ------------------------------------------------------------------------- */
/* Keys                                                                      */
/* ------------------------------------------------------------------------- */

bool key_enter(int k)
{
	return k == KEY_CTRL_EXE || k == KEY_CTRL_OK || k == KEY_CHAR_CR;
}

bool key_back(int k)
{
	return k == KEY_CTRL_EXIT || k == KEY_CTRL_AC || k == KEY_CTRL_QUIT;
}

int ui_wait_key(int timeout_ms)
{
	int waited = 0;
	while (waited < timeout_ms) {
		int k = ce_input_key();
		if (k >= 0) {
			s_last_activity = xTaskGetTickCount();
			s_ui_blanked = false;
			return k;
		}
		if (!s_ui_blanked && s_sleep_sec > 0 &&
		    (xTaskGetTickCount() - s_last_activity) >= pdMS_TO_TICKS(s_sleep_sec * 1000)) {
			ce_screen_backlight(0);
			s_ui_blanked = true;
		}
		vTaskDelay(pdMS_TO_TICKS(10));
		waited += 10;
	}
	return -1;
}

static long long s_clock_seen = -1;

static long long clock_minute_stamp(void)
{
	time_t now = ce_time_get_epoch();
	struct tm t;
	localtime_r(&now, &t);
	return ((((long long) (t.tm_year + 1900) * 100 + (t.tm_mon + 1)) * 100 +
	         t.tm_mday) * 24 + t.tm_hour) * 60 + t.tm_min;
}

int ui_wait_key_clock(int timeout_ms)
{
	int k = ui_wait_key(timeout_ms);
	long long stamp = clock_minute_stamp();

	if (k >= 0) {
		s_clock_seen = stamp;
		return k;
	}
	if (s_clock_seen < 0) {
		s_clock_seen = stamp;
		return -1;
	}
	if (stamp != s_clock_seen) {
		s_clock_seen = stamp;
		return -2;
	}
	return -1;
}

/* ------------------------------------------------------------------------- */
/* Splash screen                                                             */
/* ------------------------------------------------------------------------- */

static void splash_draw(int progress, const char *msg)
{
	char tbuf[16];
	int cx = UI_W / 2;

	ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
	ui_fill_rect(0, 0, UI_W, 4, C_BLUE);
	ui_fill_rect(0, UI_H - 4, UI_W, 4, C_BLUE);
	ui_time_str(tbuf, sizeof tbuf);
	ui_text(16, 14, 1, C_FG, C_BG, tbuf);
	ui_text_right(UI_W - 16, 14, 1, C_MUTED, C_BG, "ESP32-S3");
	draw_battery(UI_W - 58, 15, C_FG, C_BG);

	ui_fill_round_rect(cx - 34, 44, 68, 68, 12, C_BLUE);
	ui_text(cx - 11, 58, 3, C_BG, C_BLUE, "K");
	ui_text_center(cx, 122, 3, C_FG, C_BG, "KhiCAS");
	ui_text_center(cx, 164, 1, C_MUTED, C_BG, "COMPUTER ALGEBRA SYSTEM");

	int bx = 52, by = 190, bw = 216, bh = 10;
	ui_fill_round_rect(bx, by, bw, bh, 5, C_SURFACE2);
	ui_frame_round_rect(bx, by, bw, bh, 5, C_BORDER, 1);
	if (progress < 0) progress = 0;
	if (progress > 100) progress = 100;
	int fw = (bw - 4) * progress / 100;
	if (fw > 2) ui_fill_round_rect(bx + 2, by + 2, fw, bh - 4, 3, C_BLUE);
	if (msg != NULL && msg[0])
		ui_text_center(cx, 203, 1, C_MUTED, C_BG, msg);
	ui_text_center(cx, 219, 1, C_MUTED, C_BG, "v0.3  -  Studio");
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
	int p = s_splash_progress;
	const char *steps[] = {"Loading modules...", "Preparing workspace...", "Ready"};
	while (p < 100) {
		int k = ce_input_key();
		if (k >= 0) break;
		p += 10;
		if (p > 100) p = 100;
		splash_present(p, steps[p < 45 ? 0 : (p < 85 ? 1 : 2)]);
		vTaskDelay(pdMS_TO_TICKS(22));
	}
	vTaskDelay(pdMS_TO_TICKS(90));
	while (ce_input_key() >= 0) {}
}

/* ------------------------------------------------------------------------- */
/* Public entry points                                                       */
/* ------------------------------------------------------------------------- */

void ce_ui_launcher_run(void)
{
	s_khicas_active = false;
	s_khicas_bar_valid = false;
	s_redraw = false;
	s_launch_script[0] = 0;
	ce_apps_launcher_run();
}

void ce_ui_set_khicas_active(bool active)
{
	s_khicas_active = active;
	if (!active)
		s_khicas_bar_valid = false;
	if (active) ce_screen_force_redraw();
}

void ce_ui_request_redraw(void)
{
	s_redraw = true;
	if (s_khicas_active) ce_screen_force_redraw();
}

static void overlay_hook(uint8_t *vram)
{
	if (!s_inited || !s_khicas_active) return;
	uint8_t *save = s_vram;
	s_vram = vram;
	if (s_overlay)
		draw_statusbar();
	draw_khicas_menubar();
	s_vram = save;
}

esp_err_t ce_ui_init(void)
{
	s_vram = ce_screen_vram();
	if (s_vram == NULL) return ESP_ERR_INVALID_STATE;

	load_settings();
	ce_screen_set_idle_timeout_ms(s_sleep_sec == 0 ? 0 : (uint32_t) s_sleep_sec * 1000);
	ce_screen_set_palette_hook(palette_hook);
	ce_screen_set_overlay_hook(overlay_hook);
	ce_port_set_khicas_menubar_hook(khicas_menubar_hook);
	ce_port_set_khicas_menu_hooks(khicas_menu_panel, khicas_menu_row, khicas_menu_scrollbar);
	s_last_activity = xTaskGetTickCount();
	s_ui_blanked = false;
	s_inited = true;
	int wrote = ce_examples_install(false);
	ESP_LOGI(TAG, "Studio UI ready: theme=%s sleep=%ds overlay=%s clock=%s examples+%d",
	         ce_ui_theme_name(s_theme), s_sleep_sec, s_overlay ? "on" : "off",
	         s_clock24 ? "24h" : "12h", wrote);
	return ESP_OK;
}
