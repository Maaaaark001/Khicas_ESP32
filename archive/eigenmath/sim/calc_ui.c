// calc_ui.c - the calculator screen: a 240x320 RGB565 framebuffer filled from the
// engine's typeset scenes plus a small text editor. Portable: no platform headers.
#include "calc_ui.h"
#include "cas_font.h"
#include "cas_font_data.h"
#include "cas_font_metrics.h"
#include "ui_apps.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void script_step(void);

// Screens (see the app section below): declared here because ui_init() and
// ui_engine_result() run before those screens are defined.
static int s_app = APP_CAS;
static int s_silent;   /* the job in flight is an app's evaluation, not a CAS entry */
static int s_script_on;

// RGB565 palette: dark slate text on near-white, blue accent, red errors.
#define COL_BG   0xFFFF // white page, like the HP Prime work area
#define COL_TEXT 0x1947
#define COL_DIM  0x9517
#define COL_ACC  0x231D
#define COL_ERR  0xD924
#define COL_BAR  0xE75E // selected history entry
#define COL_TITLE 0x2AD6 // HP Prime title strip: #2C5BB4
#define COL_SEP  0xDEDB // 1 px rule between history entries
#define COL_MENU 0xEF5E  // menu button face (#E8EBF0)
#define COL_MENUB 0xBE19 // menu button border (#B9C0CC)
#define COL_TITLE_D 0x1A73 // darker edge under the title strip
#define COL_ANNUN 0x7FE0   // HP Prime lemon green: the angle annunciator
#define COL_SOFT_T 0xFFDF  // soft-key strip background, a touch below the page

#define SETUP_ROWS 4
#define ENTRY_GAP 7
#define TAPE_PANE (LCD_W - 8) // usable width of the history pane

// ---- clipping --------------------------------------------------------------

static int s_cx0, s_cx1, s_cy0, s_cy1;

static void clip_set(int x0, int y0, int x1, int y1)
{
	s_cx0 = x0 < 0 ? 0 : x0;
	s_cy0 = y0 < 0 ? 0 : y0;
	s_cx1 = x1 > LCD_W ? LCD_W : x1;
	s_cy1 = y1 > LCD_H ? LCD_H : y1;
}

static void clip_all(void) { clip_set(0, 0, LCD_W, LCD_H); }

static void px(uint16_t *fb, int x, int y, uint16_t c)
{
	if (x < s_cx0 || x >= s_cx1 || y < s_cy0 || y >= s_cy1)
		return;
	fb[y * LCD_W + x] = c;
}

// Blend a colour over the background with 0..15 of coverage (font antialiasing).
static uint16_t mix565(uint16_t bg, uint16_t fg, int a)
{
	int br = (bg >> 11) & 0x1F, bgc = (bg >> 5) & 0x3F, bb = bg & 0x1F;
	int fr = (fg >> 11) & 0x1F, fgc = (fg >> 5) & 0x3F, fb2 = fg & 0x1F;
	int r = br + (fr - br) * a / 15;
	int g = bgc + (fgc - bgc) * a / 15;
	int b = bb + (fb2 - bb) * a / 15;

	return (uint16_t) ((r << 11) | (g << 5) | b);
}

static void px_alpha(uint16_t *fb, int x, int y, uint16_t c, int a)
{
	if (x < s_cx0 || x >= s_cx1 || y < s_cy0 || y >= s_cy1)
		return;
	if (a <= 0)
		return;
	if (a >= 15)
		fb[y * LCD_W + x] = c;
	else
		fb[y * LCD_W + x] = mix565(fb[y * LCD_W + x], c, a);
}

static void fill_rect(uint16_t *fb, int x, int y, int w, int h, uint16_t c)
{
	int i, j;

	for (j = y; j < y + h; j++)
		for (i = x; i < x + w; i++)
			px(fb, i, j, c);
}

// ---- font ------------------------------------------------------------------

static const cr_font_glyph_t *find_body(int cp)
{
	int lo = 0, hi = CR_FONT_BODY_COUNT - 1;

	while (lo <= hi) {
		int mid = (lo + hi) / 2;
		if (cr_font_body[mid].cp == cp)
			return &cr_font_body[mid];
		if (cr_font_body[mid].cp < cp)
			lo = mid + 1;
		else
			hi = mid - 1;
	}
	return NULL;
}

static const cr_font_small_glyph_t *find_small(int cp)
{
	int lo = 0, hi = CR_FONT_SMALL_COUNT - 1;

	while (lo <= hi) {
		int mid = (lo + hi) / 2;
		if (cr_font_small[mid].cp == cp)
			return &cr_font_small[mid];
		if (cr_font_small[mid].cp < cp)
			lo = mid + 1;
		else
			hi = mid - 1;
	}
	return NULL;
}

int ui_text_width(const char *s, int small)
{
	const unsigned char *p = (const unsigned char *) s;
	int w = 0;

	while (*p) {
		int cp;
		if (p[0] < 0x80) {
			cp = p[0];
			p += 1;
		} else if ((p[0] & 0xE0) == 0xC0 && p[1]) {
			cp = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F);
			p += 2;
		} else if ((p[0] & 0xF0) == 0xE0 && p[1] && p[2]) {
			cp = ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
			p += 3;
		} else {
			p += 1;
			continue;
		}
		w += cas_glyph_adv(cp, small ? CAS_FONT_SMALL : CAS_FONT_BODY);
	}
	return w;
}

static void text_at(uint16_t *fb, int x, int ybase, const char *s, int small, uint16_t c)
{
	const unsigned char *p = (const unsigned char *) s;
	int asc = small ? CR_SMALL_ASC : CR_BODY_ASC;
	int x0 = x;

	while (*p) {
		int cp, i, r, w, h, top, adv;
		const uint8_t *rows;
		int stride;

		if (p[0] < 0x80) {
			cp = p[0];
			p += 1;
		} else if ((p[0] & 0xE0) == 0xC0 && p[1]) {
			cp = ((p[0] & 0x1F) << 6) | (p[1] & 0x3F);
			p += 2;
		} else if ((p[0] & 0xF0) == 0xE0 && p[1] && p[2]) {
			cp = ((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
			p += 3;
		} else {
			p += 1;
			continue;
		}
		if (cp == '\n') {
			x = x0;
			ybase += small ? (CR_SMALL_ASC + CR_SMALL_DESC + 2) : (CR_BODY_ASC + CR_BODY_DESC + 2);
			continue;
		}
		if (small) {
			const cr_font_small_glyph_t *g = find_small(cp);
			if (g == NULL)
				g = find_small('?');
			if (g == NULL)
				continue;
			rows = (const uint8_t *) g->rows;
			w = CR_SMALL_CELL;
			h = CR_SMALL_ASC + CR_SMALL_DESC;
			adv = (g->adv > 0) ? g->adv : w;
			stride = (w + 1) / 2;
		} else {
			const cr_font_glyph_t *g = find_body(cp);
			if (g == NULL)
				g = find_body('?');
			if (g == NULL)
				continue;
			rows = (const uint8_t *) g->rows;
			w = CR_BODY_CELL;
			h = CR_BODY_ASC + CR_BODY_DESC;
			adv = (g->adv > 0) ? g->adv : w;
			stride = (w + 1) / 2;
		}
		top = ybase - asc;
		for (r = 0; r < h; r++) {
			const uint8_t *row = rows + r * stride;
			for (i = 0; i < w; i++) {
				int a = (i & 1) ? (row[i >> 1] & 0x0F) : (row[i >> 1] >> 4);
				if (a)
					px_alpha(fb, x + i, top + r, c, a);
			}
		}
		x += adv;
	}
}

const ui_glyph_t *ui_glyph(int cp, int small)
{
	static ui_glyph_t g;

	if (small) {
		const cr_font_small_glyph_t *f = find_small(cp);
		if (f == NULL)
			f = find_small('?');
		if (f == NULL)
			return NULL;
		g.w = CR_SMALL_CELL;
		g.h = CR_SMALL_ASC + CR_SMALL_DESC;
		g.adv = (f->adv > 0) ? f->adv : g.w;
		g.asc = CR_SMALL_ASC;
		g.stride = (CR_SMALL_CELL + 1) / 2;
		g.rows = (const uint8_t *) f->rows;
	} else {
		const cr_font_glyph_t *f = find_body(cp);
		if (f == NULL)
			f = find_body('?');
		if (f == NULL)
			return NULL;
		g.w = CR_BODY_CELL;
		g.h = CR_BODY_ASC + CR_BODY_DESC;
		g.adv = (f->adv > 0) ? f->adv : g.w;
		g.asc = CR_BODY_ASC;
		g.stride = (CR_BODY_CELL + 1) / 2;
		g.rows = (const uint8_t *) f->rows;
	}
	return &g;
}

// ---- scene raster ----------------------------------------------------------

static void draw_paren(uint16_t *fb, int x, int y, int w, int h, int right)
{
	int j;

	for (j = 0; j < h; j++) {
		/* half-ellipse: push the stroke outward towards the middle of the height */
		int t = (2 * j - h) * 100 / h; /* -100 .. 100 */
		int k = 100 - (t < 0 ? -t : t);
		int dx = w - (w * k) / 100;
		int xx = right ? (x + w - 1 - dx) : (x + dx);
		px(fb, xx, y + j, COL_TEXT);
		px(fb, xx + (right ? -1 : 1), y + j, COL_TEXT);
	}
}

static void draw_bracket(uint16_t *fb, int x, int y, int w, int h, int right)
{
	/* left bracket: bar on the left, serifs to the right; right bracket: mirrored */
	int xx = right ? (x + w - 2) : x;

	fill_rect(fb, xx, y, 2, h, COL_TEXT);
	fill_rect(fb, x, y, w, 2, COL_TEXT);
	fill_rect(fb, x, y + h - 2, w, 2, COL_TEXT);
}

static void draw_scene(uint16_t *fb, const cr_scene *sc, const cr_op *ops, int ox, int oy)
{
	int i;

	for (i = 0; i < sc->n; i++) {
		const cr_op *o = &ops[i];
		switch (o->kind) {
		case CR_OP_GLYPH: {
			const ui_glyph_t *g = ui_glyph(o->cp, o->size != 0);
			int r, b;
			if (g == NULL)
				break;
			for (r = 0; r < g->h; r++) {
				const uint8_t *row = g->rows + r * g->stride;
				for (b = 0; b < g->w; b++) {
					int a = (b & 1) ? (row[b >> 1] & 0x0F) : (row[b >> 1] >> 4);
					if (a)
						px_alpha(fb, ox + o->x + b, oy + o->y + r, COL_TEXT, a);
				}
			}
			break;
		}
		case CR_OP_RULE:
			fill_rect(fb, ox + o->x, oy + o->y, o->w, o->h < 1 ? 1 : o->h, COL_TEXT);
			break;
		case CR_OP_PAREN_L:
			draw_paren(fb, ox + o->x, oy + o->y, o->w, o->h, 0);
			break;
		case CR_OP_PAREN_R:
			draw_paren(fb, ox + o->x, oy + o->y, o->w, o->h, 1);
			break;
		case CR_OP_BRACK_L:
			draw_bracket(fb, ox + o->x, oy + o->y, o->w, o->h, 0);
			break;
		case CR_OP_BRACK_R:
			draw_bracket(fb, ox + o->x, oy + o->y, o->w, o->h, 1);
			break;
		default:
			break;
		}
	}
}

// ---- state -----------------------------------------------------------------

typedef struct {
	char buf[UI_INPUT_MAX];
	int len;
	int cur;
} input_t;

static input_t s_in;
static ui_entry_t s_hist[UI_HISTORY];
static int s_count;   /* entries in use */
static int s_newest;  /* ring slot of the newest entry */
static int s_scroll;  /* pixels the tape is scrolled up */
static int s_busy;
static uint32_t s_busy_since;
static uint32_t s_now;
static int s_browse;
static int s_sel;     /* 0 = newest */
static char s_pending[UI_INPUT_MAX];
// Ring slots of the entries whose results are still in flight, oldest first. The
// device marshals the worker's result to the UI task, so a fast answer and the next
// key press can race: binding a result to "the newest entry" then puts it on the
// wrong row (the screen showed expand()'s polynomial under 1/3+1/6 and 1/2 under
// expand). Results come back in submission order, so a FIFO of slots is enough.
#define PENDING_MAX 4
static int s_pending_slot[PENDING_MAX];
static int s_pending_head, s_pending_tail;
static int s_angle_deg; /* 0 = radians (engine default) */
static uint32_t s_last_ms;
static int s_view;      /* entry shown full screen, -1 = off */
static int s_view_x, s_view_y;
static int s_menu_hot;  /* menu button lit by the last F-key press */
static uint32_t s_menu_at;
static int s_setup;     /* Setup overlay open, 0 = off */
static int s_setup_sel; /* row the overlay has highlighted */

static ui_entry_t *ent(int i) /* 0 = newest */
{
	if (i < 0 || i >= s_count)
		return NULL;
	return &s_hist[(s_newest + UI_HISTORY - i) % UI_HISTORY];
}

static void scroll_to_selection(void);

static uint32_t tick_now(void)
{
	return ui_tick_now();
}

void ui_init(void)
{
	memset(&s_in, 0, sizeof s_in);
	memset(s_hist, 0, sizeof s_hist);
	s_count = 0;
	s_newest = 0;
	s_scroll = 0;
	s_busy = 0;
	s_browse = 0;
	s_sel = 0;
	s_angle_deg = 0;
	s_last_ms = 0;
	s_view = -1;
	s_view_x = 0;
	s_view_y = 0;
	s_menu_hot = -1;
	s_menu_at = 0;
	s_pending_head = s_pending_tail = 0;
	s_now = tick_now();
	s_app = APP_CAS;
	s_silent = 0;
	ui_plot_init();
}

bool ui_busy(void) { return s_busy != 0; }

const ui_entry_t *ui_last(void) { return ent(0); }

// A plain one-line value shares the entry line, the way HP Prime shows "6*6  36";
// anything two-dimensional (fractions, powers, matrices) gets its own rows.
static int entry_inline(const ui_entry_t *e)
{
	if (e == NULL || !e->is_scene)
		return 0;
	if (e->sc.h > CR_BODY_ASC + CR_BODY_DESC)
		return 0;
	// "In[n] " is at most 36 px in the small font; the value only goes on the entry
	// line when it still leaves a gap between the two.
	return 6 + 36 + 6 + ui_text_width(e->expr, 1) + 10 + e->sc.w <= LCD_W - 6;
}

// Lines a plain-text result occupies. text_at only breaks on '\n', so a trailing
// newline is not a line of its own.
static int text_lines(const char *s)
{
	int n = 1;

	if (s == NULL)
		return 1;
	for (; *s; s++)
		if (*s == '\n' && s[1] != 0)
			n++;
	return n;
}

static int entry_height(const ui_entry_t *e)
{
	if (e == NULL)
		return 0;
	if (entry_inline(e))
		return 20;
	if (e->is_scene)
		return 20 + e->sc.h;
	// A text result can be several lines ("Stop: out of memory" plus a detail):
	// every extra line must add a row, or the next entry is drawn on top of it.
	return 20 + 18 + (text_lines(e->text) - 1) * (CR_BODY_ASC + CR_BODY_DESC + 2);
}

static int tape_total(void)
{
	int i, h = 0;

	for (i = 0; i < s_count; i++)
		h += entry_height(ent(i)) + ENTRY_GAP;
	return h;
}

static void push_entry(ui_entry_t **out)
{
	ui_entry_t *e;

	if (s_count < UI_HISTORY) {
		s_newest = s_count;
		s_count++;
	} else {
		s_newest = (s_newest + 1) % UI_HISTORY;
	}
	e = &s_hist[s_newest];
	memset(e, 0, sizeof *e);
	*out = e;
}

// ---- editing ---------------------------------------------------------------

static void input_set(const char *s)
{
	size_t n = strlen(s);

	if (n > UI_INPUT_MAX - 1)
		n = UI_INPUT_MAX - 1;
	memcpy(s_in.buf, s, n);
	s_in.buf[n] = 0;
	s_in.len = (int) n;
	s_in.cur = (int) n;
}

static void input_char(int c)
{
	if (s_in.len >= UI_INPUT_MAX - 1)
		return;
	memmove(s_in.buf + s_in.cur + 1, s_in.buf + s_in.cur, (size_t) (s_in.len - s_in.cur + 1));
	s_in.buf[s_in.cur] = (char) c;
	s_in.len++;
	s_in.cur++;
}

static void input_backspace(void)
{
	if (s_in.cur <= 0)
		return;
	memmove(s_in.buf + s_in.cur - 1, s_in.buf + s_in.cur, (size_t) (s_in.len - s_in.cur + 1));
	s_in.len--;
	s_in.cur--;
}

static void input_delete(void)
{
	if (s_in.cur >= s_in.len)
		return;
	memmove(s_in.buf + s_in.cur, s_in.buf + s_in.cur + 1, (size_t) (s_in.len - s_in.cur));
	s_in.len--;
}

static void submit(void)
{
	ui_entry_t *e;

	if (s_busy || s_in.len == 0)
		return;
	strncpy(s_pending, s_in.buf, sizeof s_pending - 1);
	s_pending[sizeof s_pending - 1] = 0;
	push_entry(&e);
	if (e != NULL) {
		int slot = (int) (e - s_hist);
		int next = (s_pending_tail + 1) % PENDING_MAX;

		if (next != s_pending_head) {
			s_pending_slot[s_pending_tail] = slot;
			s_pending_tail = next;
		}
	}
	if (e) {
		snprintf(e->expr, sizeof e->expr, "%s", s_pending);
		e->is_scene = 0;
		snprintf(e->text, sizeof e->text, "...");
		e->status = UI_OK;
	}
	s_in.len = 0;
	s_in.cur = 0;
	s_in.buf[0] = 0;
	s_busy = 1;
	s_busy_since = tick_now();
	s_scroll = 0;
	ui_engine_submit(s_pending);
}

// ---- result callback -------------------------------------------------------

// The engine prefixes its message with the part of the expression it got through
// (print_trace: ":uptime" stops at the colon), then prints "Stop: ...". The entry
// line already shows the whole expression, so that prefix is dropped here; anything
// that is not a prefix of what was submitted is kept, and entry_height() gives a
// multi-line message the rows it needs.
static void result_text(char *dst, size_t cap, const char *expr, const char *text)
{
	const char *src = text != NULL ? text : "";
	const char *nl = strchr(src, '\n');
	char *out = dst;

	if (nl != NULL && nl != src && expr != NULL && strncmp(expr, src, (size_t) (nl - src)) == 0)
		src = nl + 1;
	while (*src && (size_t) (out - dst) < cap - 1) {
		if (*src == '\r')
			src++;
		else if (*src == '\n' && out > dst && out[-1] == '\n')
			src++; // collapse the blank line the trace leaves behind
		else
			*out++ = *src++;
	}
	while (out > dst && (out[-1] == '\n' || out[-1] == ' '))
		out--;
	*out = 0;
}

void ui_engine_result(const cr_scene *sc, const cr_op *ops, int nops,
                      const char *text, uint32_t ms, int status)
{
	ui_entry_t *e = ent(0);

	if (s_pending_head != s_pending_tail) {
		int slot = s_pending_slot[s_pending_head];

		s_pending_head = (s_pending_head + 1) % PENDING_MAX;
		if (slot >= 0 && slot < UI_HISTORY)
			e = &s_hist[slot];
	}
	if (s_silent) {
		/* an app (the plotter) asked for this value: no history entry */
		s_silent = 0;
		s_busy = 0;
		ui_apps_eval_done(NULL, text, status);
		return;
	}

	if (e == NULL)
		return;
	e->status = status;
	e->ms = ms;
	s_last_ms = ms;
	if (sc != NULL && ops != NULL && nops > 0 && status == UI_OK) {
		int n = nops < UI_ENTRY_OPS ? nops : UI_ENTRY_OPS;
		memcpy(e->ops, ops, (size_t) n * sizeof(cr_op));
		e->sc = *sc;
		e->sc.ops = e->ops;
		e->sc.n = n;
		e->nops = n;
		e->is_scene = 1;
	} else {
		e->is_scene = 0;
		result_text(e->text, sizeof e->text, e->expr, text);
	}
	s_busy = 0;
	s_scroll = 0;
	if (s_script_on)
		script_step();
}

// ---- app screens -----------------------------------------------------------
//
// The CAS is one of four screens. ui_apps.c and ui_plot.c own their state and draw
// themselves; this file only routes keys, draws the framebuffer background and
// hands the silent evaluation results back to whichever app asked for them.

void ui_fill(uint16_t *fb, int x, int y, int w, int h, uint16_t c) { fill_rect(fb, x, y, w, h, c); }
void ui_text(uint16_t *fb, int x, int ybase, const char *s, int small, uint16_t c) { text_at(fb, x, ybase, s, small, c); }
void ui_clipset(int x0, int y0, int x1, int y1) { clip_set(x0, y0, x1, y1); }
void ui_clipall(void) { clip_all(); }

// A filled rectangle with rounded corners, for the app tiles and the menu buttons.
void ui_round(uint16_t *fb, int x, int y, int w, int h, int r, uint16_t c)
{
	int i;

	if (r > h / 2)
		r = h / 2;
	if (r > w / 2)
		r = w / 2;
	for (i = 0; i < h; i++) {
		int inset = 0;

		if (i < r || i >= h - r) {
			int k = (i < r) ? (r - i) : (i - (h - r - 1));
			int t = r * r - k * k;
			int s = 0;

			while ((s + 1) * (s + 1) <= t)
				s++;
			inset = r - s;
		}
		fill_rect(fb, x + inset, y + i, w - 2 * inset, 1, c);
	}
}

int ui_angle_is_deg(void) { return s_angle_deg; }

// Title bar, laid out the way HP Prime does it: the view name at the left, then the
// annunciators at the right - the angle mode as a degree sign or a pi in lemon green,
// the clock, and whatever the caller wants to the left of those.
void ui_status_bar(uint16_t *fb, const char *title, const char *right)
{
	char clk[16];
	int x = LCD_W - 6;

	fill_rect(fb, 0, 0, LCD_W, UI_STATUS_H, COL_TITLE);
	fill_rect(fb, 0, UI_STATUS_H - 1, LCD_W, 1, COL_TITLE_D);
	text_at(fb, 6, 13, title, 1, 0xFFFF);

	if (right != NULL && right[0]) {
		x -= ui_text_width(right, 1);
		text_at(fb, x, 13, right, 1, 0xFFE0);
		x -= 8;
	}
	if (ui_clock_text(clk, sizeof clk)) {
		x -= ui_text_width(clk, 1);
		text_at(fb, x, 13, clk, 1, 0xFFFF);
		x -= 8;
	}
	{
		const char *ann = s_angle_deg ? "\xc2\xb0" : "\xcf\x80";

		x -= ui_text_width(ann, 1);
		text_at(fb, x, 13, ann, 1, COL_ANNUN);
	}
}

void ui_apps_switch(int app)
{
	if (app == APP_FILES)
		ui_files_init();
	s_app = app;
}

int ui_eval_submit(const char *expr)
{
	if (s_busy || s_silent)
		return -1;
	s_silent = 1;
	s_busy = 1;
	s_busy_since = tick_now();
	ui_engine_submit(expr);
	return 0;
}

// ---- scripts ---------------------------------------------------------------
//
// A script is a text file with one CAS statement per line; blank lines and lines
// starting with '#' are skipped. Lines run one at a time through the normal submit
// path, so their results appear in the history exactly as if they were typed.

static char s_script[4096];
static int s_script_len;
static int s_script_pos;
static int s_script_done;
static int s_script_total;

static void script_step(void)
{
	int a = 0, b = 0;

	for (;;) {
		if (s_script_pos >= s_script_len) {
			s_script_on = 0;
			return;
		}
		a = s_script_pos;
		while (s_script_pos < s_script_len && s_script[s_script_pos] != '\n')
			s_script_pos++;
		b = s_script_pos;
		if (s_script_pos < s_script_len)
			s_script_pos++;
		while (a < b && (s_script[a] == ' ' || s_script[a] == '\r'))
			a++;
		while (b > a && (s_script[b - 1] == '\r' || s_script[b - 1] == ' '))
			b--;
		if (b > a && s_script[a] != '#')
			break;
	}
	if (b - a > UI_INPUT_MAX - 1)
		b = a + UI_INPUT_MAX - 1;
	memcpy(s_in.buf, s_script + a, (size_t) (b - a));
	s_in.buf[b - a] = 0;
	s_in.len = b - a;
	s_in.cur = s_in.len;
	s_script_done++;
	submit();
}

void ui_apps_script_start(const char *name)
{
	int n, i;

	if (s_busy)
		return;
	n = ui_fs_read(name, s_script, (int) sizeof s_script - 1);
	if (n <= 0)
		return;
	s_script[n] = 0;
	s_script_len = n;
	s_script_pos = 0;
	s_script_done = 0;
	s_script_total = 0;
	for (i = 0; i < n; i++)
		if (s_script[i] == '\n')
			s_script_total++;
	if (n > 0 && s_script[n - 1] != '\n')
		s_script_total++;
	s_script_on = 1;
	script_step();
}

int ui_apps_script_busy(void) { return s_script_on; }

// ---- keys ------------------------------------------------------------------

void ui_key(int key)
{
	if (s_app != APP_CAS) {
		if (key == KEY_APPS) {
			ui_apps_switch(s_app == APP_HOME ? APP_CAS : APP_HOME);
			return;
		}
		if (s_app == APP_HOME)
			ui_home_key(key);
		else if (s_app == APP_PLOT)
			ui_plot_key(key);
		else
			ui_files_key(key);
		return;
	}
	if (key == KEY_APPS) {
		ui_apps_switch(APP_HOME);
		return;
	}

	if (s_view >= 0) {
		// full-screen view: the whole scene is pannable, HP Prime's View key
		const ui_entry_t *e = ent(s_view);
		int maxx = e && e->is_scene ? e->sc.w - LCD_W : 0;
		int maxy = e && e->is_scene ? e->sc.h - (UI_HINT_Y - UI_STATUS_H) : 0;

		if (maxx < 0)
			maxx = 0;
		if (maxy < 0)
			maxy = 0;
		switch (key) {
		case KEY_LEFT:
			s_view_x -= 16;
			break;
		case KEY_RIGHT:
			s_view_x += 16;
			break;
		case KEY_UP:
			s_view_y -= 16;
			break;
		case KEY_DOWN:
			s_view_y += 16;
			break;
		case KEY_HOME:
			s_view_x = 0;
			s_view_y = 0;
			break;
		default:
			s_view = -1;
			return;
		}
		if (s_view_x > maxx)
			s_view_x = maxx;
		if (s_view_y > maxy)
			s_view_y = maxy;
		if (s_view_x < 0)
			s_view_x = 0;
		if (s_view_y < 0)
			s_view_y = 0;
		return;
	}

	if (s_setup) {
		switch (key) {
		case KEY_UP:
			if (s_setup_sel > 0)
				s_setup_sel--;
			return;
		case KEY_DOWN:
			if (s_setup_sel + 1 < SETUP_ROWS)
				s_setup_sel++;
			return;
		case KEY_ENTER:
			if (s_setup_sel == 0) {
				s_angle_deg = !s_angle_deg;
				ui_engine_set_angle(s_angle_deg);
			}
			return;
		case KEY_ESCAPE:
		case KEY_F5:
			s_setup = 0;
			return;
		default:
			return;
		}
	}

	if (key >= KEY_F1 && key <= KEY_F5) {
		s_menu_hot = key - KEY_F1;
		s_menu_at = s_now;
	}

	switch (key) {
	case KEY_AC:
		s_in.len = 0;
		s_in.cur = 0;
		s_in.buf[0] = 0;
		s_count = 0;
		s_newest = 0;
		s_scroll = 0;
		s_browse = 0;
		s_sel = 0;
		return;
	case KEY_VIEW: {
		const ui_entry_t *e = s_sel >= 0 ? ent(s_sel) : ent(0);
		if (e != NULL && e->is_scene) {
			s_view = s_sel >= 0 ? s_sel : 0;
			s_view_x = 0;
			s_view_y = 0;
		}
		return;
	}
	case KEY_ESCAPE:
		if (s_script_on) {
			s_script_on = 0;
			if (s_busy)
				ui_engine_cancel();
			return;
		}
		if (s_sel >= 0) {
			s_sel = -1;
			return;
		}
		if (s_browse) {
			s_browse = 0;
			return;
		}
		if (s_busy) {
			ui_engine_cancel();
			return;
		}
		s_in.len = 0;
		s_in.cur = 0;
		s_in.buf[0] = 0;
		return;
	case KEY_F1: /* the soft-key row reads Copy while the history browser is open */
		if (s_browse) {
			const ui_entry_t *e = ent(s_sel);
			if (e != NULL)
				input_set(e->expr);
			s_browse = 0;
			return;
		}
		s_in.len = 0;
		s_in.cur = 0;
		s_in.buf[0] = 0;
		return;
	case KEY_F2:
		input_backspace();
		return;
	case KEY_F3: { /* recall the last result as "last" */
		const char *t = "last";
		while (*t)
			input_char(*t++);
		return;
	}
	case KEY_F4:
		if (s_count > 0) {
			s_browse = !s_browse;
			if (s_browse)
				s_sel = 0;
		}
		return;
	case KEY_F5:
		s_setup = 1;
		s_setup_sel = 0;
		return;
	default:
		break;
	}

	if (s_browse) {
		ui_entry_t *e;
		switch (key) {
		case KEY_F1: /* the soft-key row says Copy while an entry is selected */
		case KEY_ENTER:
			e = ent(s_sel);
			if (e != NULL)
				input_set(e->expr);
			s_browse = 0;
			return;
		case KEY_UP:
			if (s_sel + 1 < s_count)
				s_sel++;
			return;
		case KEY_DOWN:
			if (s_sel > 0)
				s_sel--;
			return;
		default:
			return;
		}
	}

	switch (key) {
	case KEY_ENTER:
		if (s_sel >= 0) {
			const ui_entry_t *e = ent(s_sel);
			if (e != NULL)
				input_set(e->expr);
			s_sel = -1;
			return;
		}
		if (s_in.len == 0) {
			// an empty entry line repeats the previous calculation (HP Prime p.78)
			const ui_entry_t *e = ent(0);
			if (e != NULL && !s_busy) {
				input_set(e->expr);
				submit();
			}
			return;
		}
		submit();
		return;
	case KEY_BACKSPACE:
		input_backspace();
		return;
	case KEY_DELETE:
		input_delete();
		return;
	case KEY_LEFT:
	case KEY_RIGHT: {
		ui_entry_t *e = s_sel >= 0 ? ent(s_sel) : NULL;
		if (e != NULL && e->is_scene) {
			int maxpan = e->sc.w - TAPE_PANE;
			if (maxpan < 0)
				maxpan = 0;
			e->pan += (key == KEY_RIGHT) ? 16 : -16;
			if (e->pan > maxpan)
				e->pan = maxpan;
			if (e->pan < 0)
				e->pan = 0;
			return;
		}
		if (key == KEY_LEFT) {
			if (s_in.cur > 0)
				s_in.cur--;
		} else if (s_in.cur < s_in.len) {
			s_in.cur++;
		}
		return;
	}
	case KEY_HOME:
		if (s_in.cur == 0 && s_count > 0) {
			s_sel = s_count - 1; // oldest, as HP Prime's Home key does
			scroll_to_selection();
			return;
		}
		s_in.cur = 0;
		return;
	case KEY_END:
		if (s_in.cur == s_in.len && s_count > 0) {
			s_sel = 0;
			scroll_to_selection();
			return;
		}
		s_in.cur = s_in.len;
		return;
	case KEY_UP:
		if (s_count > 0) {
			s_sel = (s_sel < 0) ? 0 : (s_sel + 1);
			if (s_sel > s_count - 1)
				s_sel = s_count - 1;
			scroll_to_selection();
		}
		return;
	case KEY_DOWN:
		if (s_sel > 0) {
			s_sel--;
			scroll_to_selection();
		} else if (s_sel == 0) {
			s_sel = -1;
		}
		return;
	default:
		if (key >= 0x20 && key < 0x7F) {
			s_sel = -1;
			// '-' is excluded: with no dedicated negate key it has to stay usable as a
			// sign for a negative literal, otherwise "-3/2" turns into "last-3/2".
			if (s_in.len == 0 && (key == '+' || key == '*' || key == '/' || key == '^')) {
				// a binary operator on an empty line continues from the last answer
				const char *t = "last";
				while (*t)
					input_char(*t++);
			}
			input_char(key);
		}
		return;
	}
}

void ui_tick(uint32_t now_ms)
{
	s_now = now_ms;
}

// ---- drawing ---------------------------------------------------------------

static void draw_status(uint16_t *fb)
{
	char buf[32];

	if (s_busy) {
		static const char spin[4] = {'|', '/', '-', '\\'};
		int k = (int) ((s_now / 120) & 3);
		snprintf(buf, sizeof buf, "%c", spin[k]);
	} else if (s_last_ms > 0 && ent(0) != NULL) {
		snprintf(buf, sizeof buf, "%u ms", (unsigned) s_last_ms);
	} else {
		buf[0] = 0;
	}
	ui_status_bar(fb, "CAS", buf);
}

// Draw the input line across two rows, wrapping on pixel width.
static void draw_input(uint16_t *fb)
{
	int x = 13, y = UI_INPUT_Y + CR_BODY_ASC;
	int limit = LCD_W - 8;
	int i = 0, cx = 13, cy = y;

	// HP Prime has no prompt character: the entry line is a band set off from the
	// history, with a slim accent rule on its left edge.
	fill_rect(fb, 0, UI_INPUT_Y, LCD_W, UI_INPUT_H, COL_SOFT_T);
	fill_rect(fb, 0, UI_INPUT_Y, LCD_W, 1, COL_SEP);
	fill_rect(fb, 0, UI_INPUT_Y, 2, UI_INPUT_H, COL_ACC);
	for (i = 0; i <= s_in.len; i++) {
		if (i == s_in.cur) {
			cx = x;
			cy = y;
		}
		if (i == s_in.len)
			break;
		{
			char one[2] = {s_in.buf[i], 0};
			int w = ui_text_width(one, 0);
			if (x + w > limit && y + 20 < UI_INPUT_Y + UI_INPUT_H) {
				x = 13;
				y += 20;
			}
			text_at(fb, x, y, one, 0, COL_TEXT);
			x += w;
		}
	}
	if ((s_now / 450) % 2 == 0 || s_busy)
		fill_rect(fb, cx, cy - CR_BODY_ASC + 2, 2, CR_BODY_ASC + 3, COL_ACC);
}

static void draw_entry(uint16_t *fb, const ui_entry_t *e, int number, int top, int selected)
{
	char head[64];
	int ax = 6, cy = top + 14;

	if (selected)
		fill_rect(fb, 2, top - 1, LCD_W - 4, entry_height(e) + 1, COL_BAR);
	snprintf(head, sizeof head, "In[%d]", number);
	text_at(fb, ax, cy, head, 1, COL_DIM);
	ax += ui_text_width(head, 1) + 6;
	text_at(fb, ax, cy, e->expr, 1, selected ? COL_ACC : COL_ACC);

	if (e->is_scene) {
		if (entry_inline(e)) {
			// same row as the entry, right-aligned like HP Prime
			draw_scene(fb, &e->sc, e->ops, LCD_W - 4 - e->sc.w, cy - CR_BODY_ASC);
		} else {
			int x = 4 - e->pan;
			// A short single-line result wide enough to need its own row but not the
			// whole width is right-aligned under the entry.
			if (e->sc.h <= CR_BODY_ASC + CR_BODY_DESC && e->sc.w <= TAPE_PANE - 40)
				x = LCD_W - 4 - e->sc.w;
			draw_scene(fb, &e->sc, e->ops, x, top + 22);
		}
	}
	// thin rule between entries, the way HP Prime separates history rows
	if (!selected)
		fill_rect(fb, 4, top + entry_height(e) - 1, LCD_W - 8, 1, COL_SEP);

	if (!e->is_scene && e->text[0]) {
		uint16_t c = COL_TEXT;
		if (e->status == UI_ERROR)
			c = COL_ERR;
		else if (e->status == UI_CANCELLED || e->status == UI_TIMEOUT)
			c = COL_DIM;
		text_at(fb, 6, top + 22 + CR_BODY_ASC, e->text, 0, c);
	}
}

// Top of every entry block for the current scroll offset; index i: 0 = newest.
static int tape_layout(int *tops)
{
	int total = tape_total();
	int i, y;

	y = UI_TAPE_Y + UI_TAPE_H - total + s_scroll;
	if (total < UI_TAPE_H)
		y = UI_TAPE_Y;
	for (i = s_count - 1; i >= 0; i--) {
		tops[i] = y;
		y += entry_height(ent(i)) + ENTRY_GAP;
	}
	return total;
}

// Scroll so the selected block is fully visible.
static void scroll_to_selection(void)
{
	int tops[UI_HISTORY];
	int tries = 0;

	if (s_sel < 0 || s_sel >= s_count)
		return;
	while (tries++ < 40) {
		int top, bottom;
		tape_layout(tops);
		top = tops[s_sel];
		bottom = top + entry_height(ent(s_sel));
		if (bottom > UI_TAPE_Y + UI_TAPE_H) {
			s_scroll += bottom - (UI_TAPE_Y + UI_TAPE_H) + 2;
			continue;
		}
		if (top < UI_TAPE_Y) {
			s_scroll -= UI_TAPE_Y - top + 2;
			if (s_scroll < 0)
				s_scroll = 0;
			continue;
		}
		break;
	}
}

static void draw_tape(uint16_t *fb)
{
	int tops[UI_HISTORY];
	int total, i, bar_h, bar_y;

	fill_rect(fb, 0, UI_TAPE_Y, LCD_W, UI_TAPE_H, COL_BG);
	fill_rect(fb, 0, UI_INPUT_Y - 1, LCD_W, 1, COL_SEP);
	clip_set(0, UI_TAPE_Y, LCD_W, UI_TAPE_Y + UI_TAPE_H);
	total = tape_layout(tops);

	for (i = 0; i < s_count; i++) {
		const ui_entry_t *e = ent(i);
		int h = entry_height(e);
		if (tops[i] + h >= UI_TAPE_Y && tops[i] < UI_TAPE_Y + UI_TAPE_H)
			draw_entry(fb, e, s_count - i, tops[i], i == s_sel);
	}
	clip_all();

	/* scroll indicator: a thin bar on the right, proportional to the visible part */
	if (total > UI_TAPE_H) {
		bar_h = UI_TAPE_H * UI_TAPE_H / total;
		bar_y = UI_TAPE_Y + (UI_TAPE_H - bar_h) * s_scroll / (total - UI_TAPE_H + 1);
		fill_rect(fb, LCD_W - 2, UI_TAPE_Y + UI_TAPE_H - bar_h - bar_y + UI_TAPE_Y, 2, bar_h, COL_BAR);
	}
}

static void draw_browse(uint16_t *fb)
{
	int i, y;

	fill_rect(fb, 0, UI_TAPE_Y, LCD_W, UI_TAPE_H, COL_BG);
	clip_set(0, UI_TAPE_Y, LCD_W, UI_TAPE_Y + UI_TAPE_H);
	text_at(fb, 6, UI_TAPE_Y + 14, "HISTORY", 1, COL_DIM);

	y = UI_TAPE_Y + 22;
	for (i = 0; i < s_count && y < UI_TAPE_Y + UI_TAPE_H - 14; i++) {
		const ui_entry_t *e = ent(i);
		char num[16];
		int sel = (i == s_sel);

		if (sel)
			fill_rect(fb, 2, y - 2, LCD_W - 4, 20, COL_BAR);
		snprintf(num, sizeof num, "%d", s_count - i);
		text_at(fb, 6, y + 12, num, 1, COL_DIM);
		text_at(fb, 28, y + 12, e->expr, 1, sel ? COL_ACC : COL_TEXT);
		y += 20;
	}
	clip_all();
}

// HP Prime's menu bar: a row of soft keys along the bottom edge. The two kinds are
// told apart by shape, not by colour - a rounded button runs a command, a square one
// opens a submenu - which is exactly how Prime draws them (guide p.58).
static void draw_soft(uint16_t *fb)
{
	// Context-sensitive, like Prime: the row changes with what is selected. On the
	// entry line the keys edit; on a history entry they recall it.
	static const char *edit_labels[6] = {"Clear", "Del", "Ans", "Hist", "Setup", "Menu"};
	static const char *pick_labels[6] = {"Copy", "Del", "Ans", "Hist", "Setup", "Menu"};
	const char **labels = s_browse ? pick_labels : edit_labels;
	// 37 px per key: "Setup" measures 37 px in the small face, and a label that
	// touches both edges of its button reads as clipped.
	const int gap = 1, bw = (LCD_W - 6 - 5 * gap) / 6;
	const int x0 = (LCD_W - (6 * bw + 5 * gap)) / 2;
	int i;

	fill_rect(fb, 0, UI_SOFT_Y, LCD_W, UI_SOFT_H, COL_SOFT_T);
	fill_rect(fb, 0, UI_SOFT_Y, LCD_W, 1, COL_SEP);
	for (i = 0; i < 6; i++) {
		const char *lab = labels[i];
		int x = x0 + i * (bw + gap);
		int active = (i == 3 && s_browse) || (i == s_menu_hot && s_now - s_menu_at < 160);
		uint16_t face = active ? COL_ACC : COL_MENU;
		uint16_t ink = active ? 0xFFFF : COL_TEXT;

		if (i == 5) /* a menu key is square: it opens a list, it does not run a command */
			fill_rect(fb, x, UI_SOFT_Y + 2, bw, UI_SOFT_H - 4, face);
		else
			ui_round(fb, x, UI_SOFT_Y + 2, bw, UI_SOFT_H - 4, 4, face);
		text_at(fb, x + (bw - ui_text_width(lab, 1)) / 2, UI_SOFT_Y + 13, lab, 1, ink);
	}
}

// Setup: a small sheet over the page, the way HP Prime's Setup view works. It lists
// the settings the calculator actually has, one row each, and the highlighted row is
// the one ENTER acts on.
static void draw_setup(uint16_t *fb)
{
	static const char *rows[SETUP_ROWS] = {"Angle mode", "Decimal digits", "Auto simplify", "Backlight"};
	char val[24];
	int x = 18, y = 78, w = LCD_W - 36, i;

	// A light wash over the page: the sheet has to read as floating above the
	// history without the harsh black scrim a desktop dialog would use.
	for (i = UI_STATUS_H; i < UI_HINT_Y; i++)
		for (int k = 0; k < LCD_W; k++)
			fb[i * LCD_W + k] = mix565(fb[i * LCD_W + k], COL_SOFT_T, 9);

	int hh = 22;

	ui_round(fb, x - 1, y - 1, w + 2, hh + SETUP_ROWS * 26 + 16, 7, COL_MENUB);
	ui_round(fb, x, y, w, hh + SETUP_ROWS * 26 + 14, 6, COL_BG);
	ui_round(fb, x, y, w, hh, 6, COL_TITLE);
	fill_rect(fb, x, y + 8, w, hh - 8, COL_TITLE); /* square off the strip's lower half */
	text_at(fb, x + 8, y + 15, "Setup", 1, 0xFFFF);
	for (i = 0; i < SETUP_ROWS; i++) {
		int ry = y + hh + 6 + i * 26;
		int sel = (i == s_setup_sel);

		if (sel)
			fill_rect(fb, x + 6, ry - 1, w - 12, 22, COL_BAR);
		text_at(fb, x + 12, ry + 14, rows[i], 1, sel ? COL_ACC : COL_TEXT);
		switch (i) {
		case 0:
			snprintf(val, sizeof val, "%s", s_angle_deg ? "Degree" : "Radian");
			break;
		case 1:
			snprintf(val, sizeof val, "%d", 6);
			break;
		case 2:
			snprintf(val, sizeof val, "On");
			break;
		default:
			snprintf(val, sizeof val, "100%%");
			break;
		}
		text_at(fb, x + w - 12 - ui_text_width(val, 1), ry + 14, val, 1, COL_DIM);
	}
	fill_rect(fb, x + 8, y + hh + SETUP_ROWS * 26 + 6, w - 16, 1, COL_SEP);
}

// Full-screen view: the selected scene at 1:1, panned by the cursor keys. HP Prime
// uses this for results too tall or too wide for the history area.
static void draw_view(uint16_t *fb)
{
	const ui_entry_t *e = ent(s_view);

	fill_rect(fb, 0, UI_STATUS_H, LCD_W, LCD_H - UI_STATUS_H, COL_BG);
	clip_set(0, UI_STATUS_H, LCD_W, UI_HINT_Y);
	if (e != NULL && e->is_scene)
		draw_scene(fb, &e->sc, e->ops, 4 - s_view_x, UI_STATUS_H + 4 + CR_BODY_ASC - s_view_y);
	else if (e != NULL)
		text_at(fb, 6, UI_STATUS_H + 16, e->text, 0, COL_TEXT);
	clip_all();
}

static void draw_hint(uint16_t *fb)
{
	const char *hint = s_setup ? "UP/DN  ENTER change  ESC done"
	               : s_view >= 0 ? "cursor pan  ESC back"
	               : s_browse ? "ENTER recall  ESC close"
	                          : (s_sel >= 0 ? "ENTER edit  V view  ESC clear"
	                                        : "UP/DN history  F4 list  F5 setup");

	fill_rect(fb, 0, UI_HINT_Y, LCD_W, LCD_H - UI_HINT_Y, COL_BG);
	text_at(fb, 5, UI_HINT_Y + 10, hint, 1, COL_DIM);
}

void ui_draw(uint16_t *fb)
{
	int i;

	clip_all();
	for (i = 0; i < LCD_W * LCD_H; i++)
		fb[i] = COL_BG;

	if (s_app == APP_HOME) {
		ui_home_draw(fb);
		return;
	}
	if (s_app == APP_PLOT) {
		ui_plot_draw(fb);
		return;
	}
	if (s_app == APP_FILES) {
		ui_files_draw(fb);
		return;
	}

	if (s_view >= 0) {
		const ui_entry_t *e = ent(s_view);
		char head[24];

		snprintf(head, sizeof head, "VIEW %d", s_count - s_view);
		ui_status_bar(fb, "CAS", head);
		(void) e;
	} else {
		draw_status(fb);
	}
	if (s_setup) {
		draw_tape(fb);
		draw_input(fb);
		draw_soft(fb);
		draw_setup(fb);
		draw_hint(fb);
		return;
	}
	if (s_view >= 0) {
		draw_view(fb);
		draw_soft(fb);
		draw_hint(fb);
		return;
	}
	draw_input(fb);
	// HP puts a thick rule under the entry line, marking where typing goes
	fill_rect(fb, 0, UI_INPUT_Y + UI_INPUT_H - 2, LCD_W, 2, COL_TEXT);
	if (s_browse)
		draw_browse(fb);
	else
		draw_tape(fb);
	draw_soft(fb);
	draw_hint(fb);
}
