// Real double-precision Cephes misc/ellf wrappers for giac.
//
// The numerical kernels live in giac-port/cephes (trimmed Netlib Cephes 2.8).
// Wrappers validate the real domains supported by those kernels and leave the
// expression symbolic when a complex, high-precision or out-of-domain result
// would be required.
#include "giacPCH.h"
#include "usual.h"
#include "giacintl.h"
#include <cmath>
#include <stdexcept>

extern "C" {
  double cephes_giac_fresnel_s(double);
  double cephes_giac_fresnel_c(double);
  double cephes_giac_si(double);
  double cephes_giac_ci(double);
  double cephes_giac_shi(double);
  double cephes_giac_chi(double);
  double cephes_giac_dawson(double);
  double cephes_giac_ei(double);
  double cephes_giac_expn(int, double);
  double cephes_giac_polylog(int, double);
  double cephes_giac_ellpk_m(double);
  double cephes_giac_ellpe_m(double);
  double cephes_giac_ellik(double, double);
  double cephes_giac_ellie(double, double);
  int cephes_giac_ellpj(double, double, double *, double *, double *, double *);
  void cephes_giac_cpolylog(int, double, double, double *, double *);
}

#ifndef NO_NAMESPACE_GIAC
namespace giac {
#endif

  static bool cephes_double_arg(const gen & x, double & d, GIAC_CONTEXT) {
    gen e = x.evalf(1, contextptr);
    if (e.type == _INT_) {
      d = e.val;
      return true;
    }
    if (e.type == _DOUBLE_) {
      d = e._DOUBLE_val;
      return std::isfinite(d);
    }
    return false;
  }

  static bool cephes_int_arg(const gen & x, int & n, GIAC_CONTEXT) {
    if (x.type == _INT_) {
      n = x.val;
      return true;
    }
    double d;
    if (!cephes_double_arg(x, d, contextptr))
      return false;
    if (d < -2147483648.0 || d > 2147483647.0 || std::floor(d) != d)
      return false;
    n = static_cast<int>(d);
    return true;
  }

  static bool cephes_sequence2(const gen & args, gen & a, gen & b) {
    if (args.type == _VECT && args.subtype == _SEQ__VECT && args._VECTptr
        && args._VECTptr->size() == 2) {
      a = (*args._VECTptr)[0];
      b = (*args._VECTptr)[1];
      return true;
    }
    return false;
  }

  static bool cephes_ok(double r) {
    return std::isfinite(r) && std::fabs(r) < 1.0e300;
  }

  // ---- single-argument Cephes misc functions ----
  static gen cephes_si_eval(const gen & x, GIAC_CONTEXT) {
    double d;
    if (!cephes_double_arg(x, d, contextptr))
      return symbolic(at_Si, x);
    double r = cephes_giac_si(d);
    return cephes_ok(r) ? gen(r) : symbolic(at_Si, x);
  }
  gen _Si(const gen & args, GIAC_CONTEXT) {
    if (args.type == _STRNG && args.subtype == -1) return args;
    return apply(args, cephes_si_eval, contextptr);
  }
  static const char _Si_s [] = "Si";
  static define_unary_function_eval (__Si, &_Si, _Si_s);
  define_unary_function_ptr5( at_Si , alias_at_Si, &__Si, 0, true);

  static gen cephes_ci_eval(const gen & x, GIAC_CONTEXT) {
    double d;
    if (!cephes_double_arg(x, d, contextptr) || d == 0.0)
      return symbolic(at_Ci, x);
    double r = cephes_giac_ci(d);
    return cephes_ok(r) ? gen(r) : symbolic(at_Ci, x);
  }
  gen _Ci(const gen & args, GIAC_CONTEXT) {
    if (args.type == _STRNG && args.subtype == -1) return args;
    return apply(args, cephes_ci_eval, contextptr);
  }
  static const char _Ci_s [] = "Ci";
  static define_unary_function_eval (__Ci, &_Ci, _Ci_s);
  define_unary_function_ptr5( at_Ci , alias_at_Ci, &__Ci, 0, true);

  static gen cephes_ei_eval(const gen & x, GIAC_CONTEXT) {
    double d;
    if (!cephes_double_arg(x, d, contextptr) || d == 0.0)
      return symbolic(at_Ei, x);
    // Cephes ei() only covers x>0; for x<0 use Ei(x)=-E1(-x)=-expn(1,-x).
    double r = d > 0.0 ? cephes_giac_ei(d) : -cephes_giac_expn(1, -d);
    return cephes_ok(r) ? gen(r) : symbolic(at_Ei, x);
  }
  gen _Ei(const gen & args, GIAC_CONTEXT) {
    if (args.type == _STRNG && args.subtype == -1) return args;
    return apply(args, cephes_ei_eval, contextptr);
  }
  static const char _Ei_s [] = "Ei";
  static define_unary_function_eval (__Ei, &_Ei, _Ei_s);
  define_unary_function_ptr5( at_Ei , alias_at_Ei, &__Ei, 0, true);

  static gen cephes_shi_eval(const gen & x, GIAC_CONTEXT) {
    double d;
    if (!cephes_double_arg(x, d, contextptr))
      return symbolic(at_Shi, x);
    double r = cephes_giac_shi(d);
    return cephes_ok(r) ? gen(r) : symbolic(at_Shi, x);
  }
  gen _Shi(const gen & args, GIAC_CONTEXT) {
    if (args.type == _STRNG && args.subtype == -1) return args;
    return apply(args, cephes_shi_eval, contextptr);
  }
  static const char _Shi_s [] = "Shi";
  static define_unary_function_eval (__Shi, &_Shi, _Shi_s);
  define_unary_function_ptr5( at_Shi , alias_at_Shi, &__Shi, 0, true);

  static gen cephes_chi_eval(const gen & x, GIAC_CONTEXT) {
    double d;
    if (!cephes_double_arg(x, d, contextptr) || d == 0.0)
      return symbolic(at_Chi, x);
    double r = cephes_giac_chi(d);
    return cephes_ok(r) ? gen(r) : symbolic(at_Chi, x);
  }
  gen _Chi(const gen & args, GIAC_CONTEXT) {
    if (args.type == _STRNG && args.subtype == -1) return args;
    return apply(args, cephes_chi_eval, contextptr);
  }
  static const char _Chi_s [] = "Chi";
  static define_unary_function_eval (__Chi, &_Chi, _Chi_s);
  define_unary_function_ptr5( at_Chi , alias_at_Chi, &__Chi, 0, true);

  static gen cephes_dawson_eval(const gen & x, GIAC_CONTEXT) {
    double d;
    if (!cephes_double_arg(x, d, contextptr))
      return symbolic(at_Dawson, x);
    double r = cephes_giac_dawson(d);
    return cephes_ok(r) ? gen(r) : symbolic(at_Dawson, x);
  }
  gen _Dawson(const gen & args, GIAC_CONTEXT) {
    if (args.type == _STRNG && args.subtype == -1) return args;
    return apply(args, cephes_dawson_eval, contextptr);
  }
  static const char _Dawson_s [] = "Dawson";
  static define_unary_function_eval (__Dawson, &_Dawson, _Dawson_s);
  define_unary_function_ptr5( at_Dawson , alias_at_Dawson, &__Dawson, 0, true);

  static gen cephes_fresnel_s_eval(const gen & x, GIAC_CONTEXT) {
    double d;
    if (!cephes_double_arg(x, d, contextptr))
      return symbolic(at_FresnelS, x);
    double r = cephes_giac_fresnel_s(d);
    return cephes_ok(r) ? gen(r) : symbolic(at_FresnelS, x);
  }
  gen _FresnelS(const gen & args, GIAC_CONTEXT) {
    if (args.type == _STRNG && args.subtype == -1) return args;
    return apply(args, cephes_fresnel_s_eval, contextptr);
  }
  static const char _FresnelS_s [] = "FresnelS";
  static define_unary_function_eval (__FresnelS, &_FresnelS, _FresnelS_s);
  define_unary_function_ptr5( at_FresnelS , alias_at_FresnelS, &__FresnelS, 0, true);

  static gen cephes_fresnel_c_eval(const gen & x, GIAC_CONTEXT) {
    double d;
    if (!cephes_double_arg(x, d, contextptr))
      return symbolic(at_FresnelC, x);
    double r = cephes_giac_fresnel_c(d);
    return cephes_ok(r) ? gen(r) : symbolic(at_FresnelC, x);
  }
  gen _FresnelC(const gen & args, GIAC_CONTEXT) {
    if (args.type == _STRNG && args.subtype == -1) return args;
    return apply(args, cephes_fresnel_c_eval, contextptr);
  }
  static const char _FresnelC_s [] = "FresnelC";
  static define_unary_function_eval (__FresnelC, &_FresnelC, _FresnelC_s);
  define_unary_function_ptr5( at_FresnelC , alias_at_FresnelC, &__FresnelC, 0, true);

  // ---- two-argument Cephes misc functions ----
  gen _expn(const gen & args, GIAC_CONTEXT) {
    if (args.type == _STRNG && args.subtype == -1) return args;
    gen a, b;
    if (!cephes_sequence2(args, a, b)) return gensizeerr(contextptr);
    int n; double x;
    if (!cephes_int_arg(a, n, contextptr) || !cephes_double_arg(b, x, contextptr))
      return symbolic(at_expn, args);
    // Cephes expn(n,x): n>=0, x>0 (and E_n(0)=1/(n-1) for n>=2).
    if (n < 0 || x < 0.0 || (x == 0.0 && n < 2))
      return symbolic(at_expn, args);
    double r = cephes_giac_expn(n, x);
    return cephes_ok(r) ? gen(r) : symbolic(at_expn, args);
  }
  static const char _expn_s [] = "expn";
  static define_unary_function_eval (__expn, &_expn, _expn_s);
  define_unary_function_ptr5( at_expn , alias_at_expn, &__expn, 0, true);

  // Extract a numeric real/complex value after evalf(1).  Exact symbolic
  // arguments (including variables) are left to the caller's symbolic fallback.
  static bool cephes_complex_arg(const gen & x, double & re, double & im, GIAC_CONTEXT) {
    gen e = x.evalf(1, contextptr);
    if (e.type == _CPLX && e._CPLXptr) {
      gen er = *e._CPLXptr, ei = *(e._CPLXptr + 1);
      if (er.type == _INT_) re = er.val;
      else if (er.type == _DOUBLE_) re = er._DOUBLE_val;
      else return false;
      if (ei.type == _INT_) im = ei.val;
      else if (ei.type == _DOUBLE_) im = ei._DOUBLE_val;
      else return false;
      return std::isfinite(re) && std::isfinite(im);
    }
    double d;
    if (!cephes_double_arg(x, d, contextptr)) return false;
    re = d; im = 0.0;
    return true;
  }

  gen _polylog(const gen & args, GIAC_CONTEXT) {
    if (args.type == _STRNG && args.subtype == -1) return args;
    gen a, b;
    if (!cephes_sequence2(args, a, b)) return gensizeerr(contextptr);
    int n; double xr, xi;
    if (!cephes_int_arg(a, n, contextptr) || !cephes_complex_arg(b, xr, xi, contextptr))
      return symbolic(at_polylog, args);
    // Complex Cephes cpolylog covers integer orders n>=-1.  Use it for
    // genuinely complex arguments and for the analytic continuation to real
    // x>1 (principal branch).  Pure real x<=1 keeps the original real path.
    if (xi != 0.0 || xr > 1.0) {
      if (n < -1 || n > 170 || (xi == 0.0 && xr == 1.0 && n <= 1))
        return symbolic(at_polylog, args);
      double yr = 0.0, yi = 0.0;
      // Cephes evaluates the cut [1,+inf) from above when the zero
      // imaginary part is +0.  Match the conventional principal branch
      // (mpmath/Mathematica) for exact real x>1 by using -0.0 instead.
      double yi_arg = (xi == 0.0 && xr > 1.0) ? -0.0 : xi;
      cephes_giac_cpolylog(n, xr, yi_arg, &yr, &yi);
      if (!std::isfinite(yr) || !std::isfinite(yi) || std::fabs(yr) > 1.0e300 || std::fabs(yi) > 1.0e300)
        return symbolic(at_polylog, args);
      if (xi == 0.0 && std::fabs(yi) <= 1.0e-13 * (1.0 + std::fabs(yr)))
        return gen(yr);
      return gen(yr, yi);
    }
    // Real principal branch covered by Cephes: n in [-1,170], x<=1.
    if (n < -1 || n > 170 || xr == 1.0 && n <= 1)
      return symbolic(at_polylog, args);
    double r = cephes_giac_polylog(n, xr);
    return cephes_ok(r) ? gen(r) : symbolic(at_polylog, args);
  }
  static const char _polylog_s [] = "polylog";
  static define_unary_function_eval (__polylog, &_polylog, _polylog_s);
  define_unary_function_ptr5( at_polylog , alias_at_polylog, &__polylog, 0, true);

  // ---- Cephes ellf: standard parameter m (=k^2) ----
  static gen cephes_ellk_eval(const gen & x, GIAC_CONTEXT) {
    double m;
    if (!cephes_double_arg(x, m, contextptr) || m < 0.0 || m >= 1.0)
      return symbolic(at_EllipticK, x);
    double r = cephes_giac_ellpk_m(m);
    return cephes_ok(r) ? gen(r) : symbolic(at_EllipticK, x);
  }
  gen _EllipticK(const gen & args, GIAC_CONTEXT) {
    if (args.type == _STRNG && args.subtype == -1) return args;
    return apply(args, cephes_ellk_eval, contextptr);
  }
  static const char _EllipticK_s [] = "EllipticK";
  static define_unary_function_eval (__EllipticK, &_EllipticK, _EllipticK_s);
  define_unary_function_ptr5( at_EllipticK , alias_at_EllipticK, &__EllipticK, 0, true);

  static gen cephes_elle_complete_eval(const gen & x, GIAC_CONTEXT) {
    double m;
    if (!cephes_double_arg(x, m, contextptr) || m < 0.0 || m > 1.0)
      return symbolic(at_EllipticE, x);
    double r = cephes_giac_ellpe_m(m);
    return cephes_ok(r) ? gen(r) : symbolic(at_EllipticE, x);
  }
  gen _EllipticE(const gen & args, GIAC_CONTEXT) {
    if (args.type == _STRNG && args.subtype == -1) return args;
    if (args.type == _VECT && args.subtype == _SEQ__VECT) {
      vecteur v = *args._VECTptr;
      if (v.size() == 1)
        return apply(v[0], cephes_elle_complete_eval, contextptr);
      if (v.size() == 2) {
        double phi, m;
        if (!cephes_double_arg(v[0], phi, contextptr)
            || !cephes_double_arg(v[1], m, contextptr)
            || m < 0.0 || m > 1.0)
          return symbolic(at_EllipticE, args);
        double r = cephes_giac_ellie(phi, m);
        return cephes_ok(r) ? gen(r) : symbolic(at_EllipticE, args);
      }
      return gensizeerr(contextptr);
    }
    return apply(args, cephes_elle_complete_eval, contextptr);
  }
  static const char _EllipticE_s [] = "EllipticE";
  static define_unary_function_eval (__EllipticE, &_EllipticE, _EllipticE_s);
  define_unary_function_ptr5( at_EllipticE , alias_at_EllipticE, &__EllipticE, 0, true);

  gen _EllipticF(const gen & args, GIAC_CONTEXT) {
    if (args.type == _STRNG && args.subtype == -1) return args;
    gen a, b;
    if (!cephes_sequence2(args, a, b)) return gensizeerr(contextptr);
    double phi, m;
    if (!cephes_double_arg(a, phi, contextptr)
        || !cephes_double_arg(b, m, contextptr)
        || m < 0.0 || m > 1.0)
      return symbolic(at_EllipticF, args);
    // m=1 is finite only for |phi|<pi/2; leave the endpoint symbolic.
    if (m == 1.0 && std::fabs(phi) >= 1.5707963267948966)
      return symbolic(at_EllipticF, args);
    double r = cephes_giac_ellik(phi, m);
    return cephes_ok(r) ? gen(r) : symbolic(at_EllipticF, args);
  }
  static const char _EllipticF_s [] = "EllipticF";
  static define_unary_function_eval (__EllipticF, &_EllipticF, _EllipticF_s);
  define_unary_function_ptr5( at_EllipticF , alias_at_EllipticF, &__EllipticF, 0, true);

  // which: 0 sn, 1 cn, 2 dn, 3 amplitude am.
  static gen cephes_jacobi2(const gen & args, int which,
                            const unary_function_ptr * atf, GIAC_CONTEXT) {
    if (args.type == _STRNG && args.subtype == -1) return args;
    gen a, b;
    if (!cephes_sequence2(args, a, b)) return gensizeerr(contextptr);
    double u, m;
    if (!cephes_double_arg(a, u, contextptr)
        || !cephes_double_arg(b, m, contextptr)
        || m < 0.0 || m > 1.0)
      return symbolic(atf, args);
    double sn, cn, dn, am;
    int rc = cephes_giac_ellpj(u, m, &sn, &cn, &dn, &am);
    if (rc != 0 || !std::isfinite(sn) || !std::isfinite(cn)
        || !std::isfinite(dn) || !std::isfinite(am))
      return symbolic(atf, args);
    double r = which == 0 ? sn : which == 1 ? cn : which == 2 ? dn : am;
    return gen(r);
  }
  gen _JacobiSN(const gen & args, GIAC_CONTEXT) {
    return cephes_jacobi2(args, 0, at_JacobiSN, contextptr);
  }
  static const char _JacobiSN_s [] = "JacobiSN";
  static define_unary_function_eval (__JacobiSN, &_JacobiSN, _JacobiSN_s);
  define_unary_function_ptr5( at_JacobiSN , alias_at_JacobiSN, &__JacobiSN, 0, true);

  gen _JacobiCN(const gen & args, GIAC_CONTEXT) {
    return cephes_jacobi2(args, 1, at_JacobiCN, contextptr);
  }
  static const char _JacobiCN_s [] = "JacobiCN";
  static define_unary_function_eval (__JacobiCN, &_JacobiCN, _JacobiCN_s);
  define_unary_function_ptr5( at_JacobiCN , alias_at_JacobiCN, &__JacobiCN, 0, true);

  gen _JacobiDN(const gen & args, GIAC_CONTEXT) {
    return cephes_jacobi2(args, 2, at_JacobiDN, contextptr);
  }
  static const char _JacobiDN_s [] = "JacobiDN";
  static define_unary_function_eval (__JacobiDN, &_JacobiDN, _JacobiDN_s);
  define_unary_function_ptr5( at_JacobiDN , alias_at_JacobiDN, &__JacobiDN, 0, true);

  gen _JacobiAM(const gen & args, GIAC_CONTEXT) {
    return cephes_jacobi2(args, 3, at_JacobiAM, contextptr);
  }
  static const char _JacobiAM_s [] = "JacobiAM";
  static define_unary_function_eval (__JacobiAM, &_JacobiAM, _JacobiAM_s);
  define_unary_function_ptr5( at_JacobiAM , alias_at_JacobiAM, &__JacobiAM, 0, true);

#ifndef NO_NAMESPACE_GIAC
}
#endif
