/*
 * cephes_giac.c - glue and constants for the trimmed Netlib Cephes subset.
 *
 * Cephes Math Library Release 2.8: June, 2000
 * Copyright 1984, 1985, 1987, 1989, 1992, 2000 by Stephen L. Moshier.
 * The Netlib readme permits free use without support or warranty; the
 * original copyright notices in the included C files are retained.
 *
 * Only the real double-precision Airy Ai/Bi and integer-order Bessel
 * J/Y/I/K entry points are compiled.  No third-party library is linked.
 */
#include <math.h>
#undef INFINITY
#undef NAN
#include "mconf.h"

double MACHEP = 1.11022302462515654042E-16;
double MAXLOG = 7.09782712893383996732E2;
double MINLOG = -7.451332191019412076235E2;
double MAXNUM = 1.79769313486231570815E308;
double PI = 3.14159265358979323846;
double PIO2 = 1.57079632679489661923;
double PIO4 = 7.85398163397448309616E-1;
double SQRT2 = 1.41421356237309504880;
double SQRTH = 7.07106781186547524401E-1;
double LOG2E = 1.4426950408889634073599;
double SQ2OPI = 7.9788456080286535587989E-1;
double LOGE2 = 6.93147180559945309417E-1;
double LOGSQ2 = 3.46573590279972654709E-1;
double THPIO4 = 2.35619449019234492885;
double TWOOPI = 6.36619772367581343075535E-1;
double INFINITY = __builtin_inf();
double NAN = __builtin_nan("");
double NEGZERO = -0.0;
int merror = 0;

/* Cephes's old source declares isfinite() as a plain function. */
#undef isfinite
int isfinite(double x) { return __builtin_isfinite(x); }

/* Keep the firmware quiet: Cephes's stock mtherr() prints to stdout. */
int mtherr(char *name, int code) { (void)name; merror = code; return 0; }

extern int airy(double, double *, double *, double *, double *);
extern double jn(int, double);
extern double jv(double, double);
extern double yn(int, double);
extern double iv(double, double);
extern double k0(double);
extern double k1(double);
extern double kn(int, double);

double cephes_giac_airy_ai(double x) {
    double ai, aip, bi, bip;
    cephes_airy(x, &ai, &aip, &bi, &bip);
    return ai;
}
double cephes_giac_airy_bi(double x) {
    double ai, aip, bi, bip;
    cephes_airy(x, &ai, &aip, &bi, &bip);
    return bi;
}
double cephes_giac_bessel_j(int n, double x) {
    int m = n < 0 ? -n : n;
    double sign = ((n < 0 && (m & 1)) || (x < 0.0 && (m & 1))) ? -1.0 : 1.0;
    return sign * cephes_jv((double)m, fabs(x));
}
double cephes_giac_bessel_y(int n, double x) {
    int m = n < 0 ? -n : n;
    double sign = (n < 0 && (m & 1)) ? -1.0 : 1.0;
    return sign * cephes_yn(m, x);
}
double cephes_giac_bessel_i(int n, double x) {
    int m = n < 0 ? -n : n;
    double sign = (x < 0.0 && (m & 1)) ? -1.0 : 1.0;
    return sign * cephes_iv((double)m, fabs(x));
}
double cephes_giac_bessel_k(int n, double x) {
    int m = n < 0 ? -n : n;
    if (m <= 31)
        return cephes_kn(m, x);
    if (!(x > 0.0))
        return cephes_kn(m, x);
    /* Cephes kn() rejects orders above MAXFAC=31.  Upward recurrence
       K_{m+1}(x)=K_{m-1}(x)+(2m/x)K_m(x) is stable for positive x. */
    double km = cephes_k0(x), kk = cephes_k1(x);
    for (int i = 1; i < m; ++i) {
        double kn = km + (2.0 * i / x) * kk;
        km = kk;
        kk = kn;
        if (!isfinite(kk))
            return kk;
    }
    return kk;
}

/* Real-order (non-integer included) Bessel functions.  For non-integer
   order the real branch is defined for positive x; negative x would require
   the complex principal branch and returns NaN here instead of a wrong real. */
static int cephes_nu_integer(double nu, int *n) {
    double r = round(nu);
    if (fabs(nu - r) < 1.0e-11 && fabs(r) < 1000000.0) { *n = (int)r; return 1; }
    return 0;
}
double cephes_giac_bessel_j_nu(double nu, double x) {
    int n;
    if (cephes_nu_integer(nu, &n)) return cephes_giac_bessel_j(n, x);
    if (x < 0.0) return NAN;
    return cephes_jv(nu, x);
}
double cephes_giac_bessel_y_nu(double nu, double x) {
    int n;
    if (cephes_nu_integer(nu, &n)) return cephes_giac_bessel_y(n, x);
    if (x <= 0.0) return NAN;
    double st = sin(PI * nu), ct = cos(PI * nu);
    if (fabs(st) < 1.0e-12) return cephes_giac_bessel_y((int)round(nu), x);
    return (cephes_jv(nu, x) * ct - cephes_jv(-nu, x)) / st;
}
static double cephes_kg_integrand(double nu, double x, double t) {
    /* 0.5*(exp(-x cosh t + nu t) + exp(-x cosh t - nu t)): avoids overflow of cosh(nu t). */
    double base = -x * cosh(t);
    return 0.5 * (exp(base + nu * t) + exp(base - nu * t));
}
static double cephes_kg_simpson(double nu, double x, double a, double b, double fa, double fm, double fb, double whole, double eps, int depth) {
    double m = 0.5 * (a + b), lm = 0.5 * (a + m), rm = 0.5 * (m + b);
    double flm = cephes_kg_integrand(nu, x, lm), frm = cephes_kg_integrand(nu, x, rm);
    double left = (m - a) / 6.0 * (fa + 4.0 * flm + fm);
    double right = (b - m) / 6.0 * (fm + 4.0 * frm + fb);
    double sum = left + right;
    if (depth <= 0 || fabs(sum - whole) <= 15.0 * eps)
        return sum + (sum - whole) / 15.0;
    return cephes_kg_simpson(nu, x, a, m, fa, flm, fm, left, eps * 0.5, depth - 1)
         + cephes_kg_simpson(nu, x, m, b, fm, frm, fb, right, eps * 0.5, depth - 1);
}
static double cephes_kg_quad(double nu, double x) {
    /* K_nu(x) = integral_0^inf exp(-x cosh t) cosh(nu t) dt, x>0. */
    double T = 1.0;
    while (T < 24.0 && x * cosh(T) < 50.0 + fabs(nu) * T) T += 0.5;
    double fa = cephes_kg_integrand(nu, x, 0.0), fb = cephes_kg_integrand(nu, x, T);
    double fm = cephes_kg_integrand(nu, x, 0.5 * T);
    double whole = T / 6.0 * (fa + 4.0 * fm + fb);
    double scale = fabs(whole) + 1.0e-300;
    return cephes_kg_simpson(nu, x, 0.0, T, fa, fm, fb, whole, scale * 2.0e-13, 22);
}
double cephes_giac_bessel_i_nu(double nu, double x) {
    int n;
    if (cephes_nu_integer(nu, &n)) return cephes_giac_bessel_i(n, x);
    if (x < 0.0) return NAN;
    if (nu < 0.0) {
        /* I_{-mu}(x) = I_mu(x) + (2/pi) sin(pi mu) K_mu(x), mu>0.
           Avoids Cephes iv()'s hypergeometric singularities at negative orders. */
        double mu = -nu;
        return cephes_iv(mu, x) + (2.0 / PI) * sin(PI * mu) * cephes_kg_quad(mu, x);
    }
    return cephes_iv(nu, x);
}
double cephes_giac_bessel_k_nu(double nu, double x) {
    int n;
    if (cephes_nu_integer(nu, &n)) return cephes_giac_bessel_k(n, x);
    if (x <= 0.0) return NAN;
    return cephes_kg_quad(fabs(nu), x);
}

/* ---- Cephes misc: Fresnel, Si/Ci, Shi/Chi, Ei, En, Dawson, polylog ---- */
extern int fresnl(double, double *, double *);
extern int sici(double, double *, double *);
extern int shichi(double, double *, double *);
extern double dawsn(double);
extern double ei(double);
extern double expn(int, double);
extern double polylog(int, double);
extern double spence(double);
extern double powi(double, int);

/* polylog() calls powi(); this is the small integer-power helper from Cephes. */
double powi(double x, int n) {
    double y = 1.0;
    if (n < 0) {
        x = 1.0 / x;
        n = -n;
    }
    while (n > 0) {
        if (n & 1)
            y *= x;
        x *= x;
        n >>= 1;
    }
    return y;
}

double cephes_giac_fresnel_s(double x) {
    double s, c;
    cephes_fresnl(x, &s, &c);
    return s;
}
double cephes_giac_fresnel_c(double x) {
    double s, c;
    cephes_fresnl(x, &s, &c);
    return c;
}
double cephes_giac_si(double x) {
    double si, ci;
    cephes_sici(x, &si, &ci);
    return si;
}
double cephes_giac_ci(double x) {
    double si, ci;
    cephes_sici(x, &si, &ci);
    return ci;
}
double cephes_giac_shi(double x) {
    double shi, chi;
    cephes_shichi(x, &shi, &chi);
    return shi;
}
double cephes_giac_chi(double x) {
    double shi, chi;
    cephes_shichi(x, &shi, &chi);
    return chi;
}
double cephes_giac_dawson(double x) { return cephes_dawsn(x); }
double cephes_giac_ei(double x) { return cephes_ei(x); }
double cephes_giac_expn(int n, double x) { return cephes_expn(n, x); }
double cephes_giac_polylog(int n, double x) { return cephes_polylog(n, x); }
double cephes_giac_spence(double x) { return cephes_spence(x); }

/* ---- Cephes ellf: complete/incomplete elliptic integrals, Jacobi ---- */
extern double ellpk(double);
extern double ellpe(double);
extern double ellik(double, double);
extern double ellie(double, double);
extern int ellpj(double, double, double *, double *, double *, double *);

/* Public wrappers use the standard parameter m (not Cephes's m1=1-m). */
double cephes_giac_ellpk_m(double m) { return cephes_ellpk(1.0 - m); }
double cephes_giac_ellpe_m(double m) { return cephes_ellpe(1.0 - m); }
double cephes_giac_ellik(double phi, double m) { return cephes_ellik(phi, m); }
double cephes_giac_ellie(double phi, double m) { return cephes_ellie(phi, m); }
int cephes_giac_ellpj(double u, double m, double *sn, double *cn,
                      double *dn, double *am) {
    return cephes_ellpj(u, m, sn, cn, dn, am);
}
