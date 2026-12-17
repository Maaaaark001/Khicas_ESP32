// ui_plot.c - the graph screen: y = f(x), polar r(t) and parametric (x(t), y(t)).
//
// Sampling goes through the engine one point at a time: the screen submits
// float(eval(expr, x, v)) silently (no history entry) and calc_ui.c routes the
// reply back to ui_plot_eval_done(). Everything is portable; only the drawing
// primitives and the submit call come from the platform.
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ui_apps.h"

#define PLOT_N    150
#define PL_Y0     58
#define PL_Y1     278
#define PL_X0     24
#define PL_X1     236

enum { KIND_FUNC = 0, KIND_POLAR, KIND_PARAM };

static int s_kind;
static char s_e[2][64];
static int s_edit;      /* which expression the keyboard edits */
static int s_cur[2];    /* cursor in each expression */
static double s_px[PLOT_N], s_py[PLOT_N];
static signed char s_ok[PLOT_N];
static int s_i;         /* sample being computed */
static int s_phase;     /* parametric: 0 = x(t), 1 = y(t) */
static int s_plotting;
static double s_xmin = -10, s_xmax = 10, s_ymin = -6, s_ymax = 6;
// Set once the user has zoomed or panned: from then on the window is theirs, and
// redrawing must not silently refit it around the curve.
static int s_manual;
// Trace cursor: -1 off, otherwise the sample index under the cursor.
static int s_trace = -1;

void ui_plot_init(void)
{
	s_kind = KIND_FUNC;
	s_e[0][0] = 0;
	s_e[1][0] = 0;
	s_cur[0] = s_cur[1] = 0;
	s_edit = 0;
	s_plotting = 0;
	s_i = 0;
	s_phase = 0;
}

int ui_plot_busy(void) { return s_plotting; }

static const char *kind_name(void)
{
	return s_kind == KIND_FUNC ? "FUNC" : s_kind == KIND_POLAR ? "POLAR" : "PARAM";
}

// ---- sampling --------------------------------------------------------------

static double sample_x(int i)
{
	if (s_kind == KIND_FUNC)
		return s_xmin + (s_xmax - s_xmin) * (double) i / (double) (PLOT_N - 1);
	return 2.0 * 3.14159265358979323846 * (double) i / (double) (PLOT_N - 1);
}

static int submit_sample(void);

static void start_plot(void)
{
	s_i = 0;
	s_phase = 0;
	s_plotting = 1;
	s_manual = 0;   /* a fresh plot refits the window around the new curve */
	s_trace = -1;
	memset(s_ok, 0, sizeof s_ok);
	submit_sample();   /* the first sample has to be asked for explicitly */
}

// submit the evaluation for the current sample; returns 0 when nothing was sent
static int submit_sample(void)
{
	char buf[192];
	double v = sample_x(s_i);
	const char *e = s_e[s_phase];

	if (e[0] == 0) {
		s_plotting = 0;
		return 0;
	}
	snprintf(buf, sizeof buf, "float(eval(%s,%c,%.6g))", e,
	         s_kind == KIND_FUNC ? 'x' : 't', v);
	return ui_eval_submit(buf);
}

// The engine prints a real minus sign (U+2212, E2 88 92), not the ASCII hyphen, so
// atof() sees "−0.938" as no number at all and every negative sample became 0 - which
// drew sin(x) with a flat floor along the axis. Parse the sign ourselves.
static double num_of(const char *s)
{
	int neg = 0;

	while (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\r')
		s++;
	if ((unsigned char) s[0] == 0xE2 && (unsigned char) s[1] == 0x88 &&
	    (unsigned char) s[2] == 0x92) {
		neg = 1;
		s += 3;
	} else if (*s == '-') {
		neg = 1;
		s++;
	} else if (*s == '+') {
		s++;
	}
	{
		double v = atof(s);

		return neg ? -v : v;
	}
}

int ui_plot_eval_done(const char *expr, const char *text, int status)
{
	double v;

	(void) expr;
	if (!s_plotting)
		return 0;
	s_ok[s_i] = 0;
	if (status == UI_OK && text != NULL) {
		v = num_of(text);
		// reject anything that is not a finite number (complex, errors, garbage)
		if (v == v && v < 1e30 && v > -1e30) {
			if (s_kind == KIND_FUNC) {
				s_px[s_i] = sample_x(s_i);
				s_py[s_i] = v;
				s_ok[s_i] = 1;
			} else if (s_kind == KIND_POLAR) {
				double t = sample_x(s_i);
				s_px[s_i] = v * cos(t);
				s_py[s_i] = v * sin(t);
				s_ok[s_i] = 1;
			} else if (s_phase == 0) {
				s_px[s_i] = v;
				s_phase = 1;
				return submit_sample();
			} else {
				s_py[s_i] = v;
				s_ok[s_i] = 1;
				s_phase = 0;
			}
		}
	}

	if (++s_i >= PLOT_N) {
		s_plotting = 0;
		s_phase = 0;
		return 1;
	}
	submit_sample();
	return 1;
}

// ---- window ----------------------------------------------------------------

// Fit the y axis (function mode) or the whole box (polar/parametric, equal scale)
static void fit_window(void)
{
	int i, n = 0;
	double x0 = 1e30, x1 = -1e30, y0 = 1e30, y1 = -1e30;

	if (s_manual)
		return;
	if (s_kind == KIND_FUNC) {
		y0 = 1e30;
		y1 = -1e30;
		for (i = 0; i < PLOT_N; i++)
			if (s_ok[i]) {
				if (s_py[i] < y0) y0 = s_py[i];
				if (s_py[i] > y1) y1 = s_py[i];
			}
		if (y0 > y1) {
			s_ymin = -6;
			s_ymax = 6;
		} else {
			double pad = (y1 - y0) * 0.08 + 1e-9;
			s_ymin = y0 - pad;
			s_ymax = y1 + pad;
		}
		if (s_ymax - s_ymin < 1e-9)
			s_ymax = s_ymin + 1;
		return;
	}
	for (i = 0; i < PLOT_N; i++)
		if (s_ok[i]) {
			if (s_px[i] < x0) x0 = s_px[i];
			if (s_px[i] > x1) x1 = s_px[i];
			if (s_py[i] < y0) y0 = s_py[i];
			if (s_py[i] > y1) y1 = s_py[i];
			n++;
		}
	if (n == 0) {
		s_xmin = -6; s_xmax = 6; s_ymin = -6; s_ymax = 6;
		return;
	}
	if (x1 - x0 < 1e-9) { x0 -= 1; x1 += 1; }
	if (y1 - y0 < 1e-9) { y0 -= 1; y1 += 1; }
	{
		double mx = (x1 - x0) * 0.08, my = (y1 - y0) * 0.08;
		double w = x1 - x0 + 2 * mx, h = y1 - y0 + 2 * my;
		double aspect = (double) (PL_X1 - PL_X0) / (double) (PL_Y1 - PL_Y0);
		double cx = (x0 + x1) / 2, cy = (y0 + y1) / 2;

		if (w / h < aspect)
			w = h * aspect;
		else
			h = w / aspect;
		s_xmin = cx - w / 2;
		s_xmax = cx + w / 2;
		s_ymin = cy - h / 2;
		s_ymax = cy + h / 2;
	}
}

static int mx(double x)
{
	return PL_X0 + (int) ((x - s_xmin) / (s_xmax - s_xmin) * (PL_X1 - PL_X0));
}

static int my(double y)
{
	return PL_Y1 - (int) ((y - s_ymin) / (s_ymax - s_ymin) * (PL_Y1 - PL_Y0));
}

static void line(uint16_t *fb, int x0, int y0, int x1, int y1, uint16_t c)
{
	int dx = x1 - x0, dy = y1 - y0;
	int n = (dx > 0 ? dx : -dx) > (dy > 0 ? dy : -dy) ? ((dx > 0 ? dx : -dx)) : (dy > 0 ? dy : -dy);
	int i;

	if (n <= 0) {
		ui_fill(fb, x0, y0, 1, 1, c);
		return;
	}
	for (i = 0; i <= n; i++) {
		int x = x0 + dx * i / n, y = y0 + dy * i / n;
		ui_fill(fb, x, y, 2, 1, c);
	}
}

// ---- drawing ---------------------------------------------------------------

static void draw_labels(uint16_t *fb);

static void draw_axes(uint16_t *fb)
{
	int i;
	char buf[24];

	ui_fill(fb, 0, PL_Y0, LCD_W, PL_Y1 - PL_Y0, 0xFFFF);
	// grid: four divisions each way
	for (i = 1; i < 4; i++) {
		int x = PL_X0 + (PL_X1 - PL_X0) * i / 4;
		int y = PL_Y0 + (PL_Y1 - PL_Y0) * i / 4;
		ui_fill(fb, x, PL_Y0, 1, PL_Y1 - PL_Y0, UI_COL_SEP);
		ui_fill(fb, PL_X0, y, PL_X1 - PL_X0, 1, UI_COL_SEP);
	}
	// axes at the origin when it is in view
	if (s_ymin < 0 && s_ymax > 0)
		ui_fill(fb, PL_X0, my(0), PL_X1 - PL_X0, 1, UI_COL_MENUB);
	if (s_xmin < 0 && s_xmax > 0)
		ui_fill(fb, mx(0), PL_Y0, 1, PL_Y1 - PL_Y0, UI_COL_MENUB);

}

// Range labels live outside the chart clip: drawing them inside would cut them
// at the frame edge (they sit in the 24 px gutter on the left and below the axis).
static void draw_labels(uint16_t *fb)
{
	char buf[24];

	snprintf(buf, sizeof buf, "%.3g", s_xmin);
	ui_text(fb, 2, PL_Y1 + 11, buf, 1, UI_COL_DIM);
	snprintf(buf, sizeof buf, "%.3g", s_xmax);
	ui_text(fb, PL_X1 - ui_text_width(buf, 1), PL_Y1 + 11, buf, 1, UI_COL_DIM);
	snprintf(buf, sizeof buf, "%.3g", s_ymax);
	ui_text(fb, 2, PL_Y0 + 8, buf, 1, UI_COL_DIM);
	snprintf(buf, sizeof buf, "%.3g", s_ymin);
	ui_text(fb, 2, PL_Y1 - 2, buf, 1, UI_COL_DIM);
}

static void draw_curve(uint16_t *fb)
{
	int i, last = -1, lastx = 0, lasty = 0;

	for (i = 0; i < (s_plotting ? s_i + 1 : PLOT_N) && i < PLOT_N; i++) {
		int x, y;

		if (!s_ok[i]) {
			last = -1;
			continue;
		}
		x = mx(s_px[i]);
		y = my(s_py[i]);
		if (x < PL_X0 - 4 || x > PL_X1 + 4 || y < PL_Y0 - 4 || y > PL_Y1 + 4) {
			last = -1;
			continue;
		}
		if (last >= 0) {
			if (y - lasty > 200 || lasty - y > 200)
				line(fb, x, y, x, y, UI_COL_ACC); /* discontinuity: don't bridge */
			else
				line(fb, lastx, lasty, x, y, UI_COL_ACC);
		}
		last = 1;
		lastx = x;
		lasty = y;
	}
}

// Trace: a ring on the sampled point plus its coordinates along the bottom edge, the
// way Prime's Trace tool reports where the cursor is.
static void draw_trace_mark(uint16_t *fb)
{
	int x, y, i;

	if (s_trace < 0 || s_trace >= PLOT_N || !s_ok[s_trace])
		return;
	x = mx(s_px[s_trace]);
	y = my(s_py[s_trace]);
	for (i = 0; i < 5; i++) {
		int w = (i == 0 || i == 4) ? 1 : 3;

		ui_fill(fb, x - w / 2, y - 2 + i, w, 1, UI_COL_ERR);
	}
}

// The coordinates go in their own strip above the hint line. It must be drawn after
// the chart's clip is lifted, or the clip cuts it off (it sits below the chart).
static void draw_trace_text(uint16_t *fb)
{
	char buf[48];

	if (s_trace < 0 || s_trace >= PLOT_N || !s_ok[s_trace])
		return;
	snprintf(buf, sizeof buf, "%.4g, %.4g", s_px[s_trace], s_py[s_trace]);
	ui_fill(fb, 0, UI_HINT_Y - 14, LCD_W, 13, UI_COL_MENU);
	ui_fill(fb, 0, UI_HINT_Y - 14, LCD_W, 1, UI_COL_MENUB);
	ui_text(fb, 5, UI_HINT_Y - 4, buf, 1, UI_COL_TEXT);
}

static void draw_expr(uint16_t *fb)
{
	int y = UI_STATUS_H + 4;
	int i;
	char buf[96];

	for (i = 0; i < (s_kind == KIND_PARAM ? 2 : 1); i++) {
		const char *lab = i == 0 ? (s_kind == KIND_FUNC ? "Y=" : s_kind == KIND_POLAR ? "r=" : "X=") : "Y=";
		int active = (i == s_edit);
		int n = (int) strlen(s_e[i]);
		int cx = 16 + ui_text_width(lab, 1);

		snprintf(buf, sizeof buf, "%s", lab);
		ui_text(fb, 2, y + 13, buf, 1, active ? UI_COL_ACC : UI_COL_DIM);
		ui_text(fb, cx, y + 13, s_e[i], 1, UI_COL_TEXT);
		if (active && ((s_cur[i] & 8) == 0))
			ui_fill(fb, cx + ui_text_width(s_e[i], 1) + 1, y + 2, 1, 14, UI_COL_ACC);
		(void) n;
		y += 17;
	}
}

void ui_plot_draw(uint16_t *fb)
{
	char right[32];

	if (s_plotting)
		snprintf(right, sizeof right, "%d%%", s_i * 100 / PLOT_N);
	else
		snprintf(right, sizeof right, "%s", kind_name());
	ui_status_bar(fb, "PLOT", right);
	ui_fill(fb, 0, UI_STATUS_H, LCD_W, UI_HINT_Y - UI_STATUS_H, UI_COL_BG);
	draw_expr(fb);
	if (!s_plotting)
		fit_window();
	else
		fit_window();
	ui_clipset(PL_X0, PL_Y0, PL_X1 + 1, PL_Y1 + 1);
	draw_axes(fb);
	draw_curve(fb);
	draw_trace_mark(fb);
	ui_clipall();
	draw_labels(fb);
	draw_trace_text(fb);

	ui_fill(fb, 0, UI_HINT_Y, LCD_W, LCD_H - UI_HINT_Y, UI_COL_BG);
	ui_text(fb, 5, UI_HINT_Y + 10,
	        s_plotting ? "ESC stop"
	                   : s_trace >= 0 ? "arrows step  F4 off  F5 reset"
	                                  : "ENTER plot  arrows zoom  F4 trace",
	        1, UI_COL_DIM);
}

// ---- keys ------------------------------------------------------------------

static void expr_insert(int c)
{
	char *e = s_e[s_edit];
	int *cur = &s_cur[s_edit];
	int len = (int) strlen(e);

	if (len >= (int) sizeof s_e[0] - 2)
		return;
	memmove(e + *cur + 1, e + *cur, (size_t) (len - *cur + 1));
	e[*cur] = (char) c;
	(*cur)++;
}

void ui_plot_key(int key)
{
	if (key >= KEY_F1 && key <= KEY_F3) {
		s_kind = (key == KEY_F1) ? KIND_FUNC : (key == KEY_F2) ? KIND_POLAR : KIND_PARAM;
		s_edit = 0;
		s_plotting = 0;
		return;
	}
	if (s_plotting) {
		if (key == KEY_ESCAPE)
			s_plotting = 0;
		return;
	}
	switch (key) {
	case KEY_ENTER:
		if (s_e[0][0])
			start_plot();
		return;
	case KEY_ESCAPE:
		ui_apps_switch(APP_HOME);
		return;
	case KEY_UP:
	case KEY_DOWN:
		if (s_kind == KIND_PARAM) {
			s_edit ^= 1;
			return;
		}
		/* once a curve is drawn the vertical keys zoom instead of editing */
		if (s_px[0] != 0 || s_ok[0]) {
			double cy = (s_ymin + s_ymax) / 2, h = (s_ymax - s_ymin) / (key == KEY_UP ? 3.0 : -3.0);
			if (h > 1e-9 || h < -1e-9) {
				s_ymin = cy - h / 2;
				s_ymax = cy + h / 2;
				s_manual = 1;
			}
		}
		return;
	case KEY_LEFT:
	case KEY_RIGHT: {
		int *cur = &s_cur[s_edit];
		if (s_trace >= 0) {   /* tracing: step the cursor along the curve */
			int d = (key == KEY_RIGHT) ? 1 : -1;

			s_trace += d;
			while (s_trace >= 0 && s_trace < PLOT_N && !s_ok[s_trace])
				s_trace += d;
			if (s_trace < 0 || s_trace >= PLOT_N)
				s_trace = (d > 0) ? -1 : -1;
			return;
		}
		/* with a curve on screen the horizontal keys pan, not move the caret */
		if (s_px[0] != 0 || s_ok[0]) {
			double w = (s_xmax - s_xmin) / (key == KEY_RIGHT ? 6.0 : -6.0);
			s_xmin += w;
			s_xmax += w;
			s_manual = 1;
			return;
		}
		if (key == KEY_LEFT) {
			if (*cur > 0)
				(*cur)--;
		} else if (*cur < (int) strlen(s_e[s_edit])) {
			(*cur)++;
		}
		return;
	}
	case KEY_F4:
		/* trace: park the cursor on the middle sample, then move it with the keys */
		if (s_ok[PLOT_N / 2]) {
			s_trace = s_trace < 0 ? PLOT_N / 2 : -1;
		}
		return;
	case KEY_F5:
		/* reset the window to the automatic fit */
		s_manual = 0;
		s_trace = -1;
		return;
	case KEY_BACKSPACE: {
		char *e = s_e[s_edit];
		int *cur = &s_cur[s_edit];
		if (*cur > 0) {
			int len = (int) strlen(e);
			memmove(e + *cur - 1, e + *cur, (size_t) (len - *cur + 1));
			(*cur)--;
		}
		return;
	}
	default:
		if (key >= 0x20 && key < 0x7F)
			expr_insert(key);
		return;
	}
}
