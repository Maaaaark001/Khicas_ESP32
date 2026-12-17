// cas_render.c - lay an evaluated expression out for a narrow screen.
//
// fmt.c paints a fixed character grid: expand((x-1)^10) comes out 87 columns wide, so the
// grid has to be cut or wrapped, and the moment that happens the superscript row is torn
// away from its base and the frame characters scatter. This module walks the expression
// graph instead and emits pixel coordinates: real raised superscripts, stacked fractions
// with a rule between them, parentheses scaled to their content, and line breaks at the
// +/- boundaries of a sum, including inside a call's argument list.
#include "cas_render.h"
#include "cas_font.h"
#include "cas_font_metrics.h"

#include "defs.h"
#include "prototypes.h"

#define CR_LINE_LEAD   3
#define CR_CONT_INDENT 12
#define CR_FACTOR_GAP  3
#define CR_SIGN_GAP    4
#define CR_MAX_LINES   128
#define CR_MAX_PIECES  64
#define CR_MAX_ITEMS   192
#define CR_MAX_TEXT    600
#define CR_PAREN_W     4
#define CR_BRACK_W     4
#define CR_MAX_GRID    8

#define CR_BODY  0
#define CR_SMALL 1
#define CR_TINY  2

// A fraction inside a fraction is set one size smaller, so a nested quotient stays
// compact instead of doubling the block height (HP Prime does the same).
#define CTX_IN_FRAC 0x100

// A laid out fragment. "first/count" is its slice of the op arena, in its own
// coordinates: x grows right from the left edge, y == 0 is the baseline.
typedef struct {
	int first, count;
	int w, asc, desc;
} box_t;

typedef struct {
	box_t box;
	int x;
} piece_t;

typedef struct {
	piece_t p[CR_MAX_PIECES];
	int n, w, asc, desc;
} line_t;

// One thing that may be placed on a line; brk says a line break is allowed in front.
typedef struct {
	box_t box;
	uint8_t brk;
	uint8_t gap;
} item_t;

static cr_op *s_ops;
static int s_cap, s_n, s_fail;

static int cr_cell(int size) { return size == 0 ? CR_BODY_CELL : (size == 1 ? CR_SMALL_CELL : CR_TINY_CELL); }
static int cr_glyph_adv(uint16_t cp, int size) { return cas_glyph_adv(cp, size == 0 ? CAS_FONT_BODY : (size == 1 ? CAS_FONT_SMALL : CAS_FONT_TINY)); }
static int cr_asc(int size) { return size == 0 ? CR_BODY_ASC : (size == 1 ? CR_SMALL_ASC : CR_TINY_ASC); }
static int cr_desc(int size) { return size == 0 ? CR_BODY_DESC : (size == 1 ? CR_SMALL_DESC : CR_TINY_DESC); }
static int imax(int a, int b) { return a > b ? a : b; }
static int imin(int a, int b) { return a < b ? a : b; }

static void op_push(int kind, int x, int y, int w, int h, int cp, int size)
{
	cr_op *o;

	if (s_n >= s_cap) {
		s_fail = 1;
		return;
	}
	o = &s_ops[s_n++];
	o->kind = (uint8_t) kind;
	o->size = (uint8_t) size;
	o->x = (int16_t) x;
	o->y = (int16_t) y;
	o->w = (int16_t) w;
	o->h = (int16_t) h;
	o->cp = (uint16_t) cp;
}

static void box_shift(box_t b, int dx, int dy)
{
	int i;

	if (dx == 0 && dy == 0)
		return;
	for (i = b.first; i < b.first + b.count; i++) {
		s_ops[i].x = (int16_t) (s_ops[i].x + dx);
		s_ops[i].y = (int16_t) (s_ops[i].y + dy);
	}
}

static int u8_decode(const char *s, uint16_t *out, int max)
{
	const unsigned char *p = (const unsigned char *) s;
	int n = 0;

	while (*p && n < max) {
		uint16_t c;
		if (p[0] < 0x80) {
			c = p[0];
			p += 1;
		} else if ((p[0] & 0xE0) == 0xC0 && p[1]) {
			c = (uint16_t) (((p[0] & 0x1F) << 6) | (p[1] & 0x3F));
			p += 2;
		} else if ((p[0] & 0xF0) == 0xE0 && p[1] && p[2]) {
			c = (uint16_t) (((p[0] & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F));
			p += 3;
		} else {
			p += 1;
			continue;
		}
		out[n++] = c;
	}
	return n;
}

static int u8_encode(char *out, int cap, int n, int cp)
{
	if (n + 4 > cap)
		return n;
	if (cp < 0x80) {
		out[n++] = (char) cp;
	} else if (cp < 0x800) {
		out[n++] = (char) (0xC0 | (cp >> 6));
		out[n++] = (char) (0x80 | (cp & 0x3F));
	} else {
		out[n++] = (char) (0xE0 | (cp >> 12));
		out[n++] = (char) (0x80 | ((cp >> 6) & 0x3F));
		out[n++] = (char) (0x80 | (cp & 0x3F));
	}
	return n;
}

static box_t box_text_cp(const uint16_t *cp, int n, int size)
{
	box_t b;
	int i;

	int x = 0;

	b.first = s_n;
	b.asc = cr_asc(size);
	b.desc = cr_desc(size);
	for (i = 0; i < n; i++) {
		op_push(CR_OP_GLYPH, x, -cr_asc(size), 0, 0, cp[i], size);
		x += cr_glyph_adv(cp[i], size);
	}
	b.w = x;
	b.count = s_n - b.first;
	return b;
}

static box_t box_text(const char *s, int size)
{
	uint16_t cp[CR_MAX_TEXT];
	int n = u8_decode(s, cp, CR_MAX_TEXT);

	return box_text_cp(cp, n, size);
}

// Symbol names carry Greek letters as substrings ("theta", "pi", "hbar"), the same way
// fmt.c's symbol_name_tab does.
static const struct {
	const char *name;
	uint16_t cp;
} s_symtab[] = {
	{"Alpha", 0x0391}, {"Beta", 0x0392}, {"Gamma", 0x0393}, {"Delta", 0x0394},
	{"Epsilon", 0x0395}, {"Zeta", 0x0396}, {"Eta", 0x0397}, {"Theta", 0x0398},
	{"Iota", 0x0399}, {"Kappa", 0x039A}, {"Lambda", 0x039B}, {"Mu", 0x039C},
	{"Nu", 0x039D}, {"Xi", 0x039E}, {"Omicron", 0x039F}, {"Pi", 0x03A0},
	{"Rho", 0x03A1}, {"Sigma", 0x03A3}, {"Tau", 0x03A4}, {"Upsilon", 0x03A5},
	{"Phi", 0x03A6}, {"Chi", 0x03A7}, {"Psi", 0x03A8}, {"Omega", 0x03A9},
	{"alpha", 0x03B1}, {"beta", 0x03B2}, {"gamma", 0x03B3}, {"delta", 0x03B4},
	{"epsilon", 0x03B5}, {"zeta", 0x03B6}, {"eta", 0x03B7}, {"theta", 0x03B8},
	{"iota", 0x03B9}, {"kappa", 0x03BA}, {"lambda", 0x03BB}, {"mu", 0x03BC},
	{"nu", 0x03BD}, {"xi", 0x03BE}, {"omicron", 0x03BF}, {"pi", 0x03C0},
	{"rho", 0x03C1}, {"sigma", 0x03C3}, {"tau", 0x03C4}, {"upsilon", 0x03C5},
	{"phi", 0x03C6}, {"chi", 0x03C7}, {"psi", 0x03C8}, {"omega", 0x03C9},
	{"hbar", 0x210F},
};

static int sym_text(const char *name, char *out, int cap)
{
	int i = 0, n = 0, k;

	if (name == NULL) {
		out[0] = 0;
		return 0;
	}
	while (name[i]) {
		int matched = 0;
		for (k = 0; k < (int) (sizeof s_symtab / sizeof s_symtab[0]); k++) {
			int len = (int) strlen(s_symtab[k].name);
			if (strncmp(name + i, s_symtab[k].name, (size_t) len) == 0) {
				n = u8_encode(out, cap - 1, n, s_symtab[k].cp);
				i += len;
				matched = 1;
				break;
			}
		}
		if (!matched) {
			if (n + 1 >= cap)
				break;
			out[n++] = name[i++];
		}
	}
	out[n] = 0;
	return n;
}

// Text of a leaf atom. Returns 0 if p is not a leaf.
static int leaf_text(struct atom *p, char *out, int cap)
{
	char tmp[CR_MAX_TEXT];
	char *s;

	if (isrational(p)) {
		s = mstr(p->u.q.a);
		snprintf(tmp, sizeof tmp, "%s", s);
		if (MEQUAL(p->u.q.b, 1)) {
			snprintf(out, cap, "%s", tmp);
		} else {
			size_t k = strlen(tmp);
			snprintf(out, cap, "%s/", tmp);
			s = mstr(p->u.q.b);
			snprintf(out + k + 1, cap - (int) k - 1, "%s", s);
		}
		return 1;
	}
	if (isdouble(p)) {
		snprintf(out, cap, "%.6g", p->u.d);
		return 1;
	}
	if (issymbol(p)) {
		sym_text(p->u.usym.name, out, cap);
		return 1;
	}
	if (isstr(p)) {
		snprintf(out, cap, "%s", p->u.str);
		return 1;
	}
	return 0;
}

static box_t box_atom(struct atom *p, int size, int ctx);

static int mul_has_denominator(struct atom *p)
{
	struct atom *q = cdr(p);

	while (iscons(q)) {
		struct atom *f = car(q);
		if (iscons(f) && car(f) == symbol(POWER) && isnum(caddr(f)) && isnegativenumber(caddr(f)))
			return 1;
		q = cdr(q);
	}
	return 0;
}

// A box owns every op from its earliest part to the arena's current top. Argument
// evaluation order is unspecified in C, so the earliest index must be taken, never
// assumed to be the first argument.
static box_t box_join(box_t *part, int n, int gap)
{
	box_t b;
	int i, x = 0, asc = 0, desc = 0, first, end;

	if (n <= 0)
		return box_text("", 0);
	first = part[0].first;
	end = part[0].first + part[0].count;
	for (i = 0; i < n; i++) {
		first = imin(first, part[i].first);
		end = imax(end, part[i].first + part[i].count);
		box_shift(part[i], x, 0);
		asc = imax(asc, part[i].asc);
		desc = imax(desc, part[i].desc);
		x += part[i].w;
		if (i + 1 < n)
			x += gap;
	}
	b.first = first;
	// NOT s_n - first: a part may have been built before its siblings (box_quotient
	// builds the whole numerator, then the whole denominator), so s_n would swallow
	// the siblings' ops and shift them twice.
	b.count = end - first;
	b.w = x;
	b.asc = asc;
	b.desc = desc;
	return b;
}

// x^e with the exponent raised and set smaller.
static box_t box_pow(box_t base, box_t exp)
{
	int dy = -(CR_BODY_ASC - CR_SMALL_ASC) - 1;
	box_t b;

	box_shift(exp, base.w + 1, dy);
	b.first = imin(base.first, exp.first);
	b.count = s_n - b.first;
	b.w = base.w + 1 + exp.w;
	b.asc = imax(base.asc, exp.asc - dy);
	b.desc = imax(base.desc, exp.desc + dy);
	return b;
}

// sqrt (and n-th root): a radical sign, an overbar over the radicand, and a small
// index for n > 2. HP Prime draws roots this way instead of "x^(1/2)".
static box_t box_radical(box_t base, int n, int size)
{
	int top = -(base.asc + 3);
	int x0 = 0, glyph_at;
	box_t b, idx;

	if (n > 2) {
		char ib[8];
		snprintf(ib, sizeof ib, "%d", n);
		idx = box_text(ib, CR_SMALL);
		box_shift(idx, 0, top + 2);
		x0 = idx.w;
	}
	int rad = cr_glyph_adv(0x221A, size);

	glyph_at = s_n;
	op_push(CR_OP_GLYPH, x0, top, 0, 0, 0x221A, size);
	box_shift(base, x0 + rad - 1, 0);
	op_push(CR_OP_RULE, x0 + rad - 2, top, base.w + 5, 1, 0, 0);
	b.first = imin(base.first, glyph_at);
	if (n > 2)
		b.first = imin(b.first, idx.first);
	b.count = s_n - b.first;
	b.w = x0 + rad + base.w + 3;
	b.asc = base.asc + 3;
	b.desc = base.desc;
	return b;
}

// The base of a negative power, with the sign of the exponent dropped: x^-1 -> x,
// x^-1/2 -> sqrt(x), x^-3 -> x^3. Without this a reciprocal of a square root came out
// as "2^(1/2)" under the bar instead of a radical sign.
static box_t box_pow_abs(struct atom *base, struct atom *ex, int size)
{
	int n = 0;
	char eb[64];

	if (isrational(ex)) {
		if (MEQUAL(ex->u.q.b, 2))
			n = 2;
		else if (MEQUAL(ex->u.q.b, 3))
			n = 3;
		else if (MEQUAL(ex->u.q.b, 4))
			n = 4;
		else if (MEQUAL(ex->u.q.b, 5))
			n = 5;
		if (n && (MEQUAL(ex->u.q.a, 1) || MEQUAL(ex->u.q.a, -1)))
			return box_radical(box_atom(base, size, 0), n, size);
	}
	if (leaf_text(ex, eb, sizeof eb)) {
		char *minus = strchr(eb, '-');
		if (minus)
			memmove(minus, minus + 1, strlen(minus));
		return box_pow(box_atom(base, size, 3), box_text(eb, CR_SMALL));
	}
	return box_atom(base, size, 3);
}

static box_t box_frac(box_t num, box_t den)
{
	int barw = imax(num.w, den.w) + 6;
	int numdy = -(num.desc + 2);
	int dendy = den.asc + 3;
	box_t b;

	box_shift(num, (barw - num.w) / 2, numdy);
	op_push(CR_OP_RULE, 0, 0, barw, 1, 0, 0); // pushed between the two halves
	box_shift(den, (barw - den.w) / 2, dendy);
	b.first = imin(num.first, den.first);
	b.count = s_n - b.first;
	b.w = barw;
	b.asc = num.asc - numdy;
	b.desc = dendy + den.desc;
	return b;
}

// Parentheses (or brackets) that grow with their content.
static box_t box_group(box_t inner, int brack)
{
	box_t b;
	int w = brack ? CR_BRACK_W : CR_PAREN_W;
	int h = inner.asc + inner.desc + 2;
	int y = -inner.asc - 1;

	box_shift(inner, w, 0);
	op_push(brack ? CR_OP_BRACK_L : CR_OP_PAREN_L, 0, y, w, h, 0, 0);
	op_push(brack ? CR_OP_BRACK_R : CR_OP_PAREN_R, w + inner.w, y, w, h, 0, 0);
	b.first = inner.first;
	b.count = s_n - inner.first;
	b.w = inner.w + 2 * w;
	b.asc = inner.asc + 1;
	b.desc = inner.desc + 1;
	return b;
}

// A rational's sign lives in its own field, not in the digits mstr() prints, so the
// minus has to be put back here. fmt.c does the same in fmt_expr().
static box_t box_number(struct atom *p, int size)
{
	char buf[CR_MAX_TEXT];
	char nb[CR_MAX_TEXT], db[CR_MAX_TEXT];
	char *s;
	box_t b;

	if (MEQUAL(p->u.q.b, 1)) {
		s = mstr(p->u.q.a);
		snprintf(buf, sizeof buf, "%s", s);
		b = box_text(buf, size);
	} else {
		box_t top, bot;
		s = mstr(p->u.q.a);
		snprintf(nb, sizeof nb, "%s", s);
		s = mstr(p->u.q.b);
		snprintf(db, sizeof db, "%s", s);
		top = box_text(nb, size);
		bot = box_text(db, size);
		b = box_frac(top, bot);
	}
	if (isnegativenumber(p)) {
		box_t parts[2];
		parts[0] = box_text("\xe2\x88\x92", size);
		parts[1] = b;
		return box_join(parts, 2, 1);
	}
	return b;
}

static box_t box_term(struct atom *p, int size, int sign_done);
static box_t box_abs_number(struct atom *p, int size);

// A term whose sign the enclosing sum has already printed. A leading negative factor
// must then lose its own minus: -2100 x^5 after a '-' drawn by box_add/flow_add is
// "- -2100 x^5" if box_number prints the sign again.
static int leading_neg(struct atom *f)
{
	if (isrational(f))
		return isnegativenumber(f);
	if (isdouble(f))
		return f->u.d < 0;
	return 0;
}

// True when p contains a division (a rational with a denominator, or a negative power).
static int has_div(struct atom *p)
{
	if (isrational(p))
		return !MEQUAL(p->u.q.b, 1);
	if (iscons(p)) {
		struct atom *q = p;
		if (car(p) == symbol(POWER) && isnum(caddr(p)) && isnegativenumber(caddr(p)))
			return 1;
		while (iscons(q)) {
			if (has_div(car(q)))
				return 1;
			q = cdr(q);
		}
	}
	return 0;
}

static box_t box_inline(struct atom *p, int size, int sign_done);

// a / b on one line. Used for a division that sits INSIDE another fraction: stacking
// it too would double the block height, which is exactly what makes the upstream
// layout feel bulky.
static box_t box_flat_div(struct atom *p, int size, int sign_done)
{
	struct atom *q = cdr(p);
	box_t num[CR_MAX_PIECES], den[CR_MAX_PIECES];
	box_t nb, db, parts[3];
	int nn = 0, nd = 0;

	// Two passes, for the same reason as box_quotient: each box owns the arena range
	// it produced, so building both sides alternately would make the ranges overlap.
	while (iscons(q) && nn < CR_MAX_PIECES) {
		struct atom *f = car(q);
		int is_den = iscons(f) && car(f) == symbol(POWER) && isnum(caddr(f)) &&
		             isnegativenumber(caddr(f));
		if (!is_den && !(nn == 0 && isminusone(f))) {
			if (nn == 0 && sign_done && leading_neg(f))
				num[nn++] = box_abs_number(f, size);
			else
				num[nn++] = box_atom(f, size, 2);
		}
		q = cdr(q);
	}
	q = cdr(p);
	while (iscons(q) && nd < CR_MAX_PIECES) {
		struct atom *f = car(q);
		if (iscons(f) && car(f) == symbol(POWER) && isnum(caddr(f)) && isnegativenumber(caddr(f))) {
			struct atom *base = cadr(f);
			struct atom *ex = caddr(f);
			if (isminusone(ex))
				den[nd++] = box_atom(base, size, 3);
			else
				den[nd++] = box_pow_abs(base, ex, size);
		}
		q = cdr(q);
	}
	if (nn == 0)
		num[nn++] = box_text("1", size);
	if (nd == 0)
		den[nd++] = box_text("1", size);
	nb = box_join(num, nn, CR_FACTOR_GAP);
	db = box_join(den, nd, CR_FACTOR_GAP);
	// a compound side needs brackets, otherwise a + b/c reads as (a + b)/c
	if (nn > 1)
		nb = box_group(nb, 0);
	if (nd > 1)
		db = box_group(db, 0);
	parts[0] = nb;
	parts[1] = box_text("/", size);
	parts[2] = db;
	return box_join(parts, 3, 2);
}

// A bare negative number whose sign the enclosing sum already printed. Printing it
// through box_term would draw the minus twice ("- -0.63"). Also keeps the 6
// significant digits the engine's own formatter uses.
static box_t box_abs_number(struct atom *p, int size)
{
	char buf[CR_MAX_TEXT];
	char nb[CR_MAX_TEXT], db[CR_MAX_TEXT];
	char *s;

	if (isdouble(p)) {
		double d = p->u.d < 0 ? -p->u.d : p->u.d;
		snprintf(buf, sizeof buf, "%.6g", d);
		return box_text(buf, size);
	}
	s = mstr(p->u.q.a);
	snprintf(nb, sizeof nb, "%s", s[0] == '-' ? s + 1 : s);
	if (MEQUAL(p->u.q.b, 1))
		return box_text(nb, size);
	s = mstr(p->u.q.b);
	snprintf(db, sizeof db, "%s", s[0] == '-' ? s + 1 : s);
	return box_frac(box_text(nb, size), box_text(db, size));
}

// The term box for a sum member; used AFTER the sign box has been pushed so the op
// array stays in layout order.
static box_t box_signed_term(struct atom *t, int size, int neg)
{
	if (neg && (isrational(t) || isdouble(t)))
		return box_abs_number(t, size);
	return box_term(t, size, neg);
}

// A product with no negative powers: factors separated by a thin gap.
static box_t box_product(struct atom *p, int size, int sign_done)
{
	struct atom *q = cdr(p);
	box_t part[CR_MAX_PIECES];
	int n = 0;

	if (iscons(q) && isminusone(car(q)))
		q = cdr(q); // the sign belongs to the enclosing sum
	while (iscons(q) && n < CR_MAX_PIECES) {
		struct atom *f = car(q);
		if (n == 0 && sign_done && leading_neg(f))
			part[n++] = box_abs_number(f, size);
		else
			part[n++] = box_atom(f, size, 2);
		q = cdr(q);
	}
	return box_join(part, n, CR_FACTOR_GAP);
}

// Numerator over denominator, for a product that carries negative powers.
static box_t box_quotient(struct atom *p, int size, int sign_done)
{
	struct atom *q = cdr(p);
	box_t num[CR_MAX_PIECES], den[CR_MAX_PIECES];
	int nn = 0, nd = 0;
	box_t nb, db;

	// Two passes: a box owns the arena range [first, s_n) at the moment it is built,
	// so building numerator and denominator alternately would make each box swallow
	// the other's ops and they would be shifted twice. Numerator first, then
	// denominator, keeps every range contiguous.
	while (iscons(q) && nn < CR_MAX_PIECES) {
		struct atom *f = car(q);
		int is_den = iscons(f) && car(f) == symbol(POWER) && isnum(caddr(f)) &&
		             isnegativenumber(caddr(f));
		if (!is_den && !(nn == 0 && isminusone(f))) {
			if (nn == 0 && sign_done && leading_neg(f))
				num[nn++] = box_abs_number(f, size);
			else
				num[nn++] = has_div(f) ? box_inline(f, size, 0) : box_atom(f, size, 2);
		}
		q = cdr(q);
	}
	q = cdr(p);
	while (iscons(q) && nd < CR_MAX_PIECES) {
		struct atom *f = car(q);
		if (iscons(f) && car(f) == symbol(POWER) && isnum(caddr(f)) && isnegativenumber(caddr(f))) {
			struct atom *base = cadr(f);
			struct atom *exp = caddr(f);
			if (isminusone(exp))
				den[nd++] = has_div(base) ? box_inline(base, size, 0) : box_atom(base, size, 3);
			else
				den[nd++] = box_pow_abs(base, exp, size);
		}
		q = cdr(q);
	}
	if (nn == 0)
		num[nn++] = box_text("1", size);
	if (nd == 0)
		den[nd++] = box_text("1", size);
	nb = box_join(num, nn, CR_FACTOR_GAP);
	db = box_join(den, nd, CR_FACTOR_GAP);
	return box_frac(nb, db);
}

// Anything that must stay on one line inside a stacked fraction: sums are joined with
// their signs, a division becomes a/b, everything else is an ordinary box.
static box_t box_inline(struct atom *p, int size, int sign_done)
{
	if (iscons(p) && car(p) == symbol(ADD)) {
		struct atom *q = cdr(p);
		box_t part[CR_MAX_PIECES];
		int n = 0, first = 1;

		while (iscons(q) && n + 2 < CR_MAX_PIECES) {
			struct atom *t = car(q);
			int neg = isnegativeterm(t);
			box_t term = box_inline(t, size, neg);
			if (first)
				part[n++] = neg ? box_join((box_t[]) {box_text("\xe2\x88\x92", size), term}, 2, 0) : term;
			else {
				part[n++] = box_text(neg ? "\xe2\x88\x92" : "+", size);
				part[n++] = term;
			}
			first = 0;
			q = cdr(q);
		}
		return box_join(part, n, CR_SIGN_GAP);
	}
	if (iscons(p) && car(p) == symbol(MULTIPLY) && mul_has_denominator(p))
		return box_flat_div(p, size, sign_done);
	if (iscons(p) && car(p) == symbol(POWER) && isnum(caddr(p)) && isnegativenumber(caddr(p))) {
		// x^-1 inside a fraction: write 1/x rather than a reciprocal stack
		box_t top = box_text("1", size);
		box_t parts[3];
		parts[0] = top;
		parts[1] = box_text("/", size);
		parts[2] = box_atom(cadr(p), size, 3);
		return box_join(parts, 3, 2);
	}
	return box_atom(p, size, 2);
}

static box_t box_add(struct atom *p, int size)
{
	struct atom *q = cdr(p);
	box_t part[CR_MAX_PIECES];
	int n = 0, first = 1;

	while (iscons(q) && n + 2 < CR_MAX_PIECES) {
		struct atom *t = car(q);
		int neg = isnegativeterm(t);
		box_t term = box_signed_term(t, size, neg);
		if (first) {
			// A leading unary minus belongs to its term: no operator gap, or the
			// radicand reads as "&#8730; - x" instead of "&#8730; -x".
			part[n++] = neg ? box_join((box_t[]) {box_text("\xe2\x88\x92", size), term}, 2, 0) : term;
		} else {
			part[n++] = box_text(neg ? "\xe2\x88\x92" : "+", size);
			part[n++] = term;
		}
		first = 0;
		q = cdr(q);
	}
	return box_join(part, n, CR_SIGN_GAP);
}

static box_t box_call(struct atom *p, int size)
{
	struct atom *q = cdr(p);
	struct atom *car_sym = car(p);
	box_t part[CR_MAX_PIECES];
	int n = 0;
	char name[CR_MAX_TEXT];

	if (car_sym == symbol(FACTORIAL))
		return box_join((box_t[]) {box_atom(cadr(p), size, 3), box_text("!", size)}, 2, 0);
	if (car_sym == symbol(SETQ) || car_sym == symbol(TESTEQ))
		return box_join((box_t[]) {box_atom(cadr(p), size, 1), box_text(" = ", size), box_atom(caddr(p), size, 1)}, 3, 0);
	if (car_sym == symbol(INDEX)) {
		box_t base = box_atom(cadr(p), size, 4);
		box_t inner[CR_MAX_PIECES];
		int ni = 0;
		q = cddr(p);
		while (iscons(q) && ni < CR_MAX_PIECES) {
			inner[ni++] = box_atom(car(q), size, 0);
			q = cdr(q);
		}
		return box_join((box_t[]) {base, box_group(box_join(inner, ni, CR_SIGN_GAP), 1)}, 2, 0);
	}

	if (issymbol(car_sym))
		sym_text(car_sym->u.usym.name, name, sizeof name);
	else
		snprintf(name, sizeof name, "f");
	if (car_sym == symbol(DERIVATIVE))
		snprintf(name, sizeof name, "d");

	part[n++] = box_text(name, size);
	{
		box_t args[CR_MAX_PIECES];
		int na = 0, tall = 0;
		while (iscons(q) && na < CR_MAX_PIECES) {
			args[na] = box_atom(car(q), size, 0);
			tall |= (args[na].asc + args[na].desc) > (CR_BODY_ASC + CR_BODY_DESC + 1);
			na++;
			q = cdr(q);
		}
		{
			box_t joined = box_join(args, na, CR_SIGN_GAP + 2);
			if (tall)
				part[n++] = box_group(joined, 0);
			else
				part[n++] = box_join((box_t[]) {box_text("(", size), joined, box_text(")", size)}, 3, 0);
		}
	}
	return box_join(part, n, 0);
}

static box_t box_tensor(struct atom *p, int size)
{
	struct tensor *t = p->u.tensor;
	box_t cell[CR_MAX_GRID][CR_MAX_GRID];
	int colw[CR_MAX_GRID], rowh[CR_MAX_GRID], rowasc[CR_MAX_GRID];
	int rows, cols, i, j, total_w = 0, total_h = 0, x, y, first;

	// A 1-D tensor is a column vector (nroots, eigenval, ...), a 2-D one a matrix.
	if (t->ndim == 1) {
		rows = t->dim[0];
		cols = 1;
	} else if (t->ndim == 2) {
		rows = t->dim[0];
		cols = t->dim[1];
	} else {
		return box_text("matrix", size);
	}
	if (rows <= 0 || cols <= 0 || rows > CR_MAX_GRID || cols > CR_MAX_GRID)
		return box_text("matrix", size);
	first = s_n;

	for (i = 0; i < rows; i++) {
		int ma = 0, md = 0;
		for (j = 0; j < cols; j++) {
			cell[i][j] = box_atom(t->elem[i * cols + j], size, 0);
			ma = imax(ma, cell[i][j].asc);
			md = imax(md, cell[i][j].desc);
		}
		rowasc[i] = ma;
		rowh[i] = ma + md + 2;
	}
	for (j = 0; j < cols; j++) {
		int mw = 0;
		for (i = 0; i < rows; i++)
			mw = imax(mw, cell[i][j].w);
		colw[j] = mw + 8;
		total_w += colw[j];
	}
	for (i = 0; i < rows; i++)
		total_h += rowh[i];

	// Cells hang from their top edge, so start the grid half a height above the
	// baseline and the whole box stays centred on it.
	x = CR_BRACK_W + 3;
	for (j = 0; j < cols; j++) {
		y = -total_h / 2;
		for (i = 0; i < rows; i++) {
			// Cells share one baseline per row, so a tall fraction does not ride up.
			box_shift(cell[i][j], x + (colw[j] - cell[i][j].w) / 2, y + rowasc[i] + 1);
			y += rowh[i];
		}
		x += colw[j];
	}

	op_push(CR_OP_BRACK_L, 0, -total_h / 2 - 1, CR_BRACK_W, total_h + 2, 0, 0);
	op_push(CR_OP_BRACK_R, total_w + CR_BRACK_W + 3, -total_h / 2 - 1, CR_BRACK_W, total_h + 2, 0, 0);

	{
		box_t b;
		b.first = first;
		b.count = s_n - first;
		b.w = total_w + 2 * CR_BRACK_W + 6;
		b.asc = total_h / 2 + 2;
		b.desc = total_h - total_h / 2 + 2;
		return b;
	}
}

static box_t box_atom(struct atom *p, int size, int ctx)
{
	box_t b;
	int parens = 0;
	char buf[CR_MAX_TEXT];

	if (iscons(p) && car(p) == symbol(POWER) && isimaginaryunit(p)) {
		// sqrt(-1) is the imaginary unit; fmt.c prints it as "i" and so do we.
		return box_text("i", size);
	}

	if (isrational(p)) {
		b = box_number(p, size);
		if (isnegativenumber(p) && ctx >= 3)
			parens = 1;
	} else if (isdouble(p)) {
		snprintf(buf, sizeof buf, "%.6g", p->u.d);
		b = box_text(buf, size);
		if (p->u.d < 0 && ctx >= 3)
			parens = 1;
	} else if (issymbol(p)) {
		leaf_text(p, buf, sizeof buf);
		b = box_text(buf, size);
	} else if (isstr(p)) {
		leaf_text(p, buf, sizeof buf);
		b = box_text(buf, size);
	} else if (istensor(p)) {
		b = box_tensor(p, size);
	} else if (iscons(p)) {
		struct atom *car_sym = car(p);
		if (car_sym == symbol(ADD)) {
			b = box_add(p, size);
			if (ctx >= 1)
				parens = 1;
		} else if (car_sym == symbol(MULTIPLY)) {
			b = mul_has_denominator(p) ? box_quotient(p, size, 0) : box_product(p, size, 0);
			if (ctx >= 2 && !mul_has_denominator(p))
				parens = 1;
		} else if (car_sym == symbol(POWER)) {
			struct atom *ex = caddr(p);
			int root = 0;
			if (isrational(ex) && MEQUAL(ex->u.q.a, 1)) {
				if (MEQUAL(ex->u.q.b, 2))
					root = 2;
				else if (MEQUAL(ex->u.q.b, 3))
					root = 3;
				else if (MEQUAL(ex->u.q.b, 4))
					root = 4;
				else if (MEQUAL(ex->u.q.b, 5))
					root = 5;
			}
			if (root) {
				b = box_radical(box_atom(cadr(p), size, 0), root, size);
			} else if (isnum(ex) && isnegativenumber(ex)) {
				// x^-n is a reciprocal: draw 1 over x^n instead of a superscript minus
				// (HP Prime never shows negative exponents in its result view).
				struct atom *base_atom = cadr(p);
				box_t base = has_div(base_atom) ? box_inline(base_atom, size, 0)
				                                : box_atom(base_atom, size, 3);
				box_t top = box_text("1", size);
				box_t bot;
				if (isminusone(ex))
					bot = base;
				else {
					char eb[64];
					struct atom *absx;
					absx = ex;
					(void) absx;
					if (leaf_text(ex, eb, sizeof eb)) {
						char *minus = strchr(eb, '-');
						if (minus)
							memmove(minus, minus + 1, strlen(minus));
						bot = box_pow(base, box_text(eb, CR_SMALL));
					} else {
						bot = base;
					}
				}
				b = box_frac(top, bot);
			} else {
				box_t base = box_atom(cadr(p), size, 3);
				box_t exp = box_atom(caddr(p), CR_SMALL, 0);
				b = box_pow(base, exp);
			}
			if (ctx >= 3)
				parens = 1;
		} else {
			b = box_call(p, size);
		}
	} else {
		b = box_text("?", size);
	}
	if (parens)
		b = box_group(b, 0);
	return b;
}

static box_t box_term(struct atom *p, int size, int sign_done)
{
	if (iscons(p) && car(p) == symbol(MULTIPLY))
		return mul_has_denominator(p) ? box_quotient(p, size, sign_done) : box_product(p, size, sign_done);
	return box_atom(p, size, 2);
}

// --- flow: a sequence of placed boxes with break opportunities ---------------

static int flow_push(item_t *it, int n, int max, box_t b, int brk, int gap)
{
	if (n >= max)
		return n;
	it[n].box = b;
	it[n].brk = (uint8_t) brk;
	it[n].gap = (uint8_t) gap;
	return n + 1;
}

static int flow_expr(struct atom *p, int size, int max_w, item_t *it, int n, int max);

static int flow_add(struct atom *p, int size, int max_w, item_t *it, int n, int max)
{
	struct atom *q = cdr(p);
	int first = 1;

	while (iscons(q) && n < max) {
		struct atom *t = car(q);
		int neg = isnegativeterm(t);
		if (!first) {
			n = flow_push(it, n, max, box_text(neg ? "\xe2\x88\x92" : "+", size), 1, CR_SIGN_GAP);
			n = flow_push(it, n, max, box_signed_term(t, size, neg), 0, CR_SIGN_GAP);
		} else {
			if (neg)
				n = flow_push(it, n, max, box_text("\xe2\x88\x92", size), 0, 0);
			n = flow_push(it, n, max, box_signed_term(t, size, neg), 0, 0);
		}
		first = 0;
		q = cdr(q);
	}
	return n;
}

// f(a, b) as name, "(", the argument items, ")" so the argument list may wrap.
static int flow_call(struct atom *p, int size, int max_w, item_t *it, int n, int max)
{
	struct atom *q = cdr(p);
	struct atom *car_sym = car(p);
	char name[CR_MAX_TEXT];
	int firstarg = 1;

	if (issymbol(car_sym))
		sym_text(car_sym->u.usym.name, name, sizeof name);
	else
		snprintf(name, sizeof name, "f");
	if (car_sym == symbol(DERIVATIVE))
		snprintf(name, sizeof name, "d");

	n = flow_push(it, n, max, box_text(name, size), 0, 0);
	n = flow_push(it, n, max, box_text("(", size), 0, 0);
	while (iscons(q) && n < max) {
		if (!firstarg)
			n = flow_push(it, n, max, box_text(",", size), 0, CR_SIGN_GAP + 2);
		n = flow_expr(car(q), size, max_w, it, n, max);
		firstarg = 0;
		q = cdr(q);
	}
	n = flow_push(it, n, max, box_text(")", size), 1, 0);
	return n;
}

static int flow_expr(struct atom *p, int size, int max_w, item_t *it, int n, int max)
{
	char buf[CR_MAX_TEXT];
	uint16_t cp[CR_MAX_TEXT];
	int len, per;

	if (iscons(p)) {
		struct atom *h = car(p);
		if (h == symbol(ADD))
			return flow_add(p, size, max_w, it, n, max);
		if (h != symbol(MULTIPLY) && h != symbol(POWER) && h != symbol(FACTORIAL) &&
		    h != symbol(SETQ) && h != symbol(TESTEQ) && h != symbol(INDEX))
			return flow_call(p, size, max_w, it, n, max);
	}

	// A single over-long number or string: break it by whole cells. Build the box
	// once - a probe copy would linger in the arena and be drawn again.
	if (isrational(p) || isdouble(p) || isstr(p)) {
		box_t whole = box_atom(p, size, 0);
		if (whole.w > max_w) {
			leaf_text(p, buf, sizeof buf);
			len = u8_decode(buf, cp, CR_MAX_TEXT);
			per = max_w / (cr_cell(size) > 0 ? cr_cell(size) : 1);
			if (per < 1)
				per = 1;
			for (int i = 0; i < len && n < max; i += per)
				n = flow_push(it, n, max, box_text_cp(cp + i, imin(per, len - i), size), i > 0, 0);
			return n;
		}
		return flow_push(it, n, max, whole, 0, 0);
	}
	return flow_push(it, n, max, box_atom(p, size, 0), 0, 0);
}

static void line_clear(line_t *ln)
{
	ln->n = 0;
	ln->w = 0;
	ln->asc = 0;
	ln->desc = 0;
}

static void line_add(line_t *ln, box_t b, int x)
{
	if (ln->n < CR_MAX_PIECES) {
		ln->p[ln->n].box = b;
		ln->p[ln->n].x = x;
		ln->n++;
	}
	ln->w = imax(ln->w, x + b.w);
	ln->asc = imax(ln->asc, b.asc);
	ln->desc = imax(ln->desc, b.desc);
}

static void flow_lines(item_t *it, int n, int max_w, line_t *lines, int maxl, int *nl)
{
	line_t cur;
	int i, x = 0;

	line_clear(&cur);
	for (i = 0; i < n && *nl < maxl; i++) {
		int gap = (x > 0) ? it[i].gap : 0;
		int need = it[i].box.w;
		// A sign may only be put on the line together with the term it introduces.
		if (it[i].brk && i + 1 < n && !it[i + 1].brk)
			need += it[i + 1].gap + it[i + 1].box.w;
		if (it[i].brk && x > 0 && x + gap + need > max_w) {
			lines[(*nl)++] = cur;
			line_clear(&cur);
			x = CR_CONT_INDENT;
			gap = 0;
		}
		line_add(&cur, it[i].box, x + gap);
		x += gap + it[i].box.w;
	}
	if (cur.n && *nl < maxl)
		lines[(*nl)++] = cur;
}

int cas_render(struct atom *p, int max_w, cr_scene *sc, cr_op *ops, int cap)
{
	static item_t items[CR_MAX_ITEMS];
	line_t lines[CR_MAX_LINES];
	int nitems, nl = 0, i, j, y = 0, w = 0;

	if (p == NULL || sc == NULL || ops == NULL || cap < 16 || max_w <= 0)
		return 0;

	s_ops = ops;
	s_cap = cap;
	s_n = 0;
	s_fail = 0;

	nitems = flow_expr(p, CR_BODY, max_w, items, 0, CR_MAX_ITEMS);
	flow_lines(items, nitems, max_w, lines, CR_MAX_LINES, &nl);

	if (s_fail)
		return 0;

	for (i = 0; i < nl; i++) {
		int baseline = y + lines[i].asc;
		for (j = 0; j < lines[i].n; j++)
			box_shift(lines[i].p[j].box, lines[i].p[j].x, baseline);
		if (lines[i].w > w)
			w = lines[i].w;
		y = baseline + lines[i].desc + CR_LINE_LEAD;
	}
	if (nl > 0)
		y -= CR_LINE_LEAD;

	sc->ops = ops;
	sc->n = s_n;
	sc->w = w;
	sc->h = y;
	return 1;
}
