/* ce_apps.c - Studio launcher and built-in apps (files, examples, reference, settings, system, help). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <dirent.h>
#include <sys/stat.h>
#include <time.h>
#include <math.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_heap_caps.h"

#include "ce_port.h"
#include "ui_internal.h"

static bool s_launch_requested;

static int clamp_i(int v, int lo, int hi)
{
	if (v < lo) return lo;
	if (v > hi) return hi;
	return v;
}

static void launch_script(const char *name)
{
	ui_set_launch_script(name);
	s_launch_requested = true;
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

/* ------------------------------------------------------------------------- */
/* Small modal helpers                                                       */
/* ------------------------------------------------------------------------- */

static bool confirm_dialog(const char *title, const char *msg)
{
	for (;;) {
		ce_screen_lock();
		ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
		draw_statusbar();
		ui_fill_round_rect(36, 82, 248, 86, 8, C_SURFACE);
		ui_frame_round_rect(36, 82, 248, 86, 8, C_BLUE, 2);
		ui_text_center(UI_W / 2, 94, 1, C_FG, C_SURFACE, title);
		ui_text_center(UI_W / 2, 116, 1, C_MUTED, C_SURFACE, msg);
		ui_text_center(UI_W / 2, 140, 1, C_FG, C_SURFACE, "F1: Yes    F5: No");
		ce_screen_unlock();
		ce_screen_flush();
		int k = ui_wait_key_clock(1000);
		if (k == KEY_CTRL_F1 || key_enter(k)) return true;
		if (k == KEY_CTRL_F5 || key_back(k)) return false;
	}
}

static void toast(const char *msg)
{
	ce_screen_lock();
	int w = ui_text_width(msg, 1) + 28;
	int x = (UI_W - w) / 2;
	ui_fill_round_rect(x, 170, w, 26, 6, C_FG);
	ui_text(x + 14, 177, 1, C_BG, C_FG, msg);
	ce_screen_unlock();
	ce_screen_flush();
	vTaskDelay(pdMS_TO_TICKS(650));
}

static int draw_wrapped(int x, int y, int cols, int line_h, int fg, int bg,
                        const char *text, int max_lines)
{
	int lines = 0;
	char line[64];

	if (text == NULL) return y;
	while (*text && lines < max_lines) {
		int n = 0;
		while (*text && *text != '\n') {
			if (n >= cols) break;
			char ch = *text++;
			if (ch == '\r' || ch == '\t') ch = ' ';
			if (ch < 32 || ch > 126) ch = '.';
			line[n++] = ch;
		}
		if (*text == '\n') text++;
		line[n] = 0;
		ui_text(x, y, 1, fg, bg, line);
		y += line_h;
		lines++;
	}
	return y;
}

/* ------------------------------------------------------------------------- */
/* Home                                                                      */
/* ------------------------------------------------------------------------- */

enum { APP_CALC, APP_FILES, APP_EXAMPLES, APP_REFERENCE, APP_SETTINGS,
       APP_THEME, APP_SYSTEM, APP_HELP, APP_GRAPHEST, APP_DATA, APP_COUNT };

static const char *k_app_names[APP_COUNT] = {
	"Calculator", "Files", "Examples", "Reference",
	"Settings", "Themes", "System", "Help", "Graphest", "Data"
};

static int app_accent(int app)
{
	switch (app) {
	case APP_CALC: return C_BLUE;
	case APP_FILES: return C_CYAN;
	case APP_EXAMPLES: return C_GREEN;
	case APP_REFERENCE: return C_ORANGE;
	case APP_SETTINGS: return C_MUTED;
	case APP_THEME: return C_YELLOW;
	case APP_SYSTEM: return C_RED;
	case APP_GRAPHEST: return C_CYAN;
	case APP_DATA: return C_ORANGE;
	default: return C_BLUE;
	}
}

static void icon_calculator(int cx, int cy, int c, int a)
{
	ui_fill_round_rect(cx - 13, cy - 15, 26, 30, 4, c);
	ui_fill_round_rect(cx - 9, cy - 11, 18, 9, 2, a);
	for (int r = 0; r < 3; r++)
		for (int k = 0; k < 3; k++)
			ui_fill_rect(cx - 9 + k * 7, cy + 2 + r * 4, 4, 3, a);
}

static void icon_files(int cx, int cy, int c, int a)
{
	ui_fill_round_rect(cx - 14, cy - 12, 14, 6, 2, a);
	ui_fill_round_rect(cx - 14, cy - 8, 28, 22, 3, c);
	ui_fill_round_rect(cx - 10, cy - 3, 20, 3, 1, a);
	ui_fill_round_rect(cx - 10, cy + 3, 13, 3, 1, a);
}

static void icon_examples(int cx, int cy, int c, int a)
{
	ui_fill_round_rect(cx - 12, cy - 15, 24, 30, 3, c);
	ui_fill_round_rect(cx - 8, cy - 11, 16, 5, 2, a);
	for (int i = 0; i < 2; i++) ui_fill_rect(cx - 8, cy + 2 + i * 4, 10, 2, a);
	for (int i = 0; i < 8; i++) {
		int w = i < 4 ? i + 1 : 8 - i;
		ui_fill_rect(cx - 1, cy - 3 + i, w / 2 + 1, 1, a);
	}
}

static void icon_reference(int cx, int cy, int c, int a)
{
	ui_text(cx - 15, cy - 15, 2, c, -1, "fx");
	ui_fill_round_rect(cx - 16, cy + 16, 32, 3, 1, a);
}

static void icon_settings(int cx, int cy, int c, int a)
{
	for (int i = 0; i < 8; i++) {
		int dx = (int) (cos(i * 45 * 3.14159265 / 180.0) * 11);
		int dy = (int) (sin(i * 45 * 3.14159265 / 180.0) * 11);
		ui_line(cx, cy, cx + dx, cy + dy, c);
	}
	ui_circle(cx, cy, 9, c, true);
	ui_circle(cx, cy, 4, a, true);
}

static void icon_themes(int cx, int cy, int c, int a)
{
	ui_circle(cx, cy, 13, c, false);
	for (int y = -12; y <= 12; y++) {
		for (int x = 0; x <= 12; x++) {
			if (x * x + y * y <= 144) ui_px(cx + x, cy + y, a);
		}
	}
}

static void icon_system(int cx, int cy, int c, int a)
{
	ui_fill_round_rect(cx - 11, cy - 11, 22, 22, 3, c);
	ui_fill_round_rect(cx - 5, cy - 5, 10, 10, 2, a);
	for (int i = -8; i <= 8; i += 4) {
		ui_fill_rect(cx - 15, cy + i, 4, 2, c);
		ui_fill_rect(cx + 11, cy + i, 4, 2, c);
		ui_fill_rect(cx + i, cy - 15, 2, 4, c);
		ui_fill_rect(cx + i, cy + 11, 2, 4, c);
	}
}

static void icon_help(int cx, int cy, int c, int a)
{
	ui_circle(cx, cy, 14, c, false);
	ui_text_center(cx, cy - 6, 2, a, -1, "?");
}

static void icon_graphest(int cx, int cy, int c, int a)
{
	ui_frame(cx - 15, cy - 12, 30, 24, c, 1);
	for (int i = -12; i <= 12; i++) {
		int yy = (int)(6.0 * sin((i + 12) * 3.14159265 / 9.0));
		if (yy < -10) yy = -10;
		if (yy > 10) yy = 10;
		ui_fill_rect(cx + i, cy + yy, 2, 2, a);
	}
}

static void icon_data(int cx, int cy, int c, int a)
{
	ui_frame(cx - 15, cy - 11, 30, 22, c, 1);
	for (int i = 0; i < 3; i++) ui_fill_rect(cx - 15, cy - 5 + i * 5, 30, 1, c);
	for (int i = 0; i < 4; i++) ui_fill_rect(cx - 9 + i * 6, cy - 11, 1, 22, c);
	ui_fill_rect(cx - 14, cy - 4, 5, 4, a);
	ui_fill_rect(cx - 2, cy + 1, 5, 4, a);
}

static void draw_app_icon(int app, int cx, int cy, int fg, int accent)
{
	switch (app) {
	case APP_CALC: icon_calculator(cx, cy, fg, accent); break;
	case APP_FILES: icon_files(cx, cy, fg, accent); break;
	case APP_EXAMPLES: icon_examples(cx, cy, fg, accent); break;
	case APP_REFERENCE: icon_reference(cx, cy, fg, accent); break;
	case APP_SETTINGS: icon_settings(cx, cy, fg, accent); break;
	case APP_THEME: icon_themes(cx, cy, fg, accent); break;
	case APP_SYSTEM: icon_system(cx, cy, fg, accent); break;
	case APP_GRAPHEST: icon_graphest(cx, cy, fg, accent); break;
	case APP_DATA: icon_data(cx, cy, fg, accent); break;
	default: icon_help(cx, cy, fg, accent); break;
	}
}

static void files_run(void);
static void examples_run(void);
static bool reference_run(void);
static void settings_run(void);
static void system_run(void);
static void help_run(void);
extern void graphest_run(void);
extern void table_run(void);

static void greeting_str(char *buf, size_t cap)
{
	time_t now = ce_time_get_epoch();
	struct tm t;
	localtime_r(&now, &t);
	const char *g = "Good evening";
	if (t.tm_hour >= 5 && t.tm_hour < 12) g = "Good morning";
	else if (t.tm_hour >= 12 && t.tm_hour < 18) g = "Good afternoon";
	else if (t.tm_hour < 5) g = "Good night";
	snprintf(buf, cap, "%s", g);
}

static int s_home_sel;
static int s_home_page;

static void home_draw(void)
{
	char greet[24], date[24];

	ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
	draw_statusbar();
	greeting_str(greet, sizeof greet);
	ui_date_str(date, sizeof date);
	ui_text_bold(10, 27, 2, C_FG, C_BG, "KhiCAS");
	ui_text(102, 41, 1, C_BLUE, C_BG, "STUDIO");
	ui_text_right(310, 27, 1, C_FG, C_BG, greet);
	ui_text_right(310, 43, 1, C_MUTED, C_BG, date);
	ui_fill_rect(10, 57, 36, 2, C_BLUE);

	int first = s_home_page * 9;
	char pagebuf[20];
	snprintf(pagebuf, sizeof pagebuf, "%d/%d %s", s_home_page + 1, (APP_COUNT + 8) / 9,
	         s_home_page == 0 ? "PgDn" : "PgUp");
	ui_text(160, 41, 1, C_MUTED, C_BG, pagebuf);
	for (int slot = 0; slot < 9; slot++) {
		int i = first + slot;
		if (i >= APP_COUNT) break;
		int col = slot % 3, row = slot / 3;
		int x = 10 + col * 102, y = 60 + row * 49;
		int w = 96, h = 46;
		bool sel = i == s_home_sel;
		if (sel) {
			ui_fill_round_rect(x, y, w, h, 8, C_BLUE);
		} else {
			ui_fill_round_rect(x, y, w, h, 8, C_SURFACE);
			ui_frame_round_rect(x, y, w, h, 8, C_BORDER, 1);
		}
		int fg = sel ? C_BG : C_FG;
		int accent = sel ? C_BLUE : app_accent(i);
		draw_app_icon(i, x + w / 2, y + 16, fg, accent);
		ui_text_center(x + w / 2, y + 33, 1, fg, sel ? C_BLUE : C_SURFACE, k_app_names[i]);
	}
	draw_softbar("Calc", "Files", "Exmpl", "Ref", "Set");
}

static bool home_run(void)
{
	for (;;) {
		ce_screen_lock();
		home_draw();
		ce_screen_unlock();
		ce_screen_flush();
		int k = ui_wait_key_clock(1000);
		if (k < 0) continue;
		else if (k == KEY_CTRL_PAGEDOWN && s_home_page == 0) { s_home_page = 1; s_home_sel = 9; }
		else if (k == KEY_CTRL_PAGEUP && s_home_page > 0) { s_home_page = 0; s_home_sel = 0; }
		else if (k == KEY_CTRL_LEFT || k == KEY_CTRL_RIGHT || k == KEY_CTRL_UP || k == KEY_CTRL_DOWN) {
			int first = s_home_page * 9; int n = APP_COUNT - first; if (n > 9) n = 9;
			int slot = s_home_sel - first; int col = slot % 3, row = slot / 3, rows = (n + 2) / 3;
			if (k == KEY_CTRL_LEFT) col = (col + 2) % 3;
			else if (k == KEY_CTRL_RIGHT) col = (col + 1) % 3;
			else if (k == KEY_CTRL_UP) row = (row + rows - 1) % rows;
			else row = (row + 1) % rows;
			int ns = row * 3 + col; if (ns >= n) ns = n - 1; s_home_sel = first + ns;
		}
		else if (key_enter(k) || k == KEY_CTRL_F1) {
			if (key_enter(k)) {
				switch (s_home_sel) {
				case APP_CALC: return true;
				case APP_FILES: files_run(); break;
				case APP_EXAMPLES: examples_run(); break;
				case APP_REFERENCE: if (reference_run()) return true; break;
				case APP_SETTINGS: settings_run(); break;
				case APP_THEME: ce_ui_set_theme((ce_ui_theme() + 1) % CE_THEME_COUNT); break;
				case APP_SYSTEM: system_run(); break;
				case APP_HELP: help_run(); break;
				case APP_GRAPHEST: graphest_run(); break;
				case APP_DATA: table_run(); break;
				}
				if (s_launch_requested) return true;
			} else {
				return true;
			}
		}
		else if (k == KEY_CTRL_F2) { files_run(); if (s_launch_requested) return true; }
		else if (k == KEY_CTRL_F3) { examples_run(); if (s_launch_requested) return true; }
		else if (k == KEY_CTRL_F4) { if (reference_run()) return true; }
		else if (k == KEY_CTRL_F5) { settings_run(); }
	}
}

/* ------------------------------------------------------------------------- */
/* Text pager / file viewer                                                  */
/* ------------------------------------------------------------------------- */

#define PAGE_COLS 42
#define PAGE_LINES 80
#define PAGE_VIEW 11
static char s_page[PAGE_LINES][PAGE_COLS + 1];
static int s_page_n;

static void page_load(const char *text)
{
	int n = 0;
	bool wrapped = false;
	s_page_n = 0;
	while (text != NULL && *text && s_page_n < PAGE_LINES) {
		if (wrapped)
			while (*text == ' ') text++;
		wrapped = false;
		n = 0;
		while (*text && *text != '\n' && n < PAGE_COLS) {
			char ch = *text++;
			if (ch == '\r' || ch == '\t') ch = ' ';
			if (ch < 32 || ch > 126) ch = '.';
			s_page[s_page_n][n++] = ch;
		}
		if (*text && *text != '\n' && n >= PAGE_COLS) {
			int cut = n;
			while (cut > 0 && s_page[s_page_n][cut - 1] != ' ')
				cut--;
			if (cut > 12) {
				int keep = cut - 1;
				text -= (n - keep);
				n = keep;
				while (n > 0 && s_page[s_page_n][n - 1] == ' ')
					n--;
				wrapped = true;
			} else {
				/* Long token: hard wrap at the column edge. */
				wrapped = true;
			}
		}
		s_page[s_page_n][n] = 0;
		s_page_n++;
		if (*text == '\n') text++;
	}
	if (s_page_n == 0) s_page_n = 1;
}

static void pager_run(const char *title, const char *text)
{
	int top = 0;

	page_load(text);
	for (;;) {
		ce_screen_lock();
		ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
		draw_statusbar();
		ui_text_bold(10, 25, 1, C_FG, C_BG, title);
		char pos[24];
		int first = top + 1;
		int last = top + PAGE_VIEW;
		if (last > s_page_n) last = s_page_n;
		snprintf(pos, sizeof pos, "%d-%d / %d", first, last, s_page_n);
		ui_text_right(310, 25, 1, C_MUTED, C_BG, pos);
		ui_fill_rect(10, 42, UI_W - 20, 1, C_BORDER);
		for (int i = 0; i < PAGE_VIEW && top + i < s_page_n; i++)
			ui_text(13, 48 + i * 15, 1, C_FG, C_BG, s_page[top + i]);
		draw_softbar("", "", "PgUp/PgDn", "", "Back");
		ce_screen_unlock();
		ce_screen_flush();
		int k = ui_wait_key_clock(1000);
		if (k < 0) continue;
		if (k == KEY_CTRL_UP) top = top > 0 ? top - 1 : 0;
		else if (k == KEY_CTRL_DOWN) top = top + PAGE_VIEW < s_page_n ? top + 1 : (s_page_n > PAGE_VIEW ? s_page_n - PAGE_VIEW : 0);
		else if (k == KEY_CTRL_PAGEUP) top = top > 10 ? top - 10 : 0;
		else if (k == KEY_CTRL_PAGEDOWN) top = top + 10 < s_page_n ? top + 10 : (s_page_n > PAGE_VIEW ? s_page_n - PAGE_VIEW : 0);
		else if (k == KEY_CTRL_F5 || key_back(k)) return;
		if (top > s_page_n - 1) top = s_page_n > 1 ? s_page_n - 1 : 0;
		if (top > s_page_n - PAGE_VIEW && s_page_n > PAGE_VIEW) top = s_page_n - PAGE_VIEW;
		if (top < 0) top = 0;
	}
}

/* ------------------------------------------------------------------------- */
/* Files                                                                     */
/* ------------------------------------------------------------------------- */

#define FILE_MAX 48
#define FILE_RAW_CAP 24
#define FILE_DISP_CAP 28
static struct {
	char raw[FILE_MAX][FILE_RAW_CAP];
	char disp[FILE_MAX][FILE_DISP_CAP];
	char ext[FILE_MAX][6];
	char path[FILE_MAX][64];
	uint64_t size[FILE_MAX];
	int count;
	int sel;
	int top;
} s_files;

static void files_refresh(void)
{
	DIR *d = opendir("/storage");
	struct dirent *e;

	s_files.count = 0;
	if (d != NULL) {
		while ((e = readdir(d)) != NULL && s_files.count < FILE_MAX) {
			if (e->d_name[0] == '.') continue;
			int i = s_files.count;
			char rawcopy[FILE_RAW_CAP];
			snprintf(rawcopy, sizeof rawcopy, "%.*s", FILE_RAW_CAP - 1, e->d_name);
			snprintf(s_files.raw[i], sizeof s_files.raw[i], "%s", rawcopy);
			snprintf(s_files.path[i], sizeof s_files.path[i], "/storage/%s", rawcopy);
			char hdr[5] = {0};
			FILE *fp = fopen(s_files.path[i], "rb");
			if (fp != NULL) {
				fread(hdr, 1, sizeof hdr, fp);
				fclose(fp);
			}
			struct stat st;
			s_files.size[i] = stat(s_files.path[i], &st) == 0 ? (uint64_t) st.st_size : 0;
			if (memcmp(hdr, "XCAS", 4) == 0 || memcmp(hdr, "PYCD", 4) == 0 ||
			    memcmp(hdr, "PYSC", 4) == 0 || memcmp(hdr, "TABL", 4) == 0) {
				const char *ext = memcmp(hdr, "XCAS", 4) == 0 ? "xw" : (memcmp(hdr, "TABL", 4) == 0 ? "tab" : "py");
				snprintf(s_files.ext[i], sizeof s_files.ext[i], "%s", ext);
				snprintf(s_files.disp[i], sizeof s_files.disp[i], "%.*s.%s", FILE_DISP_CAP - 6, rawcopy, ext);
			} else {
				const char *dot = strrchr(rawcopy, '.');
				if (dot != NULL && dot[1] != 0) {
					snprintf(s_files.ext[i], sizeof s_files.ext[i], "%.5s", dot + 1);
					snprintf(s_files.disp[i], sizeof s_files.disp[i], "%.*s", FILE_DISP_CAP - 1, rawcopy);
				} else {
					snprintf(s_files.ext[i], sizeof s_files.ext[i], "bin");
					snprintf(s_files.disp[i], sizeof s_files.disp[i], "%.*s", FILE_DISP_CAP - 1, rawcopy);
				}
			}
			s_files.count++;
		}
		closedir(d);
	}
	for (int i = 1; i < s_files.count; i++) {
		char disp[FILE_DISP_CAP], raw[FILE_RAW_CAP], ext[6], path[64];
		uint64_t sz = s_files.size[i];
		snprintf(disp, sizeof disp, "%s", s_files.disp[i]);
		snprintf(raw, sizeof raw, "%s", s_files.raw[i]);
		snprintf(ext, sizeof ext, "%s", s_files.ext[i]);
		snprintf(path, sizeof path, "%s", s_files.path[i]);
		int j = i - 1;
		while (j >= 0 && strcasecmp(s_files.disp[j], disp) > 0) {
			snprintf(s_files.disp[j + 1], FILE_DISP_CAP, "%s", s_files.disp[j]);
			snprintf(s_files.raw[j + 1], FILE_RAW_CAP, "%s", s_files.raw[j]);
			snprintf(s_files.ext[j + 1], 6, "%s", s_files.ext[j]);
			snprintf(s_files.path[j + 1], 64, "%s", s_files.path[j]);
			s_files.size[j + 1] = s_files.size[j];
			j--;
		}
		snprintf(s_files.disp[j + 1], FILE_DISP_CAP, "%s", disp);
		snprintf(s_files.raw[j + 1], FILE_RAW_CAP, "%s", raw);
		snprintf(s_files.ext[j + 1], 6, "%s", ext);
		snprintf(s_files.path[j + 1], 64, "%s", path);
		s_files.size[j + 1] = sz;
	}
	if (s_files.sel >= s_files.count) s_files.sel = s_files.count > 0 ? s_files.count - 1 : 0;
	if (s_files.sel < 0) s_files.sel = 0;
}

static int file_ext_color(const char *ext)
{
	if (strcmp(ext, "xw") == 0) return C_BLUE;
	if (strcmp(ext, "py") == 0) return C_GREEN;
	if (strcmp(ext, "tab") == 0) return C_YELLOW;
	if (strcmp(ext, "png") == 0) return C_BLUE;
	return C_MUTED;
}

static void draw_file_badge(int x, int y, const char *ext, bool sel)
{
	int c = sel ? C_BG : file_ext_color(ext);
	int t = sel ? C_BLUE : C_BG;
	ui_fill_round_rect(x, y, 18, 18, 3, c);
	char ch[2] = {(char) (ext[0] >= 'a' ? ext[0] - 32 : ext[0]), 0};
	ui_text(x + 5, y + 2, 1, t, c, ch);
}

static void files_draw(void)
{
	ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
	draw_statusbar();
	ui_text_bold(10, 24, 2, C_FG, C_BG, "Files");
	uint64_t total = 0, freeb = 0;
	ce_fs_info(&total, &freeb);
	char info[48], fsize[16];
	fmt_size(fsize, sizeof fsize, freeb);
	if (s_files.count > 0)
		snprintf(info, sizeof info, "%d/%d  %s free", s_files.sel + 1, s_files.count, fsize);
	else
		snprintf(info, sizeof info, "%s free", fsize);
	ui_text_right(310, 38, 1, C_MUTED, C_BG, info);
	ui_fill_rect(10, 55, UI_W - 20, 1, C_BORDER);

	if (s_files.count == 0) {
		ui_text_center(UI_W / 2, 112, 1, C_FG, C_BG, "No files yet");
		ui_text_center(UI_W / 2, 132, 1, C_MUTED, C_BG, "Open Examples to install built-in scripts");
	} else {
		int rows = 7;
		if (s_files.sel < s_files.top) s_files.top = s_files.sel;
		if (s_files.sel >= s_files.top + rows) s_files.top = s_files.sel - rows + 1;
		for (int i = 0; i < rows && s_files.top + i < s_files.count; i++) {
			int idx = s_files.top + i;
			int y = 61 + i * 21;
			bool sel = idx == s_files.sel;
			if (sel) ui_fill_round_rect(6, y, 308, 19, 4, C_BLUE);
			int fg = sel ? C_BG : C_FG;
			int bg = sel ? C_BLUE : C_BG;
			draw_file_badge(11, y + 1, s_files.ext[idx], sel);
			ui_text(35, y + 3, 1, fg, bg, s_files.disp[idx]);
			char sz[16];
			fmt_size(sz, sizeof sz, s_files.size[idx]);
			ui_text_right(306, y + 3, 1, sel ? C_BG : C_MUTED, bg, sz);
		}
		draw_scrollbar(315, 61, rows * 21 - 2, s_files.count, rows, s_files.top);
	}
	draw_softbar("Open", "Del", "", "View", "Back");
}

static int read_file_text(const char *raw, char *out, size_t cap)
{
	char path[64];
	FILE *fp;
	unsigned char hdr[5];
	size_t n;

	if (cap < 2) return 0;
	snprintf(path, sizeof path, "/storage/%.*s", FILE_RAW_CAP - 1, raw);
	fp = fopen(path, "rb");
	if (fp == NULL) { out[0] = 0; return 0; }
	n = fread(hdr, 1, sizeof hdr, fp);
	/* The AppVar payload begins right after the 4-byte subtype + 0 byte. */
	if (!(n == 5 && (memcmp(hdr, "XCAS", 4) == 0 || memcmp(hdr, "PYCD", 4) == 0 ||
	                 memcmp(hdr, "PYSC", 4) == 0 || memcmp(hdr, "TABL", 4) == 0)))
		fseek(fp, 0, SEEK_SET);
	n = fread(out, 1, cap - 1, fp);
	fclose(fp);
	out[n] = 0;
	return 1;
}

static char s_file_text[3072];

static void view_file(int idx)
{
	char title[40];
	snprintf(title, sizeof title, "%.*s", 38, s_files.disp[idx]);
	if (strcmp(s_files.ext[idx], "png") == 0) {
		char msg[320];
		snprintf(msg, sizeof msg,
		         "PNG image (320x240)\n\nFile: /storage/%s\nSize: %llu bytes\n\nExported by the KhiCAS 3D viewer (STO> saves the current view). Copy the file from the storage partition to a PC to view or archive the picture.\n\nPress F5 or EXIT to return.",
		         s_files.raw[idx], (unsigned long long) s_files.size[idx]);
		pager_run(title, msg);
		return;
	}
	read_file_text(s_files.raw[idx], s_file_text, sizeof s_file_text);
	pager_run(title, s_file_text);
}

static void launch_file(int idx)
{
	char fname[40];
	if (strchr(s_files.raw[idx], '.') != NULL)
		snprintf(fname, sizeof fname, "%s", s_files.disp[idx]);
	else
		snprintf(fname, sizeof fname, "%s.%s", s_files.raw[idx], s_files.ext[idx]);
	launch_script(fname);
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
		int k = ui_wait_key_clock(1000);
		if (k < 0) continue;
		if (k == KEY_CTRL_UP && s_files.count > 0) s_files.sel = (s_files.sel + s_files.count - 1) % s_files.count;
		else if (k == KEY_CTRL_DOWN && s_files.count > 0) s_files.sel = (s_files.sel + 1) % s_files.count;
		else if (k == KEY_CTRL_PAGEUP && s_files.count > 0) s_files.sel = clamp_i(s_files.sel - 7, 0, s_files.count - 1);
		else if (k == KEY_CTRL_PAGEDOWN && s_files.count > 0) s_files.sel = clamp_i(s_files.sel + 7, 0, s_files.count - 1);
		else if (k == KEY_CTRL_F2 && s_files.count > 0) {
			if (confirm_dialog("Delete this file?", s_files.disp[s_files.sel])) {
				ce_fs_forget(s_files.raw[s_files.sel]);
				remove(s_files.path[s_files.sel]);
				files_refresh();
			}
		} else if (k == KEY_CTRL_F4 && s_files.count > 0) {
			view_file(s_files.sel);
		} else if ((key_enter(k) || k == KEY_CTRL_F1) && s_files.count > 0) {
			if (strcmp(s_files.ext[s_files.sel], "xw") == 0 || strcmp(s_files.ext[s_files.sel], "py") == 0) {
				launch_file(s_files.sel);
				return;
			}
			view_file(s_files.sel);
		} else if (k == KEY_CTRL_F5 || key_back(k)) {
			return;
		}
	}
}

/* ------------------------------------------------------------------------- */
/* Examples                                                                  */
/* ------------------------------------------------------------------------- */

static int s_ex_sel, s_ex_top;

static void examples_draw(void)
{
	ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
	draw_statusbar();
	ui_text_bold(10, 24, 2, C_FG, C_BG, "Examples");
	char cnt[16];
	snprintf(cnt, sizeof cnt, "%d scripts", ce_examples_count());
	ui_text_right(310, 38, 1, C_MUTED, C_BG, cnt);
	ui_fill_rect(10, 55, UI_W - 20, 1, C_BORDER);

	int rows = 6;
	if (s_ex_sel < s_ex_top) s_ex_top = s_ex_sel;
	if (s_ex_sel >= s_ex_top + rows) s_ex_top = s_ex_sel - rows + 1;
	for (int i = 0; i < rows && s_ex_top + i < ce_examples_count(); i++) {
		int idx = s_ex_top + i;
		const ce_example_info_t *ex = ce_examples_get(idx);
		int y = 61 + i * 23;
		bool sel = idx == s_ex_sel;
		if (sel) ui_fill_round_rect(6, y, 308, 21, 4, C_BLUE);
		int fg = sel ? C_BG : C_FG;
		int bg = sel ? C_BLUE : C_BG;
		ui_text(12, y + 4, 1, fg, bg, ex->title);
		int cc = strcmp(ex->ext, "py") == 0 ? (sel ? C_BG : C_GREEN) : (sel ? C_BG : C_BLUE);
		ui_text_right(306, y + 4, 1, cc, bg, ex->category);
	}
	draw_scrollbar(315, 61, rows * 23 - 2, ce_examples_count(), rows, s_ex_top);
	const ce_example_info_t *cur = ce_examples_get(s_ex_sel);
	if (cur != NULL) ui_text(10, 200, 1, C_MUTED, C_BG, cur->desc);
	draw_softbar("Run", "", "", "View", "Back");
}

static void examples_run(void)
{
	s_ex_sel = 0;
	s_ex_top = 0;
	for (;;) {
		ce_screen_lock();
		examples_draw();
		ce_screen_unlock();
		ce_screen_flush();
		int k = ui_wait_key_clock(1000);
		if (k < 0) continue;
		int n = ce_examples_count();
		if (k == KEY_CTRL_UP && n > 0) s_ex_sel = (s_ex_sel + n - 1) % n;
		else if (k == KEY_CTRL_DOWN && n > 0) s_ex_sel = (s_ex_sel + 1) % n;
		else if (k == KEY_CTRL_F4) {
			char text[1500], title[32];
			const ce_example_info_t *ex = ce_examples_get(s_ex_sel);
			if (ex != NULL) {
				ce_examples_read(s_ex_sel, text, sizeof text);
				snprintf(title, sizeof title, "%s.%s", ex->id, ex->ext);
				pager_run(title, text);
			}
		} else if (key_enter(k) || k == KEY_CTRL_F1) {
			const ce_example_info_t *ex = ce_examples_get(s_ex_sel);
			if (ex != NULL) {
				ce_examples_install(false);
				char fname[32];
				snprintf(fname, sizeof fname, "%s.%s", ex->id, ex->ext);
				launch_script(fname);
				return;
			}
		} else if (k == KEY_CTRL_F5 || key_back(k)) {
			return;
		}
	}
}

/* ------------------------------------------------------------------------- */
/* Reference                                                                 */
/* ------------------------------------------------------------------------- */

typedef struct {
	const char *name;
	const char *desc;
	const char *example;
} ref_item_t;

typedef struct {
	const char *name;
	const ref_item_t *items;
	int count;
	const char *ext;   /* KhiCAS AppVar subtype/extension when running an item */
} ref_cat_t;

#define REF_ITEMS(arr) ((int) (sizeof(arr) / sizeof((arr)[0])))

static const ref_item_t k_ref_const[] = {
	{"pi", "3.141592653589793", "evalf(pi)"},
	{"e", "2.718281828459045", "exp(1)"},
	{"c (light)", "299792458 m/s", "299792458"},
	{"g", "9.80665 m/s^2", "9.80665"},
	{"G", "6.67430e-11 m^3/(kg s^2)", "6.67430e-11"},
	{"h (Planck)", "6.62607015e-34 J s", "6.62607015e-34"},
	{"NA", "6.02214076e23 /mol", "6.02214076e23"},
	{"kB", "1.380649e-23 J/K", "1.380649e-23"},
	{"R (gas)", "8.314462618 J/(mol K)", "8.314462618"},
	{"F (Faraday)", "96485.33212 C/mol", "96485.33212"},
	{"me (electron)", "9.1093837e-31 kg", "9.1093837e-31"},
	{"mp (proton)", "1.67262192e-27 kg", "1.67262192e-27"},
};

static const ref_item_t k_ref_algebra[] = {
	{"factor", "Factor a polynomial over the rationals.", "factor(x^4-1)"},
	{"expand", "Expand products and powers.", "expand((x+1)^5)"},
	{"simplify", "Simplify trigonometric and algebraic expressions.", "simplify(sin(x)^2+cos(x)^2)"},
	{"solve", "Solve equations symbolically or numerically.", "solve(x^2-5*x+6=0,x)"},
	{"partfrac", "Partial fraction decomposition.", "partfrac(1/(x^2-1),x)"},
	{"subst", "Substitute a value into an expression.", "subst(x^2+1,x,3)"},
};

static const ref_item_t k_ref_calc[] = {
	{"diff", "Differentiate an expression.", "diff(sin(x)*exp(-x^2),x)"},
	{"integrate", "Indefinite or definite integral.", "integrate(sin(x)^2,x,0,pi)"},
	{"limit", "Limit as a variable tends to a value.", "limit((1+1/n)^n,n,infinity)"},
	{"series", "Taylor / Laurent series expansion.", "series(sin(x),x,0,6)"},
	{"sum", "Symbolic or numeric sum.", "sum(k^2,k,1,10)"},
	{"product", "Symbolic or numeric product.", "product(k,k,1,6)"},
};

static const ref_item_t k_ref_linalg[] = {
	{"matrix", "Build a matrix from rows.", "matrix([[1,2],[3,4]])"},
	{"det", "Determinant.", "det([[1,2,3],[0,4,5],[1,0,6]])"},
	{"rref", "Reduced row echelon form.", "rref([[1,2],[3,4]])"},
	{"inv", "Matrix inverse.", "inv([[1,2],[3,4]])"},
	{"transpose", "Transpose a matrix.", "transpose([[1,2],[3,4]])"},
	{"svd", "Singular values (use -2 for values only).", "svd([[1,2],[3,4]],-2)"},
};

static const ref_item_t k_ref_stats[] = {
	{"mean", "Arithmetic mean of a list.", "mean([12,15,18,22,25])"},
	{"median", "Median of a list.", "median([3,1,4,1,5,9,2])"},
	{"stddev", "Sample standard deviation.", "stddev([2,4,4,4,5,5,7,9])"},
	{"variance", "Sample variance.", "variance([2,4,4,4,5,5,7,9])"},
	{"covariance", "Covariance of two lists.", "covariance([1,2,3],[2,4,5])"},
	{"correlation", "Correlation coefficient.", "correlation([1,2,3],[2,4,5])"},
};

static const ref_item_t k_ref_python[] = {
	{"list comprehension", "Squares 0..9 (Python-compatible syntax).", "[i*i for i in range(10)]"},
	{"variables", "Assign and use Python-style names.", "a=2\nb=3\na**b"},
	{"power", "Python power operator is **.", "2**10"},
	{"range list", "Build a list with range.", "[i for i in range(5)]"},
};

static const ref_cat_t k_ref_cats[] = {
	{"Constants", k_ref_const, REF_ITEMS(k_ref_const), "xw"},
	{"Algebra", k_ref_algebra, REF_ITEMS(k_ref_algebra), "xw"},
	{"Calculus", k_ref_calc, REF_ITEMS(k_ref_calc), "xw"},
	{"Linear algebra", k_ref_linalg, REF_ITEMS(k_ref_linalg), "xw"},
	{"Statistics", k_ref_stats, REF_ITEMS(k_ref_stats), "xw"},
	{"Python", k_ref_python, REF_ITEMS(k_ref_python), "py"},
};
#define REF_CAT_COUNT ((int) (sizeof k_ref_cats / sizeof k_ref_cats[0]))

static bool write_ref_demo(const char *text, const char *ext)
{
	const char *name = "refdemo";
	char path[64];
	const char *subtype = strcmp(ext, "py") == 0 ? "PYCD" : "XCAS";
	bool ok;

	snprintf(path, sizeof path, "/storage/%s", name);
	ce_fs_forget(name);
	FILE *fp = fopen(path, "wb");
	if (fp == NULL)
		return false;
	ok = fwrite(subtype, 1, 4, fp) == 4 && fputc(0, fp) != EOF && fputs(text, fp) >= 0;
	if (fclose(fp) != 0)
		ok = false;
	return ok;
}

static bool ref_detail_run(const ref_item_t *it, const char *ext)
{
	for (;;) {
		ce_screen_lock();
		ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
		draw_statusbar();
		ui_text_bold(10, 24, 2, C_FG, C_BG, it->name);
		ui_fill_rect(10, 55, UI_W - 20, 1, C_BORDER);
		int y = 64;
		y = draw_wrapped(12, y, 42, 15, C_FG, C_BG, it->desc, 4);
		y += 6;
		int lines = 1;
		for (const char *p = it->example; p != NULL && *p; p++)
			if (*p == '\n') lines++;
		if (lines > 4) lines = 4;
		ui_fill_round_rect(10, y, UI_W - 20, 36 + 15 * lines, 6, C_SURFACE);
		ui_text(18, y + 8, 1, C_MUTED, C_SURFACE, "Example");
		draw_wrapped(18, y + 26, 40, 15, C_BLUE, C_SURFACE, it->example, lines);
		ui_text(12, 198, 1, C_MUTED, C_BG, "F1: run this example in KhiCAS");
		draw_softbar("Run", "", "", "", "Back");
		ce_screen_unlock();
		ce_screen_flush();
		int k = ui_wait_key_clock(1000);
		if (k < 0) continue;
		if (k == KEY_CTRL_F5 || key_back(k)) return false;
		if (k == KEY_CTRL_F1 || key_enter(k)) {
			if (write_ref_demo(it->example, ext)) {
				char fname[24];
				snprintf(fname, sizeof fname, "refdemo.%s", ext);
				launch_script(fname);
				return true;
			}
			toast("Could not save example");
		}
	}
}

static bool ref_items_run(int ci)
{
	const ref_cat_t *cat = &k_ref_cats[ci];
	int sel = 0, top = 0;
	for (;;) {
		if (sel < top) top = sel;
		if (sel >= top + 7) top = sel - 7 + 1;
		ce_screen_lock();
		ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
		draw_statusbar();
		ui_text_bold(10, 24, 2, C_FG, C_BG, cat->name);
		char pos[16];
		snprintf(pos, sizeof pos, "%d/%d", sel + 1, cat->count);
		ui_text_right(310, 38, 1, C_MUTED, C_BG, pos);
		ui_fill_rect(10, 55, UI_W - 20, 1, C_BORDER);
		for (int i = 0; i < 7 && top + i < cat->count; i++) {
			int idx = top + i;
			int y = 63 + i * 21;
			bool s = idx == sel;
			if (s) ui_fill_round_rect(6, y, 308, 19, 4, C_BLUE);
			ui_text(12, y + 3, 1, s ? C_BG : C_FG, s ? C_BLUE : C_BG, cat->items[idx].name);
			ui_text_right(304, y + 3, 1, s ? C_BG : C_MUTED, s ? C_BLUE : C_BG, ">");
		}
		draw_scrollbar(315, 63, 7 * 21 - 2, cat->count, 7, top);
		draw_softbar("Open", "", "", "", "Back");
		ce_screen_unlock();
		ce_screen_flush();
		int k = ui_wait_key_clock(1000);
		if (k < 0) continue;
		if (k == KEY_CTRL_UP && cat->count > 0) sel = (sel + cat->count - 1) % cat->count;
		else if (k == KEY_CTRL_DOWN && cat->count > 0) sel = (sel + 1) % cat->count;
		else if ((key_enter(k) || k == KEY_CTRL_F1) && cat->count > 0) {
			if (ref_detail_run(&cat->items[sel], cat->ext))
				return true;
		} else if (k == KEY_CTRL_F5 || key_back(k)) return false;
	}
}

static bool reference_run(void)
{
	int sel = 0;
	for (;;) {
		ce_screen_lock();
		ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
		draw_statusbar();
		ui_text_bold(10, 24, 2, C_FG, C_BG, "Reference");
		ui_text_right(310, 38, 1, C_MUTED, C_BG, "commands & constants");
		ui_fill_rect(10, 55, UI_W - 20, 1, C_BORDER);
		for (int i = 0; i < REF_CAT_COUNT; i++) {
			int y = 63 + i * 23;
			bool s = i == sel;
			if (s) ui_fill_round_rect(6, y, 308, 21, 4, C_BLUE);
			ui_text(12, y + 4, 1, s ? C_BG : C_FG, s ? C_BLUE : C_BG, k_ref_cats[i].name);
			char c[16]; snprintf(c, sizeof c, "%d", k_ref_cats[i].count);
			ui_text_right(304, y + 4, 1, s ? C_BG : C_MUTED, s ? C_BLUE : C_BG, c);
		}
		draw_softbar("Open", "", "", "", "Back");
		ce_screen_unlock();
		ce_screen_flush();
		int k = ui_wait_key_clock(1000);
		if (k < 0) continue;
		if (k == KEY_CTRL_UP) sel = (sel + REF_CAT_COUNT - 1) % REF_CAT_COUNT;
		else if (k == KEY_CTRL_DOWN) sel = (sel + 1) % REF_CAT_COUNT;
		else if (key_enter(k) || k == KEY_CTRL_F1) {
			if (ref_items_run(sel))
				return true;
		} else if (k == KEY_CTRL_F5 || key_back(k)) return false;
	}
}

/* ------------------------------------------------------------------------- */
/* Settings                                                                  */
/* ------------------------------------------------------------------------- */

static const int k_sleep_opts[] = {0, 30, 60, 120, 300};
static const char *k_sleep_names[] = {"Off", "30 s", "1 min", "2 min", "5 min"};

static int sleep_label_idx(int sec)
{
	for (int i = 0; i < 5; i++) if (k_sleep_opts[i] == sec) return i;
	return 3;
}

static int days_in_month(int y, int m)
{
	static const int d[] = {31,28,31,30,31,30,31,31,30,31,30,31};
	if (m < 1 || m > 12) return 30;
	if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) return 29;
	return d[m - 1];
}

static void draw_field(int x, int y, int selected, const char *val)
{
	int w = (int) strlen(val) * 14;
	if (selected) {
		ui_fill_round_rect(x - 4, y - 2, w + 8, 30, 4, C_BLUE);
		ui_text(x, y, 2, C_BG, C_BLUE, val);
	} else {
		ui_text(x, y, 2, C_FG, C_SURFACE, val);
	}
}

static void datetime_edit_run(void)
{
	time_t now = ce_time_get_epoch();
	struct tm t;
	localtime_r(&now, &t);
	int Y = t.tm_year + 1900, M = t.tm_mon + 1, D = t.tm_mday;
	int H = t.tm_hour, Mi = t.tm_min;
	int field = 0;

	for (;;) {
		ce_screen_lock();
		ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
		draw_statusbar();
		ui_fill_round_rect(28, 64, 264, 136, 8, C_SURFACE);
		ui_frame_round_rect(28, 64, 264, 136, 8, C_BLUE, 2);
		ui_text_center(UI_W / 2, 76, 1, C_FG, C_SURFACE, "Date & time");
		char yb[8], mb[4], db[4], hb[4], mib[4];
		snprintf(yb, sizeof yb, "%04d", Y);
		snprintf(mb, sizeof mb, "%02d", M);
		snprintf(db, sizeof db, "%02d", D);
		snprintf(hb, sizeof hb, "%02d", H);
		snprintf(mib, sizeof mib, "%02d", Mi);
		draw_field(90, 96, field == 0, yb);
		ui_text(146, 96, 2, C_FG, C_SURFACE, "-");
		draw_field(160, 96, field == 1, mb);
		ui_text(188, 96, 2, C_FG, C_SURFACE, "-");
		draw_field(202, 96, field == 2, db);
		draw_field(125, 132, field == 3, hb);
		ui_text(153, 132, 2, C_FG, C_SURFACE, ":");
		draw_field(167, 132, field == 4, mib);
		ui_text_center(UI_W / 2, 170, 1, C_MUTED, C_SURFACE, "Left/Right field  Up/Down value");
		ui_text_center(UI_W / 2, 184, 1, C_MUTED, C_SURFACE, "Enter save  F5 cancel");
		ce_screen_unlock();
		ce_screen_flush();
		int k = ui_wait_key_clock(1000);
		if (k < 0) continue;
		if (k == KEY_CTRL_LEFT) field = (field + 4) % 5;
		else if (k == KEY_CTRL_RIGHT) field = (field + 1) % 5;
		else if (k == KEY_CTRL_UP || k == KEY_CTRL_DOWN) {
			int dir = k == KEY_CTRL_UP ? 1 : -1;
			switch (field) {
			case 0: Y += dir; if (Y < 2024) Y = 2024; if (Y > 2099) Y = 2099; break;
			case 1: M = (M - 1 + dir + 12) % 12 + 1; break;
			case 2: D += dir; if (D < 1) D = days_in_month(Y, M); if (D > days_in_month(Y, M)) D = 1; break;
			case 3: H = (H + dir + 24) % 24; break;
			default: Mi = (Mi + dir + 60) % 60; break;
			}
			int dim = days_in_month(Y, M);
			if (D > dim) D = dim;
		} else if (key_enter(k)) {
			struct tm nt = {0};
			nt.tm_year = Y - 1900;
			nt.tm_mon = M - 1;
			nt.tm_mday = D;
			nt.tm_hour = H;
			nt.tm_min = Mi;
			nt.tm_sec = 0;
			nt.tm_isdst = -1;
			time_t e = mktime(&nt);
			if (e > 0) ce_time_set_epoch(e);
			return;
		} else if (k == KEY_CTRL_F5 || key_back(k)) {
			return;
		}
	}
}

#define SETTINGS_ROWS 7

static void settings_draw(int sel)
{
	static const char *labels[SETTINGS_ROWS] = {
		"Theme", "Sleep", "Date & time", "Status bar", "Clock", "Examples", "Back"
	};
	char val[40];

	ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
	draw_statusbar();
	ui_text_bold(10, 24, 2, C_FG, C_BG, "Settings");
	ui_fill_rect(10, 55, UI_W - 20, 1, C_BORDER);
	for (int i = 0; i < SETTINGS_ROWS; i++) {
		int y = 62 + i * 19;
		bool s = i == sel;
		if (s) ui_fill_round_rect(6, y, 308, 18, 4, C_BLUE);
		int fg = s ? C_BG : C_FG;
		int bg = s ? C_BLUE : C_BG;
		ui_text(12, y + 3, 1, fg, bg, labels[i]);
		val[0] = 0;
		switch (i) {
		case 0: snprintf(val, sizeof val, "%s", ce_ui_theme_name(ce_ui_theme())); break;
		case 1: snprintf(val, sizeof val, "%s", k_sleep_names[sleep_label_idx(ce_ui_sleep_sec())]); break;
		case 2: {
			time_t now = ce_time_get_epoch(); struct tm t; localtime_r(&now, &t);
			snprintf(val, sizeof val, "%04d-%02d-%02d", t.tm_year + 1900, t.tm_mon + 1, t.tm_mday);
			break;
		}
		case 3: snprintf(val, sizeof val, "%s", ce_ui_overlay_enabled() ? "On" : "Off"); break;
		case 4: snprintf(val, sizeof val, "%s", ui_clock_24h() ? "24-hour" : "12-hour"); break;
		case 5: snprintf(val, sizeof val, "%s", "Restore"); break;
		default: break;
		}
		if (val[0]) ui_text_right(306, y + 3, 1, s ? C_BG : C_MUTED, bg, val);
	}
	ui_text_center(UI_W / 2, 198, 1, C_MUTED, C_BG, "Up/Down move   Left/Right change");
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
		int k = ui_wait_key_clock(1000);
		if (k < 0) continue;
		if (k == KEY_CTRL_UP) sel = (sel + SETTINGS_ROWS - 1) % SETTINGS_ROWS;
		else if (k == KEY_CTRL_DOWN) sel = (sel + 1) % SETTINGS_ROWS;
		else if (k == KEY_CTRL_LEFT || k == KEY_CTRL_RIGHT) {
			int dir = k == KEY_CTRL_RIGHT ? 1 : -1;
			switch (sel) {
			case 0: ce_ui_set_theme((ce_ui_theme() + dir + CE_THEME_COUNT) % CE_THEME_COUNT); break;
			case 1: {
				int idx = (sleep_label_idx(ce_ui_sleep_sec()) + dir + 5) % 5;
				ce_ui_set_sleep_sec(k_sleep_opts[idx]);
				break;
			}
			case 2: datetime_edit_run(); break;
			case 3: ce_ui_set_overlay_enabled(!ce_ui_overlay_enabled()); break;
			case 4: ui_set_clock_24h(!ui_clock_24h()); break;
			case 5: break;
			default: break;
			}
		} else if (key_enter(k)) {
			switch (sel) {
			case 0: ce_ui_set_theme((ce_ui_theme() + 1) % CE_THEME_COUNT); break;
			case 1: {
				int idx = (sleep_label_idx(ce_ui_sleep_sec()) + 1) % 5;
				ce_ui_set_sleep_sec(k_sleep_opts[idx]);
				break;
			}
			case 2: datetime_edit_run(); break;
			case 3: ce_ui_set_overlay_enabled(!ce_ui_overlay_enabled()); break;
			case 4: ui_set_clock_24h(!ui_clock_24h()); break;
			case 5: {
				if (confirm_dialog("Restore example files?", "This overwrites the 11 built-in scripts.")) {
					int n = ce_examples_install(true);
					char msg[40];
					snprintf(msg, sizeof msg, "Restored %d examples", n);
					toast(msg);
				}
				break;
			}
			case 6: return;
			}
		} else if (k == KEY_CTRL_F5 || key_back(k)) {
			return;
		}
	}
}

/* ------------------------------------------------------------------------- */
/* System / help                                                             */
/* ------------------------------------------------------------------------- */

static void system_run(void)
{
	for (;;) {
		ce_screen_lock();
		ui_fill_rect(0, 0, UI_W, UI_H, C_BG);
		draw_statusbar();
		ui_text_bold(10, 24, 2, C_FG, C_BG, "System");
		ui_fill_rect(10, 55, UI_W - 20, 1, C_BORDER);
		char buf[96];
		int y = 63;
		ui_text(12, y, 1, C_BLUE, C_BG, "KhiCAS Studio  v0.3.0"); y += 16;
		ui_text(12, y, 1, C_MUTED, C_BG, "ESP32-S3 N16R8  240 MHz  PSRAM 8 MB"); y += 16;
		ui_text(12, y, 1, C_MUTED, C_BG, "Display ST7789 320x240 SPI 80 MHz"); y += 16;
		snprintf(buf, sizeof buf, "Heap: %u KB internal, %u KB PSRAM",
		         (unsigned) (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024),
		         (unsigned) (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024));
		ui_text(12, y, 1, C_FG, C_BG, buf); y += 16;
		uint64_t total = 0, freeb = 0; ce_fs_info(&total, &freeb);
		snprintf(buf, sizeof buf, "Storage: %u KB free / %u KB",
		         (unsigned) (freeb / 1024), (unsigned) (total / 1024));
		ui_text(12, y, 1, C_FG, C_BG, buf); y += 16;
		time_t now = ce_time_get_epoch(); struct tm t; localtime_r(&now, &t);
		snprintf(buf, sizeof buf, "Clock: %04d-%02d-%02d %02d:%02d:%02d %s",
		         t.tm_year + 1900, t.tm_mon + 1, t.tm_mday, t.tm_hour, t.tm_min, t.tm_sec,
		         ce_time_is_valid() ? "(set)" : "(default)");
		ui_text(12, y, 1, C_FG, C_BG, buf); y += 16;
		snprintf(buf, sizeof buf, "Build: %s %s", __DATE__, __TIME__);
		ui_text(12, y, 1, C_MUTED, C_BG, buf); y += 16;
		ui_text(12, y, 1, C_MUTED, C_BG, "WiFi/web: archived (stable power)"); y += 16;
		ui_text(12, y, 1, C_MUTED, C_BG, "Engine: KhiCAS / giac CAS + TI-84 CE shell");
		draw_softbar("", "", "", "", "Back");
		ce_screen_unlock();
		ce_screen_flush();
		int k = ui_wait_key(1000);
		if (k < 0) continue;
		if (k == KEY_CTRL_F5 || key_back(k) || key_enter(k)) return;
	}
}

static const char k_help_text[] =
	"GETTING STARTED\n"
	"Enter / F1  Open selected app (Calculator)\n"
	"Arrows      Move the selection\n"
	"F2..F5      Home shortcuts: Files, Examples, Reference, Settings\n"
	"F5 / EXIT   Back one screen\n\n"
	"QUIT KhiCAS: press 2nd + mode, or send ESC [ k.\n"
	"The session is saved automatically and the launcher returns.\n\n"
	"FILES & PAGER\n"
	"Enter opens/runs .xw and .py scripts; F4 views any file.\n"
	"Up/Down scroll, PgUp/PgDn page, F5 returns.\n"
	"The right-edge bar shows your position in long lists.\n\n"
	"REFERENCE\n"
	"Pick a category and command, then press F1 in the detail\n"
	"card to run its example inside KhiCAS (stored as refdemo).\n\n"
	"SETTINGS\n"
	"Theme: TI-84 CE paper, Midnight dark, High contrast.\n"
	"Sleep: backlight off timeout; any key wakes the screen.\n"
	"Date & time: 5 fields, Left/Right select, Up/Down edit.\n"
	"Status bar: overlay on KhiCAS screens (clock + battery).\n"
	"Clock: 24-hour or 12-hour display.\n"
	"Examples: restore the 11 built-in example scripts.\n\n"
	"EXAMPLES & SCRIPTS\n"
	"The Examples app runs a script inside KhiCAS.\n"
	"Scripts are stored as KhiCAS AppVars in /storage.\n"
	"XCAS scripts use giac syntax, e.g. solve(2*x^2-5*x+2=0,x).\n"
	"PY scripts use giac's Python-compatible translation:\n"
	"expressions, assignments, ranges and list comprehensions.\n"
	"Built-in MicroPython is not linked in this port; micropy_init\n"
	"returns NULL, so .py files run through the giac translator.\n"
	"Use Files to view, run or delete stored scripts.\n\n"
	"SERIAL KEYPAD\n"
	"Arrows      ESC [ A/B/C/D          F1..F5  ESC O P/Q/R/S, ESC [ 15~\n"
	"PgUp/PgDn   ESC [ 5~ / 6~          Enter   CR      Del  0x7f\n"
	"Quit        ESC [ k                Screenshot  Ctrl-] (0x1d)\n"
	"Time sync   0x1f + 8-byte little-endian Unix epoch\n"
	"Linear mode 0x1c  2D mode 0x1e\n\n"
	"WiFi and the web calculator were archived because WiFi current\n"
	"pulses made the whole backlight flicker on this power supply.\n"
	"The calculator runs offline; serial keyboard and USB stay active.\n";

static void help_run(void)
{
	pager_run("Help", k_help_text);
}

void ce_apps_launcher_run(void)
{
	s_launch_requested = false;
	home_run();
}
