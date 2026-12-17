// ui_apps.c - the home menu and the flash file browser.
//
// Both screens draw into the same framebuffer as the CAS screen and share its
// palette and font through the small primitive layer calc_ui.c exports. The
// filesystem and the engine live behind the hooks in ui_apps.h.
#include <stdio.h>
#include <string.h>

#include "ui_apps.h"

// ---- home ------------------------------------------------------------------

typedef struct {
	const char *name;
	const char *sub;
	int app;
	int file_mode;
} home_item_t;

// Subtitles must fit the 177 px left after the icon: 29 small-font cells.
// Subtitles must fit the 88 px left inside a tile: 16 small cells.
static const home_item_t s_home_items[4] = {
	{"CAS",    "Algebra", APP_CAS,   0},
	{"PLOT",   "Graphing", APP_PLOT,  0},
	{"FILES",  "Flash disk", APP_FILES, 0},
	{"SCRIPT", "Run a file", APP_FILES, 1},
};

static int s_home_sel;

// ---- files -----------------------------------------------------------------

#define FILES_MAX 48
#define VIEW_COLS 38   /* (LCD_W - 4) / CR_SMALL_ADV */

static ui_file_t s_files[FILES_MAX];
static int s_file_count;
static int s_file_sel;
static int s_file_mode;   /* 0 = browse, 1 = pick a script */
static int s_viewing;     /* 1 = showing a file */
static char s_view_name[40];
static char s_view_buf[4096];
static int s_view_len;
static int s_view_scroll;
static int s_del_pending = -1;

static int is_script(const char *name)
{
	size_t n = strlen(name);

	if (n > 4 && (strcmp(name + n - 4, ".txt") == 0 || strcmp(name + n - 4, ".TXT") == 0))
		return 1;
	if (n > 5 && (strcmp(name + n - 5, ".prgm") == 0 || strcmp(name + n - 5, ".PRGM") == 0))
		return 1;
	return 0;
}

static void files_load(void)
{
	ui_file_t f;
	int i = 0;

	s_file_count = 0;
	s_file_sel = 0;
	s_del_pending = -1;
	while (s_file_count < FILES_MAX && ui_fs_list(i++, &f) == 0) {
		if (s_file_mode == 1 && !is_script(f.name))
			continue;
		s_files[s_file_count++] = f;
	}
	if (s_file_count == 0 && s_file_mode == 1) {
		// nothing matched: fall back to showing everything so the disk is browsable
		s_file_mode = 0;
		files_load();
	}
}

void ui_files_init(void)
{
	s_viewing = 0;
	files_load();
}

void ui_files_set_mode(int mode)
{
	s_file_mode = mode;
	s_viewing = 0;
	files_load();
}

int ui_files_busy(void) { return 0; }

static void size_text(char *buf, int cap, long n)
{
	if (n < 1024)
		snprintf(buf, cap, "%ld B", n);
	else if (n < 1024 * 1024)
		snprintf(buf, cap, "%ld.%01ld K", n / 1024, (n % 1024) * 10 / 1024);
	else if (n < 1024L * 1024 * 1024)
		snprintf(buf, cap, "%ld.%01ld M", n / (1024 * 1024), (n % (1024 * 1024)) * 10 / (1024 * 1024));
	else
		snprintf(buf, cap, "%ld.%01ld G", n / (1024L * 1024 * 1024),
		         (n % (1024L * 1024 * 1024)) * 10 / (1024L * 1024 * 1024));
}

static void draw_view(uint16_t *fb)
{
	int y = UI_STATUS_H + 6;
	const char *p = s_view_buf;
	int line = 0;

	ui_status_bar(fb, s_view_name, is_script(s_view_name) ? "script" : "text");
	ui_clipset(0, UI_STATUS_H, LCD_W, UI_HINT_Y);
	while (*p && line < s_view_scroll) {          /* skip lines above the window */
		while (*p && *p != '\n')
			p++;
		if (*p)
			p++;
		line++;
	}
	while (*p && y < UI_HINT_Y - 4) {
		char tmp[64];
		int n = 0;

		// Break on pixel width, not on a cell count: the font is proportional, so
		// counting characters overflows on wide text and wastes space on narrow.
		while (*p && *p != '\n' && *p != '\r' && n < (int) sizeof tmp - 2) {
			tmp[n] = *p;
			tmp[n + 1] = 0;
			if (ui_text_width(tmp, 1) > LCD_W - 12)
				break;
			if ((unsigned char) *p >= 0x20)
				n++;
			p++;
		}
		tmp[n] = 0;
		ui_text(fb, 5, y + 9, tmp, 1, UI_COL_TEXT);
		y += 13;
		if (*p == '\r')
			p++;
		if (*p == '\n')
			p++;
	}
	ui_clipall();
	ui_fill(fb, 0, UI_HINT_Y, LCD_W, LCD_H - UI_HINT_Y, UI_COL_BG);
	ui_text(fb, 5, UI_HINT_Y + 10,
	        is_script(s_view_name) ? "ENTER run  UP/DN scroll  ESC back"
	                               : "UP/DN scroll  ESC back", 1, UI_COL_DIM);
}

void ui_files_draw(uint16_t *fb)
{
	char buf[40];
	int i, y;

	if (s_viewing) {
		draw_view(fb);
		return;
	}

	ui_status_bar(fb, s_file_mode == 1 ? "SCRIPT" : "FILES", "");
	ui_fill(fb, 0, UI_STATUS_H, LCD_W, UI_HINT_Y - UI_STATUS_H, UI_COL_BG);
	if (s_file_count == 0) {
		ui_text(fb, 8, 60, "no files on the disk", 0, UI_COL_DIM);
		ui_text(fb, 8, 80, "send one with :write name.txt", 1, UI_COL_DIM);
	} else {
		y = UI_STATUS_H + 6;
		for (i = 0; i < s_file_count && y < UI_HINT_Y - 24; i++) {
			int sel = (i == s_file_sel);
			int ty = y + 16;

			if (sel)
				ui_round(fb, 3, y + 1, LCD_W - 6, 24, 4, UI_COL_BAR);
			/* a small page mark: an outline with a folded corner, not a solid block */
			{
				uint16_t ink = sel ? UI_COL_ACC : UI_COL_MENUB;

				ui_fill(fb, 8, ty - 12, 7, 1, ink);
				ui_fill(fb, 8, ty - 12, 1, 11, ink);
				ui_fill(fb, 14, ty - 12, 1, 11, ink);
				ui_fill(fb, 8, ty - 2, 7, 1, ink);
				ui_fill(fb, 11, ty - 12, 1, 3, ink);
				ui_fill(fb, 12, ty - 10, 1, 3, ink);
			}
			ui_text(fb, 20, ty, s_files[i].name, 1, sel ? UI_COL_ACC : UI_COL_TEXT);
			size_text(buf, sizeof buf, s_files[i].size);
			ui_text(fb, LCD_W - 8 - ui_text_width(buf, 1), ty, buf, 1, UI_COL_DIM);
			if (!sel && i + 1 < s_file_count)
				ui_fill(fb, 20, y + 26, LCD_W - 28, 1, UI_COL_SEP);
			y += 28;
		}
		if (s_file_count > i)
			ui_text(fb, LCD_W - 14, UI_HINT_Y - 18, "+", 1, UI_COL_DIM);
	}

	ui_fill(fb, 0, UI_HINT_Y, LCD_W, LCD_H - UI_HINT_Y, UI_COL_BG);
	if (s_del_pending >= 0)
		ui_text(fb, 5, UI_HINT_Y + 10, "DEL again erases it", 1, UI_COL_ERR);
	else
		ui_text(fb, 5, UI_HINT_Y + 10,
		        s_file_mode == 1 ? "ENTER run  ESC back" : "ENTER open  DEL erase  F2 rescan",
		        1, UI_COL_DIM);
}

static void open_file(const char *name)
{
	int n = ui_fs_read(name, s_view_buf, (int) sizeof s_view_buf - 1);

	if (n < 0)
		n = 0;
	s_view_buf[n] = 0;
	s_view_len = n;
	s_view_scroll = 0;
	snprintf(s_view_name, sizeof s_view_name, "%s", name);
	s_viewing = 1;
}

void ui_files_key(int key)
{
	if (s_viewing) {
		switch (key) {
		case KEY_UP:
			if (s_view_scroll > 0)
				s_view_scroll--;
			return;
		case KEY_DOWN:
			s_view_scroll++;
			return;
		case KEY_ENTER:
			if (is_script(s_view_name) && s_view_len > 0) {
				ui_apps_script_start(s_view_name);
				ui_apps_switch(APP_CAS);
			}
			return;
		case KEY_ESCAPE:
			s_viewing = 0;
			return;
		default:
			return;
		}
	}

	switch (key) {
	case KEY_UP:
		if (s_file_sel > 0)
			s_file_sel--;
		s_del_pending = -1;
		return;
	case KEY_DOWN:
		if (s_file_sel + 1 < s_file_count)
			s_file_sel++;
		s_del_pending = -1;
		return;
	case KEY_ENTER:
		if (s_file_count == 0)
			return;
		if (s_file_mode == 1 && is_script(s_files[s_file_sel].name)) {
			ui_apps_script_start(s_files[s_file_sel].name);
			ui_apps_switch(APP_CAS);
			return;
		}
		open_file(s_files[s_file_sel].name);
		return;
	case KEY_DELETE:
	case KEY_BACKSPACE: {
		if (s_file_count == 0)
			return;
		if (s_del_pending != s_file_sel) {
			s_del_pending = s_file_sel;
			return;
		}
		ui_fs_remove(s_files[s_file_sel].name);
		s_del_pending = -1;
		files_load();
		return;
	}
	case KEY_F2:
		files_load();
		return;
	case KEY_ESCAPE:
		if (s_file_mode == 1)
			s_file_mode = 0;
		ui_apps_switch(APP_HOME);
		return;
	default:
		return;
	}
}

// ---- home keys and drawing -------------------------------------------------

void ui_home_key(int key)
{
	switch (key) {
	case KEY_UP:
		if (s_home_sel >= 2)
			s_home_sel -= 2;
		return;
	case KEY_DOWN:
		if (s_home_sel < 2)
			s_home_sel += 2;
		return;
	case KEY_LEFT:
		if (s_home_sel & 1)
			s_home_sel--;
		return;
	case KEY_RIGHT:
		if (!(s_home_sel & 1))
			s_home_sel++;
		return;
	case KEY_ENTER:
		if (s_home_items[s_home_sel].app == APP_FILES)
			ui_files_set_mode(s_home_items[s_home_sel].file_mode);
		ui_apps_switch(s_home_items[s_home_sel].app);
		return;
	case KEY_ESCAPE:
		ui_apps_switch(APP_CAS);
		return;
	default:
		if (key >= '1' && key <= '4') {
			s_home_sel = key - '1';
			if (s_home_items[s_home_sel].app == APP_FILES)
				ui_files_set_mode(s_home_items[s_home_sel].file_mode);
			ui_apps_switch(s_home_items[s_home_sel].app);
		}
		return;
	}
}

// ---- engine bridge ---------------------------------------------------------

int ui_apps_eval_done(const char *expr, const char *text, int status)
{
	if (ui_plot_busy())
		return ui_plot_eval_done(expr, text, status);
	return 0;
}

void ui_home_draw(uint16_t *fb)
{
	char buf[32];
	int i;
	long freeb = ui_fs_free();

	ui_status_bar(fb, "APPS", "");
	// A 2x2 gallery of tiles, the way Prime's app list reads: name, one line of
	// explanation, and a glyph large enough to hit at arm's length.
	for (i = 0; i < 4; i++) {
		int cx = 6 + (i & 1) * 116;
		int cy = 30 + (i >> 1) * 112;
		int sel = (i == s_home_sel);
		const char *glyph = i == 0 ? "C" : i == 1 ? "P" : i == 2 ? "F" : "S";

		ui_round(fb, cx, cy, 112, 102, 6, sel ? UI_COL_BAR : 0xFFFF);
		if (!sel) {
			ui_round(fb, cx, cy, 112, 102, 6, UI_COL_MENU);
			ui_round(fb, cx + 1, cy + 1, 110, 100, 5, 0xFFFF);
		}
		ui_round(fb, cx + 12, cy + 12, 34, 34, 5, sel ? UI_COL_ACC : UI_COL_MENU);
		ui_text(fb, cx + 12 + (34 - ui_text_width(glyph, 0)) / 2, cy + 38, glyph, 0,
		        sel ? 0xFFFF : UI_COL_ACC);
		ui_text(fb, cx + 12, cy + 66, s_home_items[i].name, 0, sel ? UI_COL_ACC : UI_COL_TEXT);
		ui_text(fb, cx + 12, cy + 84, s_home_items[i].sub, 1, UI_COL_DIM);
	}

	ui_fill(fb, 0, UI_HINT_Y, LCD_W, LCD_H - UI_HINT_Y, UI_COL_BG);
	if (freeb >= 0) {
		char sz[24];
		size_text(sz, sizeof sz, freeb);
		snprintf(buf, sizeof buf, "%s free", sz);
	} else {
		snprintf(buf, sizeof buf, "storage");
	}
	ui_text(fb, 5, UI_HINT_Y + 10, "arrows  ENTER open", 1, UI_COL_DIM);
	ui_text(fb, LCD_W - 5 - ui_text_width(buf, 1), UI_HINT_Y + 10, buf, 1, UI_COL_DIM);
}
