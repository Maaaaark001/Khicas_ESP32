// cas_render.h - typeset an evaluated expression into drawing primitives.
//
// The engine's own formatter (fmt.c) paints a fixed character grid. A grid cannot fit a
// narrow screen: expand((x-1)^10) is 87 columns wide, so the grid must be cut or wrapped
// and its superscript rows come apart. This layer walks the expression graph while it is
// still live and produces pixel-space primitives instead, so the UI only has to blit.
#ifndef CAS_RENDER_H
#define CAS_RENDER_H

#include <stdint.h>

// Worst case is a few thousand glyphs (a 1000 digit result is 1000 of them).
#define CR_MAX_OPS 8192

enum {
	CR_OP_GLYPH = 0, // one character cell, (x, y) is its top-left corner
	CR_OP_RULE = 1,  // horizontal line, (x, y) start, w = length
	CR_OP_PAREN_L = 2,
	CR_OP_PAREN_R = 3,
	CR_OP_BRACK_L = 4,
	CR_OP_BRACK_R = 5
};

typedef struct {
	int16_t x, y;
	int16_t w, h;
	uint16_t cp;
	uint8_t kind;
	uint8_t size; // 0 = body, 1 = small (superscripts, denominators)
} cr_op;

typedef struct {
	cr_op *ops;
	int n;
	int w, h;
} cr_scene;

struct atom;

// Lays out p for a screen max_w pixels wide. Returns 1 on success, 0 if the buffer was
// too small (the caller should fall back to plain text).
int cas_render(struct atom *p, int max_w, cr_scene *sc, cr_op *ops, int cap);

#endif
