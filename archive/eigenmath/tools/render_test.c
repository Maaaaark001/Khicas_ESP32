// tools/render_test.c - rasterise cas_render scenes to PPM for quick layout checks.
//
//   render_test "expand((x-1)^10)" "1/3+1/6" ...
//
// Writes logs/render_<n>.ppm at the device width (240 px).
#include "cas_port.h"
#include "cas_render.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cas_font_data.h"
#include "defs.h"

struct atom *cas_last_result(void);
void cas_run(char *buf);

#define WIDTH 240

static unsigned char g_pix[WIDTH * 512][3];
static int g_h;

static void clear_canvas(int h)
{
	int i;
	g_h = h;
	for (i = 0; i < WIDTH * h; i++) {
		g_pix[i][0] = 247;
		g_pix[i][1] = 248;
		g_pix[i][2] = 250;
	}
}

static void put(int x, int y, int v)
{
	unsigned char *p;
	if (x < 0 || x >= WIDTH || y < 0 || y >= g_h)
		return;
	p = g_pix[y * WIDTH + x];
	p[0] = p[1] = p[2] = (unsigned char) v;
}

static void fill_rect(int x, int y, int w, int h)
{
	int i, j;
	for (j = 0; j < h; j++)
		for (i = 0; i < w; i++)
			put(x + i, y + j, 30);
}

static const cr_font_glyph_t *find_body(int cp)
{
	int i;
	for (i = 0; i < CR_FONT_BODY_COUNT; i++)
		if (cr_font_body[i].cp == cp)
			return &cr_font_body[i];
	return NULL;
}

static const cr_font_small_glyph_t *find_small(int cp)
{
	int i;
	for (i = 0; i < CR_FONT_SMALL_COUNT; i++)
		if (cr_font_small[i].cp == cp)
			return &cr_font_small[i];
	return NULL;
}

static void draw_scene(cr_scene *sc, int ox, int oy, int color)
{
	int i;
	for (i = 0; i < sc->n; i++) {
		cr_op *o = &sc->ops[i];
		int x = ox + o->x, y = oy + o->y;
		if (o->kind == CR_OP_GLYPH) {
			int r, c;
			const uint8_t *rows;
			int adv, h, stride;
			if (o->size == 0) {
				const cr_font_glyph_t *g = find_body(o->cp);
				if (!g)
					continue;
				rows = (const uint8_t *) g->rows;
				adv = CR_FONT_BODY_CELL;
				h = CR_FONT_BODY_ASC + CR_FONT_BODY_DESC;
			} else {
				const cr_font_small_glyph_t *g = find_small(o->cp);
				if (!g)
					continue;
				rows = (const uint8_t *) g->rows;
				adv = CR_FONT_SMALL_CELL;
				h = CR_FONT_SMALL_ASC + CR_FONT_SMALL_DESC;
			}
			stride = (adv + 1) / 2;
			for (r = 0; r < h; r++)
				for (c = 0; c < adv; c++) {
					int a = (c & 1) ? (rows[r * stride + (c >> 1)] & 0x0F)
					                : (rows[r * stride + (c >> 1)] >> 4);
					if (a >= 8)
						put(x + c, y + r, color);
				}
		} else if (o->kind == CR_OP_RULE) {
			fill_rect(x, y, o->w, 1);
		} else if (o->kind == CR_OP_PAREN_L || o->kind == CR_OP_PAREN_R) {
			int r, left = (o->kind == CR_OP_PAREN_L);
			for (r = 0; r < o->h; r++) {
				double t = (o->h > 1) ? (double) r / (double) (o->h - 1) : 0.0;
				double d = (2.0 * t - 1.0);
				int off = (int) (((o->w - 1) * d * d) + 0.5);
				int px = left ? x + off : x + (o->w - 1) - off;
				put(px, y + r, color);
				put(px, y + r + 1, color);
			}
		} else if (o->kind == CR_OP_BRACK_L || o->kind == CR_OP_BRACK_R) {
			int r, left = (o->kind == CR_OP_BRACK_L);
			int cx = left ? x : x + o->w - 1;
			for (r = 0; r < o->h; r++)
				put(cx, y + r, color);
			for (r = 0; r < 2; r++) {
				int k;
				for (k = 0; k < o->w; k++)
					put(left ? x + k : x + o->w - 1 - k, y + (o->h > 1 ? r : 0), color);
			}
			for (r = 0; r < 2; r++) {
				int k;
				for (k = 0; k < o->w; k++)
					put(left ? x + k : x + o->w - 1 - k, y + o->h - 1 - r, color);
			}
		}
	}
}

static void write_ppm(const char *path)
{
	FILE *f = fopen(path, "wb");
	int y, x;
	if (!f) {
		fprintf(stderr, "cannot write %s\n", path);
		return;
	}
	fprintf(f, "P6\n%d %d\n255\n", WIDTH, g_h);
	for (y = 0; y < g_h; y++)
		for (x = 0; x < WIDTH; x++)
			fwrite(g_pix[y * WIDTH + x], 1, 3, f);
	fclose(f);
}

static void sink(const char *text, size_t len, int color, void *ctx)
{
	(void) len;
	(void) ctx;
	if (color == 2)
		fputs(text, stderr);
}

int main(int argc, char **argv)
{
	static cr_op ops[CR_MAX_OPS];
	cr_scene sc;
	int i;

	if (cas_runtime_init(8192, 8192, 48, 0) != 0) {
		fprintf(stderr, "init failed\n");
		return 2;
	}
	cas_out_set_sink(sink, NULL);

	for (i = 1; i < argc; i++) {
		char buf[512];
		int dump = 0;
		char path[128];
		int n;

		if (argv[i][0] == '@') {
			dump = 1;
			argv[i]++;
		}
		snprintf(buf, sizeof buf, "%s\n", argv[i]);
		cas_run(buf);
		if (!cas_render(cas_last_result(), WIDTH - 8, &sc, ops, CR_MAX_OPS)) {
			fprintf(stderr, "%s: render failed\n", argv[i]);
			continue;
		}
		snprintf(path, sizeof path, "logs/render_%d.ppm", i);
		clear_canvas((sc.h + 16 < 512) ? sc.h + 16 : 511);
		draw_scene(&sc, 4, 8, 30);
		write_ppm(path);
		printf("%-28s scene %3dx%3d ops %4d -> %s\n", argv[i], sc.w, sc.h, sc.n, path);
		if (dump) {
			int k;
			for (k = 0; k < sc.n; k++)
				printf("  op%02d kind=%d x=%3d y=%3d w=%3d h=%3d cp=%04X s=%d\n", k,
				       sc.ops[k].kind, sc.ops[k].x, sc.ops[k].y, sc.ops[k].w,
				       sc.ops[k].h, sc.ops[k].cp, sc.ops[k].size);
		}
		n = 0;
		(void) n;
	}
	return 0;
}
