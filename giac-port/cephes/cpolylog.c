/* cpolylog.c - integer-order complex polylogarithm.
 *
 * Adapted for the giac/ESP32 port from Cephes c9x-complex/cpolylog.c
 * (Cephes Math Library Release 2.8, Copyright 1999 by Stephen L. Moshier).
 * Netlib Cephes permits free use without warranty; this notice is retained.
 * The original C99 complex arithmetic is expressed with a tiny local struct
 * so the ESP32 C library needs only real libm/hypot/log/atan2.
 */
#include <math.h>
#include "mconf.h"

extern double MACHEP;
extern double powi(double, int);
extern double fac(int);
extern double zetac(double);

typedef struct { double re, im; } cpz;

static cpz cp_make(double re, double im) { cpz z; z.re = re; z.im = im; return z; }
static cpz cp_add(cpz a, cpz b) { return cp_make(a.re + b.re, a.im + b.im); }
static cpz cp_sub(cpz a, cpz b) { return cp_make(a.re - b.re, a.im - b.im); }
static cpz cp_neg(cpz a) { return cp_make(-a.re, -a.im); }
static cpz cp_mul(cpz a, cpz b) {
    return cp_make(a.re * b.re - a.im * b.im, a.re * b.im + a.im * b.re);
}
static cpz cp_mulr(cpz a, double s) { return cp_make(a.re * s, a.im * s); }
static cpz cp_divr(cpz a, double s) { return cp_make(a.re / s, a.im / s); }
static cpz cp_div(cpz a, cpz b) {
    double d = b.re * b.re + b.im * b.im;
    return cp_make((a.re * b.re + a.im * b.im) / d,
                   (a.im * b.re - a.re * b.im) / d);
}
static cpz cp_log(cpz a) {
    return cp_make(log(hypot(a.re, a.im)), atan2(a.im, a.re));
}
static cpz cp_pow_int(cpz a, int n) {
    cpz r = cp_make(1.0, 0.0);
    if (n < 0) { a = cp_div(cp_make(1.0, 0.0), a); n = -n; }
    while (n > 0) {
        if (n & 1) r = cp_mul(r, a);
        a = cp_mul(a, a);
        n >>= 1;
    }
    return r;
}

static cpz cpolylog_c(int n, cpz x);

/* Inversion formula for |Re z|+|Im z| > 3. */
static cpz invformula(int n, cpz x) {
    cpz m1 = cp_make(-1.0, 0.0), w, s, p, q;
    int r, j;
    w = cp_log(cp_neg(x));
    s = cp_make(0.0, 0.0);
    for (r = 1; r <= n / 2; ++r) {
        j = 2 * r;
        p = cpolylog_c(j, m1);
        j = n - j;
        if (j == 0) { s = cp_add(s, p); break; }
        q = cp_pow_int(w, j);
        q = cp_mulr(q, p.re / fac(j));
        s = cp_add(s, q);
    }
    s = cp_mulr(s, 2.0);
    q = cpolylog_c(n, cp_div(cp_make(1.0, 0.0), x));
    if (n & 1) q = cp_neg(q);
    s = cp_sub(s, q);
    s = cp_sub(s, cp_divr(cp_pow_int(w, n), fac(n)));
    return s;
}

static cpz cpolylog_c(int n, cpz x) {
    cpz h, k, p, s, u, z;
    double ah, as;
    int i, j;

    if (n == -1) {
        p = cp_sub(cp_make(1.0, 0.0), x);
        u = cp_div(x, p);
        s = cp_add(cp_mul(u, u), u);
        return s;
    }
    if (n == 0) {
        return cp_div(x, cp_sub(cp_make(1.0, 0.0), x));
    }
    if (n == 1) {
        s = cp_log(cp_sub(cp_make(1.0, 0.0), x));
        return cp_neg(s);
    }

    /* Argument +1: Li_n(1) = zeta(n). */
    if (x.re == 1.0 && x.im == 0.0 && n > 1) {
        return cp_make(zetac((double)n) + 1.0, 0.0);
    }
    /* Argument -1: Li_n(-1) = -(1 - 2^(1-n)) Li_n(1). */
    if (x.re == -1.0 && x.im == 0.0 && n > 1) {
        s = cp_make(zetac((double)n) + 1.0, 0.0);
        return cp_mulr(s, powi(2.0, 1 - n) - 1.0);
    }

    /* Use inversion formula for large |x|. */
    ah = fabs(x.re) + fabs(x.im);
    if (ah > 3.0)
        return invformula(n, x);
    if (ah < 0.75)
        goto pseries;

    /* Expansion in powers of log(x), useful near x = 1. */
    z = cp_log(x);
    h = cp_neg(cp_log(cp_neg(z)));
    for (i = 1; i < n; ++i)
        h.re += 1.0 / (double)i;
    p = cp_make(1.0, 0.0);
    s = cp_make(zetac((double)n) + 1.0, 0.0);
    for (j = 1; j <= n + 1; ++j) {
        p = cp_divr(cp_mul(p, z), (double)j);
        if (j == n - 1)
            s = cp_add(s, cp_mul(h, p));
        else
            s = cp_add(s, cp_mulr(p, zetac((double)(n - j)) + 1.0));
    }
    j = n + 3;
    z = cp_mul(z, z);
    for (;;) {
        p = cp_divr(cp_mul(p, z), (double)((j - 1) * j));
        h = cp_mulr(p, zetac((double)(n - j)) + 1.0);
        s = cp_add(s, h);
        ah = fabs(h.re) + fabs(h.im);
        as = fabs(s.re) + fabs(s.im);
        if (ah / as < MACHEP)
            break;
        j += 2;
    }
    return s;

pseries:
    s = cp_make(0.0, 0.0);
    ah = fabs(x.re) + fabs(x.im);
    if (ah < 1.0e-6)
        goto smseries;
    p = cp_mul(cp_mul(x, x), x);
    k = cp_make(3.0, 0.0);
    do {
        p = cp_mul(p, x);
        k.re += 1.0;
        h = cp_divr(p, powi(k.re, n));
        s = cp_add(s, h);
        ah = fabs(h.re) + fabs(h.im);
        as = fabs(s.re) + fabs(s.im);
    } while (ah / as > 1.1e-16);

smseries:
    s = cp_add(s, cp_divr(cp_mul(cp_mul(x, x), x), powi(3.0, n)));
    s = cp_add(s, cp_divr(cp_mul(x, x), powi(2.0, n)));
    s = cp_add(s, x);
    return s;
}

void cephes_giac_cpolylog(int n, double xr, double xi, double *yr, double *yi) {
    cpz r = cpolylog_c(n, cp_make(xr, xi));
    *yr = r.re;
    *yi = r.im;
}
