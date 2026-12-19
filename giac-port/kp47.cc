// p47 additions: classical Jacobi/Gegenbauer polynomials and logistic/log-normal
// distributions (density, CDF, inverse CDF).  Symbolic arguments remain inert.
#include "giacPCH.h"
#include "gen.h"
#include "usual.h"
#include "symbolic.h"
#include "misc.h"
#include <cmath>

using namespace std;
#ifndef NO_NAMESPACE_GIAC
namespace giac {
#endif

static bool p47_vector(const gen & args,vecteur & v){
  if (args.type==_VECT && args._VECTptr) v=*args._VECTptr; else v=makevecteur(args);
  return !v.empty();
}
static bool p47_real(const gen & g,double & d,GIAC_CONTEXT){
  gen e=evalf_double(g,1,contextptr);
  if (e.type==_DOUBLE_ && std::isfinite(e._DOUBLE_val)){ d=e._DOUBLE_val; return true; }
  return false;
}
static int p47_int_order(const gen & g){
  if (g.type==_INT_) return g.val;
  if (g.type==_DOUBLE_){ int n=(int)std::floor(g._DOUBLE_val+0.5); if (std::fabs(g._DOUBLE_val-double(n))<1e-12) return n; }
  return -1;
}

gen _JacobiP(const gen & args,GIAC_CONTEXT){
  if (args.type!=_VECT || !args._VECTptr || args._VECTptr->size()!=4) return symbolic(at_JacobiP,args);
  const vecteur & v=*args._VECTptr; int n=p47_int_order(v[0]);
  if (n<0 || n>200) return symbolic(at_JacobiP,args);
  const gen & a=v[1], & b=v[2], & x=v[3];
  if (n==0) return gen(1);
  gen pm1=(a-b+(a+b+gen(2))*x)/gen(2);
  if (n==1) return normal(pm1,contextptr);
  gen pm2=gen(1);
  for (int k=2;k<=n;++k){
    gen K(k); gen s=gen(2)*K+a+b;
    gen den=gen(2)*K*(K+a+b)*(s-gen(2));
    if (is_zero(den)) return symbolic(at_JacobiP,args);
    gen c1=(s-gen(1))*(s*(s-gen(2))*x + a*a - b*b)/den;
    gen c2=gen(2)*(K+a-gen(1))*(K+b-gen(1))*s/den;
    gen pk=c1*pm1-c2*pm2; pm2=pm1; pm1=pk;
  }
  return normal(pm1,contextptr);
}
static const char _JacobiP_s []="JacobiP";
static define_unary_function_eval (__JacobiP,&_JacobiP,_JacobiP_s);
define_unary_function_ptr5( at_JacobiP ,alias_at_JacobiP,&__JacobiP,0,true);

gen _Gegenbauer(const gen & args,GIAC_CONTEXT){
  if (args.type!=_VECT || !args._VECTptr || args._VECTptr->size()!=3) return symbolic(at_Gegenbauer,args);
  const vecteur & v=*args._VECTptr; int n=p47_int_order(v[0]);
  if (n<0 || n>200) return symbolic(at_Gegenbauer,args);
  const gen & lam=v[1], & x=v[2];
  if (n==0) return gen(1);
  gen c1=gen(2)*lam*x; if (n==1) return c1;
  gen c0=gen(1);
  for (int k=2;k<=n;++k){
    gen K(k);
    gen ck=(gen(2)*(K+lam-gen(1))*x*c1 - (K+gen(2)*lam-gen(2))*c0)/K;
    c0=c1; c1=ck;
  }
  return normal(c1,contextptr);
}
static const char _Gegenbauer_s []="Gegenbauer";
static define_unary_function_eval (__Gegenbauer,&_Gegenbauer,_Gegenbauer_s);
define_unary_function_ptr5( at_Gegenbauer ,alias_at_Gegenbauer,&__Gegenbauer,0,true);

static double p47_erfinv(double y){
  if (y<=-1.0) return -1e300; if (y>=1.0) return 1e300;
  double a=0.147, ln=std::log(1.0-y*y);
  double t1=2.0/(M_PI*a)+0.5*ln; double t2=std::sqrt(std::sqrt(t1*t1-ln/a)-t1);
  double x=(y>=0?1.0:-1.0)*t2;
  for (int i=0;i<12;++i){ double f=std::erf(x)-y; double df=2.0/std::sqrt(M_PI)*std::exp(-x*x); if (df==0) break; x-=f/df; }
  return x;
}

gen _logisticd(const gen & args,GIAC_CONTEXT){
  if (args.type==_STRNG && args.subtype==-1) return args;
  vecteur v; p47_vector(args,v); double x,mu=0.0,s=1.0;
  if (v.size()<1 || v.size()>3 || !p47_real(v[0],x,contextptr)) return symbolic(at_logisticd,args);
  if (v.size()>=2 && !p47_real(v[1],mu,contextptr)) return symbolic(at_logisticd,args);
  if (v.size()>=3 && !p47_real(v[2],s,contextptr)) return symbolic(at_logisticd,args);
  if (!(s>0)) return symbolic(at_logisticd,args);
  double z=(x-mu)/s; double e=std::exp(-z); return gen(e/(s*(1.0+e)*(1.0+e)));
}
gen _logisticd_cdf(const gen & args,GIAC_CONTEXT){
  if (args.type==_STRNG && args.subtype==-1) return args;
  vecteur v; p47_vector(args,v); double x,mu=0.0,s=1.0;
  if (v.size()<1 || v.size()>3 || !p47_real(v[0],x,contextptr)) return symbolic(at_logisticd_cdf,args);
  if (v.size()>=2 && !p47_real(v[1],mu,contextptr)) return symbolic(at_logisticd_cdf,args);
  if (v.size()>=3 && !p47_real(v[2],s,contextptr)) return symbolic(at_logisticd_cdf,args);
  if (!(s>0)) return symbolic(at_logisticd_cdf,args);
  double z=(x-mu)/s; return gen(1.0/(1.0+std::exp(-z)));
}
gen _logisticd_icdf(const gen & args,GIAC_CONTEXT){
  if (args.type==_STRNG && args.subtype==-1) return args;
  vecteur v; p47_vector(args,v); double p,mu=0.0,s=1.0;
  if (v.size()<1 || v.size()>3 || !p47_real(v[0],p,contextptr)) return symbolic(at_logisticd_icdf,args);
  if (v.size()>=2 && !p47_real(v[1],mu,contextptr)) return symbolic(at_logisticd_icdf,args);
  if (v.size()>=3 && !p47_real(v[2],s,contextptr)) return symbolic(at_logisticd_icdf,args);
  if (!(s>0) || !(p>0.0) || !(p<1.0)) return symbolic(at_logisticd_icdf,args);
  return gen(mu+s*std::log(p/(1.0-p)));
}
gen _lognormald(const gen & args,GIAC_CONTEXT){
  if (args.type==_STRNG && args.subtype==-1) return args;
  vecteur v; p47_vector(args,v); double x,mu=0.0,s=1.0;
  if (v.size()<1 || v.size()>3 || !p47_real(v[0],x,contextptr)) return symbolic(at_lognormald,args);
  if (v.size()>=2 && !p47_real(v[1],mu,contextptr)) return symbolic(at_lognormald,args);
  if (v.size()>=3 && !p47_real(v[2],s,contextptr)) return symbolic(at_lognormald,args);
  if (!(s>0)) return symbolic(at_lognormald,args);
  if (x<=0.0) return gen(0.0);
  double z=(std::log(x)-mu)/s; return gen(std::exp(-0.5*z*z)/(x*s*std::sqrt(2.0*M_PI)));
}
gen _lognormald_cdf(const gen & args,GIAC_CONTEXT){
  if (args.type==_STRNG && args.subtype==-1) return args;
  vecteur v; p47_vector(args,v); double x,mu=0.0,s=1.0;
  if (v.size()<1 || v.size()>3 || !p47_real(v[0],x,contextptr)) return symbolic(at_lognormald_cdf,args);
  if (v.size()>=2 && !p47_real(v[1],mu,contextptr)) return symbolic(at_lognormald_cdf,args);
  if (v.size()>=3 && !p47_real(v[2],s,contextptr)) return symbolic(at_lognormald_cdf,args);
  if (!(s>0)) return symbolic(at_lognormald_cdf,args);
  if (x<=0.0) return gen(0.0);
  double z=(std::log(x)-mu)/(s*std::sqrt(2.0)); return gen(0.5*std::erfc(-z));
}
gen _lognormald_icdf(const gen & args,GIAC_CONTEXT){
  if (args.type==_STRNG && args.subtype==-1) return args;
  vecteur v; p47_vector(args,v); double p,mu=0.0,s=1.0;
  if (v.size()<1 || v.size()>3 || !p47_real(v[0],p,contextptr)) return symbolic(at_lognormald_icdf,args);
  if (v.size()>=2 && !p47_real(v[1],mu,contextptr)) return symbolic(at_lognormald_icdf,args);
  if (v.size()>=3 && !p47_real(v[2],s,contextptr)) return symbolic(at_lognormald_icdf,args);
  if (!(s>0) || !(p>0.0) || !(p<1.0)) return symbolic(at_lognormald_icdf,args);
  return gen(std::exp(mu+s*std::sqrt(2.0)*p47_erfinv(2.0*p-1.0)));
}

#define P47_REG(name) \
  static const char _##name##_s [] = #name; \
  static define_unary_function_eval (__##name,&_##name,_##name##_s); \
  define_unary_function_ptr5( at_##name ,alias_at_##name,&__##name,0,true);
P47_REG(logisticd)
P47_REG(logisticd_cdf)
P47_REG(logisticd_icdf)
P47_REG(lognormald)
P47_REG(lognormald_cdf)
P47_REG(lognormald_icdf)

#ifndef NO_NAMESPACE_GIAC
}
#endif
