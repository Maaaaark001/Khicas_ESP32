// Nonlinear least squares for giac (Cephes MINPACK lmdif translation).
//
// lsq(residual_expressions, [variables...], [initial_values...])
// returns the vector of minimizing variable values.  Optional equations after
// the initial vector tune the solver: weights=[...], fixed=[indices or names],
// maxfev=N, maxiter=N, tol=1e-10, ftol=..., xtol=..., gtol=..., info=1.
// With info=1 the result is [solution, [info, nfev, rms, maxres]].  The
// two-argument lsq(A,B) and the upstream linear forms are evaluated and
// delegated to _LSQ in krpn.cc, preserving upstream giac semantics.
#include "giacPCH.h"
#include "usual.h"
#include "rpn.h"
#include "subst.h"
#include "giacintl.h"
#include <cmath>
#include <cstring>
#include <vector>

extern "C" {
  int cephes_giac_lmdif(int,int,double*,double*,double,double,double,int,double,int*,int*);
}

#ifndef NO_NAMESPACE_GIAC
namespace giac {
#endif

  struct LsqUserData {
    const vecteur *residuals;
    const vecteur *variables;
    const context *ctx;
    const std::vector<int> *free_idx;
    const std::vector<double> *full_x;
    const std::vector<double> *weights;
  };
  static LsqUserData *lsq_user_data = 0;

  static bool lsq_real_value(const gen & v, double & d) {
    if (v.type == _INT_) { d = v.val; return true; }
    if (v.type == _DOUBLE_) { d = v._DOUBLE_val; return std::isfinite(d); }
    return false;
  }

  static bool lsq_eval_one(const LsqUserData & u, int i, const std::vector<double> & xfull, double & d) {
    int n = int(u.variables->size());
    vecteur xv(n);
    for (int j = 0; j < n; ++j) xv[j] = gen(xfull[j]);
    gen e = subst((*u.residuals)[i], *u.variables, xv, false, u.ctx);
    e = e.evalf(1, u.ctx);
    if (e.type == _CPLX && e._CPLXptr) {
      gen er = *e._CPLXptr, ei = *(e._CPLXptr + 1);
      double dr, di;
      if (!lsq_real_value(er, dr) || !lsq_real_value(ei, di) || std::fabs(di) > 1.0e-12)
        return false;
      d = dr;
    }
    else if (!lsq_real_value(e, d)) return false;
    if (!std::isfinite(d)) return false;
    if (u.weights && i < int(u.weights->size())) {
      double w = (*u.weights)[i];
      if (w < 0) return false;
      d *= std::sqrt(w);
    }
    return true;
  }

  // Called by Cephes lmdif/fdjac2 to evaluate the weighted residual vector.
  extern "C" int cephes_giac_lmdif_fcn(int m,int n,double * x,double * fvec,int * iflag) {
    LsqUserData * u = lsq_user_data;
    if (!u || !u->residuals || !u->variables || !u->free_idx || !u->full_x ||
        int(u->residuals->size()) < m || int(u->variables->size()) < int(u->free_idx->size())) {
      *iflag = -1; return 0;
    }
    std::vector<double> xfull(*u->full_x);
    for (int j = 0; j < n && j < int(u->free_idx->size()); ++j)
      xfull[(*u->free_idx)[j]] = x[j];
    for (int i = 0; i < m; ++i) {
      double d;
      if (!lsq_eval_one(*u, i, xfull, d)) { *iflag = -1; return 0; }
      fvec[i] = d;
    }
    return 0;
  }

  static bool lsq_is_identifier_vector(const gen & g) {
    if (g.type != _VECT || !g._VECTptr || g._VECTptr->empty()) return false;
    for (size_t i = 0; i < g._VECTptr->size(); ++i)
      if ((*g._VECTptr)[i].type != _IDNT) return false;
    return true;
  }

  static bool lsq_is_numeric_vector(const gen & g) {
    if (g.type != _VECT || !g._VECTptr || g._VECTptr->empty()) return false;
    for (size_t i = 0; i < g._VECTptr->size(); ++i) {
      gen e = (*g._VECTptr)[i].evalf(1,0);
      double d;
      if (!lsq_real_value(e, d)) return false;
    }
    return true;
  }

  static bool lsq_option(const gen & opt, gen & name, gen & value) {
    if (!opt.is_symb_of_sommet(at_equal)) return false;
    const gen & f = opt._SYMBptr->feuille;
    if (f.type != _VECT || !f._VECTptr || f._VECTptr->size() != 2) return false;
    name = (*f._VECTptr)[0]; value = (*f._VECTptr)[1];
    return name.type == _IDNT;
  }

  static bool lsq_get_double(const gen & v, double & d, GIAC_CONTEXT) {
    gen e = v.evalf(1, contextptr);
    return lsq_real_value(e, d);
  }

  gen _lsq(const gen & args, GIAC_CONTEXT) {
    if (args.type == _STRNG && args.subtype == -1) return args;
    if (args.type != _VECT || !args._VECTptr) return gentypeerr(contextptr);
    vecteur v = *args._VECTptr;
    if (v.size() >= 3 && lsq_is_identifier_vector(v[1]) && lsq_is_numeric_vector(v[2])) {
      if (v[0].type != _VECT || !v[0]._VECTptr || v[0]._VECTptr->empty())
        return gentypeerr(contextptr);
      const vecteur & residuals = *v[0]._VECTptr;
      const vecteur & variables = *v[1]._VECTptr;
      const vecteur & initial = *v[2]._VECTptr;
      int m = int(residuals.size()), n = int(variables.size());
      if (m < n || int(initial.size()) != n) return gendimerr(contextptr);
      std::vector<double> x(n);
      for (int j = 0; j < n; ++j) {
        if (!lsq_get_double(initial[j], x[j], contextptr)) return gentypeerr(contextptr);
      }
      std::vector<double> weights(m, 1.0);
      std::vector<int> fixed_idx;
      double ftol = 1.0e-12, xtol = 1.0e-12, gtol = 1.0e-12;
      int maxfev = 0, maxiter = 0;
      bool diagnostics = false;
      std::vector<gen> opts;
      if (v.size() > 3) {
        bool option_vector = false;
        if (v.size() == 4 && v[3].type == _VECT && v[3]._VECTptr && !v[3]._VECTptr->empty()) {
          gen dummy_name, dummy_value;
          option_vector = lsq_option((*v[3]._VECTptr)[0], dummy_name, dummy_value);
        }
        if (option_vector) {
          for (size_t k = 0; k < v[3]._VECTptr->size(); ++k) opts.push_back((*v[3]._VECTptr)[k]);
        } else {
          for (size_t k = 3; k < v.size(); ++k) opts.push_back(v[k]);
        }
      }
      for (size_t k = 0; k < opts.size(); ++k) {
        gen name, value;
        if (!lsq_option(opts[k], name, value)) continue;
        const char * nm = name._IDNTptr->id_name;
        if (!nm) continue;
        if (strcmp(nm, "weights") == 0) {
          if (value.type == _VECT && value._VECTptr) {
            if (int(value._VECTptr->size()) != m) return gendimerr(contextptr);
            for (int i = 0; i < m; ++i) if (!lsq_get_double((*value._VECTptr)[i], weights[i], contextptr) || weights[i] < 0) return gensizeerr("lsq: bad weight");
          } else {
            double w; if (!lsq_get_double(value, w, contextptr) || w < 0) return gensizeerr("lsq: bad weight");
            for (int i = 0; i < m; ++i) weights[i] = w;
          }
        }
        else if (strcmp(nm, "fixed") == 0) {
          vecteur fv;
          if (value.type == _VECT && value._VECTptr) fv = *value._VECTptr;
          else fv.push_back(value);
          for (size_t i = 0; i < fv.size(); ++i) {
            int idx = -1;
            if (fv[i].type == _INT_) idx = fv[i].val - 1;
            else if (fv[i].type == _IDNT) {
              for (int j = 0; j < n; ++j)
                if (strcmp(variables[j]._IDNTptr->id_name, fv[i]._IDNTptr->id_name) == 0) { idx = j; break; }
            }
            if (idx < 0 || idx >= n) return gensizeerr("lsq: bad fixed index/name");
            bool dup = false; for (size_t z = 0; z < fixed_idx.size(); ++z) if (fixed_idx[z] == idx) dup = true;
            if (!dup) fixed_idx.push_back(idx);
          }
        }
        else if (strcmp(nm, "tol") == 0) {
          double t; if (!lsq_get_double(value, t, contextptr) || !(t > 0)) return gensizeerr("lsq: bad tol");
          ftol = xtol = gtol = t;
        }
        else if (strcmp(nm, "ftol") == 0) { double t; if (!lsq_get_double(value, t, contextptr) || !(t > 0)) return gensizeerr("lsq: bad ftol"); ftol = t; }
        else if (strcmp(nm, "xtol") == 0) { double t; if (!lsq_get_double(value, t, contextptr) || !(t > 0)) return gensizeerr("lsq: bad xtol"); xtol = t; }
        else if (strcmp(nm, "gtol") == 0) { double t; if (!lsq_get_double(value, t, contextptr) || !(t > 0)) return gensizeerr("lsq: bad gtol"); gtol = t; }
        else if (strcmp(nm, "maxfev") == 0) { double t; if (!lsq_get_double(value, t, contextptr) || t < 1) return gensizeerr("lsq: bad maxfev"); maxfev = int(t); }
        else if (strcmp(nm, "maxiter") == 0) { double t; if (!lsq_get_double(value, t, contextptr) || t < 1) return gensizeerr("lsq: bad maxiter"); maxiter = int(t); }
        else if (strcmp(nm, "info") == 0 || strcmp(nm, "diagnostics") == 0) { double t; if (!lsq_get_double(value, t, contextptr)) return gensizeerr("lsq: bad info flag"); diagnostics = t != 0; }
      }
      std::vector<int> free_idx;
      for (int j = 0; j < n; ++j) {
        bool isfixed = false; for (size_t z = 0; z < fixed_idx.size(); ++z) if (fixed_idx[z] == j) isfixed = true;
        if (!isfixed) free_idx.push_back(j);
      }
      int nf = int(free_idx.size());
      if (maxfev <= 0) maxfev = maxiter > 0 ? maxiter * (nf + 1) : 200 * (nf + 1);
      LsqUserData data;
      data.residuals = &residuals; data.variables = &variables; data.ctx = contextptr;
      data.free_idx = &free_idx; data.full_x = &x; data.weights = &weights;
      LsqUserData * old = lsq_user_data; lsq_user_data = &data;
      int info = 0, nfev = 0;
      if (nf > 0) {
        std::vector<double> xfree(nf), fvec(m);
        for (int j = 0; j < nf; ++j) xfree[j] = x[free_idx[j]];
        cephes_giac_lmdif(m, nf, &xfree[0], &fvec[0], ftol, xtol, gtol, maxfev, 1.0e-15, &info, &nfev);
        for (int j = 0; j < nf; ++j) x[free_idx[j]] = xfree[j];
      } else { info = 1; }
      lsq_user_data = old;
      if (nf > 0 && info <= 0) return gensizeerr("lsq: residual evaluation failed or invalid numerical problem");
      vecteur sol(n); for (int j = 0; j < n; ++j) sol[j] = gen(x[j]);
      if (!diagnostics) return sol;
      double sumsq = 0, maxres = 0; int cnt = 0;
      for (int i = 0; i < m; ++i) { double d; if (lsq_eval_one(data, i, x, d)) { sumsq += d * d; if (std::fabs(d) > maxres) maxres = std::fabs(d); ++cnt; } }
      double rms = cnt > 0 ? std::sqrt(sumsq / cnt) : 0;
      vecteur info_v; info_v.push_back(info); info_v.push_back(nfev); info_v.push_back(rms); info_v.push_back(maxres);
      return makevecteur(sol, info_v);
    }
    // Upstream giac _LSQ: evaluate the quoted arguments for linear/constrained forms.
    gen ev = eval(args, 1, contextptr);
    return _LSQ(ev, contextptr);
  }

  static const char _lsq_s [] = "lsq";
  static define_unary_function_eval_quoted (__lsq, &_lsq, _lsq_s);
  define_unary_function_ptr5( at_lsq , alias_at_lsq, &__lsq, _QUOTE_ARGUMENTS, true);

#ifndef NO_NAMESPACE_GIAC
} // namespace giac
#endif
