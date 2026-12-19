// Software high-precision evalf for the ESP32 build (which has no MPFR).
//
// The evaluator only handles the numeric subset of giac expressions:
// rationals, floating literals, pi/euler_gamma, arithmetic, powers, roots,
// exp/ln, trig and inverse trig/hyperbolic functions.  It uses tommath big
// integers with a fixed decimal scale.  The result is a _FRAC at 10^(S)
// with a negative subtype carrying the requested significant-digit count;
// print_FRAC then renders it as a decimal.  Keeping ten guard digits makes
// the truncating tommath divisions round correctly in practice.

#include "giacPCH.h"
#include "highprec.h"
#include "identificateur.h"
#include "giacintl.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>

using namespace std;

#ifndef NO_NAMESPACE_GIAC
namespace giac {
#endif

namespace {

struct HP {
  mp_int v;
  HP(){ mp_init(&v); }
  HP(const HP & o){ mp_init_copy(&v,(mp_int *)&o.v); }
  HP & operator=(const HP & o){ if (this!=&o) mp_copy((mp_int *)&o.v,&v); return *this; }
  ~HP(){ mp_clear(&v); }
};

struct HPContext {
  int S;
  mp_int scale;
  HP ln2;
  bool ln2_ready;
  explicit HPContext(int digits):S(digits),ln2_ready(false){
    mp_init(&scale);
    // Build 10^S from its decimal representation.  This old tommath's
    // mp_expt_d() uses alias-unsafe in-place squares and truncates exponents.
    std::string pow10("1"); pow10.append(S,'0');
    mp_read_radix(&scale,pow10.c_str(),10);
  }
  ~HPContext(){ mp_clear(&scale); }
};

static int hp_cmp(const HP & a,const HP & b){ return mp_cmp((mp_int *)&a.v,(mp_int *)&b.v); }
static bool hp_zero(const HP & a){ return mp_cmp_d((mp_int *)&a.v,0)==0; }
static int hp_sign(const HP & a){ return mp_cmp_d((mp_int *)&a.v,0); }

static HP hp_from_int(HPContext & c,long long n){
  HP a;
  bool neg=n<0;
  unsigned long long u=neg ? (unsigned long long)(-n) : (unsigned long long)n;
  char buf[32]; snprintf(buf,sizeof(buf),"%llu",u);
  mp_read_radix(&a.v,buf,10);
  // tommath mp_mul/mp_div do not support aliasing their output with an input
  HP r; mp_mul(&a.v,&c.scale,&r.v);
  if (neg) mp_neg(&r.v,&r.v);
  return r;
}

static void hp_set_pow10(mp_int * out,int n){
  string s("1"); s.append((size_t)n,'0');
  mp_read_radix(out,s.c_str(),10);
}

static HP hp_from_decimal(HPContext & c,const char * str){
  const char * p=str;
  while (*p==' ' || *p=='\t') ++p;
  bool neg=false;
  if (*p=='+' || *p=='-'){ neg=*p=='-'; ++p; }
  string digits; int frac=0; bool dot=false; int exp10=0;
  for (; *p && *p!='e' && *p!='E'; ++p){
    if (*p>='0' && *p<='9'){ digits.push_back(*p); if (dot) ++frac; }
    else if (*p=='.') dot=true;
    else break;
  }
  if (*p=='e' || *p=='E') exp10=atoi(p+1);
  HP r;
  if (digits.empty()) return r;
  HP n; mp_read_radix(&n.v,digits.c_str(),10);
  int shift=c.S + exp10 - frac;
  if (shift>=0){
    mp_int p10; mp_init(&p10); hp_set_pow10(&p10,shift);
    mp_mul(&n.v,&p10,&r.v); mp_clear(&p10);
  } else {
    mp_int p10,rem; mp_init(&p10); mp_init(&rem); hp_set_pow10(&p10,-shift);
    mp_div(&n.v,&p10,&r.v,&rem); mp_clear(&rem); mp_clear(&p10);
  }
  if (neg) mp_neg(&r.v,&r.v);
  return r;
}

static double hp_to_double(const HPContext & c,const HP & a){
  std::vector<char> buf(mp_count_bits((mp_int *)&a.v)/3+32);
  mp_toradix((mp_int *)&a.v,&buf[0],10);
  return strtod(&buf[0],0)/std::pow(10.0,c.S);
}

static HP hp_add(const HP & a,const HP & b){ HP r; mp_add((mp_int *)&a.v,(mp_int *)&b.v,&r.v); return r; }
static HP hp_sub(const HP & a,const HP & b){ HP r; mp_sub((mp_int *)&a.v,(mp_int *)&b.v,&r.v); return r; }
static HP hp_neg(const HP & a){ HP r; mp_neg((mp_int *)&a.v,&r.v); return r; }
static HP hp_abs(const HP & a){ HP r; mp_abs((mp_int *)&a.v,&r.v); return r; }

static HP hp_mul(HPContext & c,const HP & a,const HP & b){
  HP r; mp_int tmp,rem; mp_init(&tmp); mp_init(&rem);
  mp_mul((mp_int *)&a.v,(mp_int *)&b.v,&tmp);
  mp_div(&tmp,&c.scale,&r.v,&rem);
  mp_clear(&tmp); mp_clear(&rem);
  return r;
}

static HP hp_div(HPContext & c,const HP & a,const HP & b){
  HP r; mp_int tmp,rem; mp_init(&tmp); mp_init(&rem);
  mp_mul((mp_int *)&a.v,&c.scale,&tmp);
  mp_div(&tmp,(mp_int *)&b.v,&r.v,&rem);
  mp_clear(&tmp); mp_clear(&rem);
  return r;
}

static HP hp_div_int(const HP & a,int n){
  if (n<0) return hp_neg(hp_div_int(a,-n));
  HP r; mp_digit rem; mp_div_d((mp_int *)&a.v,(mp_digit)n,&r.v,&rem); return r;
}
static HP hp_mul_int(const HP & a,int n){
  if (n<0) return hp_neg(hp_mul_int(a,-n));
  HP r; mp_mul_d((mp_int *)&a.v,(mp_digit)n,&r.v); return r;
}

static HP hp_pow_int(HPContext & c,const HP & a,int n){
  if (n<0) return hp_div(c,hp_from_int(c,1),hp_pow_int(c,a,-n));
  HP res=hp_from_int(c,1), base=a; int e=n;
  while (e>0){ if (e&1) res=hp_mul(c,res,base); e >>= 1; if (e) base=hp_mul(c,base,base); }
  return res;
}

static HP hp_sqrt(HPContext & c,const HP & a){
  HP r; if (hp_sign(a)<0) return r;
  mp_int tmp; mp_init(&tmp); mp_mul((mp_int *)&a.v,&c.scale,&tmp); mp_sqrt(&tmp,&r.v); mp_clear(&tmp); return r;
}

static HP hp_pi(HPContext & c);
static HP hp_exp(HPContext & c,const HP & x);
static HP hp_ln(HPContext & c,const HP & x);
static HP hp_atan(HPContext & c,const HP & x);

static HP hp_atan_inv(HPContext & c,int n){
  HP one=hp_from_int(c,1);
  HP x=hp_div(c,one,hp_from_int(c,n));
  HP x2=hp_mul(c,x,x);
  HP term=x, sum=x;
  for (int k=1;k<20000;++k){
    term=hp_mul(c,term,x2);
    if (hp_zero(term)) break;
    HP add=hp_div_int(term,2*k+1);
    if (hp_zero(add)) break;
    sum=(k&1) ? hp_sub(sum,add) : hp_add(sum,add);
  }
  return sum;
}

static HP hp_pi(HPContext & c){
  HP a=hp_atan_inv(c,5), b=hp_atan_inv(c,239);
  return hp_sub(hp_mul_int(a,16),hp_mul_int(b,4));
}

static HP hp_exp(HPContext & c,const HP & x){
  if (hp_zero(x)) return hp_from_int(c,1);
  bool neg=hp_sign(x)<0;
  HP a=neg ? hp_neg(x) : x;
  HP one=hp_from_int(c,1);
  int k=0;
  while (hp_cmp(a,one)>0){ a=hp_div_int(a,2); ++k; }
  HP sum=one, term=one;
  for (int n=1;n<20000;++n){
    term=hp_div_int(hp_mul(c,term,a),n);
    if (hp_zero(term)) break;
    sum=hp_add(sum,term);
  }
  for (int i=0;i<k;++i) sum=hp_mul(c,sum,sum);
  return neg ? hp_div(c,one,sum) : sum;
}

static HP hp_ln_series(HPContext & c,const HP & x){
  HP one=hp_from_int(c,1);
  HP z=hp_div(c,hp_sub(x,one),hp_add(x,one));
  HP z2=hp_mul(c,z,z), term=z, sum=z;
  for (int n=1;n<20000;++n){
    term=hp_mul(c,term,z2);
    if (hp_zero(term)) break;
    HP add=hp_div_int(term,2*n+1);
    if (hp_zero(add)) break;
    sum=hp_add(sum,add);
  }
  return hp_mul_int(sum,2);
}

static HP hp_ln(HPContext & c,const HP & x){
  if (hp_sign(x)<=0) return HP();
  HP one=hp_from_int(c,1);
  double dx=hp_to_double(c,x);
  int k=0;
  if (dx>0 && std::isfinite(dx)) k=(int)std::floor(std::log2(dx)+0.5);
  HP m=x;
  if (k>0) for (int i=0;i<k;++i) m=hp_div_int(m,2);
  else for (int i=0;i<-k;++i) m=hp_mul_int(m,2);
  if (!c.ln2_ready){ c.ln2=hp_ln_series(c,hp_from_int(c,2)); c.ln2_ready=true; }
  HP res=hp_ln_series(c,m);
  if (k) res=hp_add(res,hp_mul_int(c.ln2,k));
  return res;
}

static HP hp_atan(HPContext & c,const HP & x){
  if (hp_zero(x)) return HP();
  bool neg=hp_sign(x)<0;
  HP a=neg ? hp_neg(x) : x;
  HP one=hp_from_int(c,1);
  HP halfpi=hp_div_int(hp_pi(c),2);
  HP res;
  if (hp_cmp(a,one)==0) res=hp_div_int(hp_pi(c),4);
  else if (hp_cmp(a,one)>0) res=hp_sub(halfpi,hp_atan(c,hp_div(c,one,a)));
  else {
    int halvings=0;
    HP limit=hp_from_decimal(c,"0.2");
    while (hp_cmp(a,limit)>0 && halvings<12){
      HP s=hp_sqrt(c,hp_add(one,hp_mul(c,a,a)));
      a=hp_div(c,a,hp_add(one,s)); ++halvings;
    }
    HP a2=hp_mul(c,a,a), term=a, sum=a;
    for (int n=1;n<20000;++n){
      term=hp_mul(c,term,a2);
      if (hp_zero(term)) break;
      HP add=hp_div_int(term,2*n+1);
      if (hp_zero(add)) break;
      sum=(n&1) ? hp_sub(sum,add) : hp_add(sum,add);
    }
    res=sum; for (int i=0;i<halvings;++i) res=hp_mul_int(res,2);
  }
  return neg ? hp_neg(res) : res;
}

static void hp_sin_cos(HPContext & c,const HP & x,HP & sv,HP & cv){
  HP one=hp_from_int(c,1);
  HP two_pi=hp_mul_int(hp_pi(c),2);
  double dx=hp_to_double(c,x);
  long long k=0; if (std::isfinite(dx)) k=(long long)std::floor(dx/(2*M_PI)+0.5);
  HP r=hp_sub(x,hp_mul(c,hp_from_int(c,k),two_pi));
  HP r2=hp_mul(c,r,r);
  HP st=r, ss=r;
  for (int n=1;n<20000;++n){
    st=hp_mul(c,st,r2); st=hp_neg(hp_div_int(st,(2*n)*(2*n+1)));
    if (hp_zero(st)) break;
    ss=hp_add(ss,st);
  }
  HP ct=one, cs=one;
  for (int n=1;n<20000;++n){
    ct=hp_mul(c,ct,r2); ct=hp_neg(hp_div_int(ct,(2*n-1)*(2*n)));
    if (hp_zero(ct)) break;
    cs=hp_add(cs,ct);
  }
  sv=ss; cv=cs;
}

static HP hp_sin(HPContext & c,const HP & x){ HP s,co; hp_sin_cos(c,x,s,co); return s; }
static HP hp_cos(HPContext & c,const HP & x){ HP s,co; hp_sin_cos(c,x,s,co); return co; }

static HP hp_asin(HPContext & c,const HP & x){
  HP one=hp_from_int(c,1), ax=hp_abs(x);
  if (hp_cmp(ax,one)>0) return HP();
  if (hp_cmp(ax,one)==0) return (hp_sign(x)<0 ? hp_neg(hp_div_int(hp_pi(c),2)) : hp_div_int(hp_pi(c),2));
  return hp_atan(c,hp_div(c,x,hp_sqrt(c,hp_sub(one,hp_mul(c,x,x)))));
}

static HP hp_erf_series(HPContext & c,const HP & x){
  HP x2=hp_mul(c,x,x), term=x, sum=x;
  for (int n=1;n<20000;++n){
    term=hp_neg(hp_div_int(hp_mul(c,term,x2),n));
    if (hp_zero(term)) break;
    HP add=hp_div_int(term,2*n+1);
    if (hp_zero(add)) break;
    sum=hp_add(sum,add);
  }
  HP inv=hp_div(c,hp_from_int(c,2),hp_sqrt(c,hp_pi(c)));
  return hp_mul(c,sum,inv);
}
static HP hp_erfc_cf(HPContext & c,const HP & x){
  /* Laplace continued fraction for erfc(x)/exp(-x^2), x>0. */
  int N=4*c.S+100;
  HP f=x;
  for (int k=N;k>=1;--k){
    HP num=hp_from_int(c,k); num=hp_div_int(num,2);
    f=hp_add(x,hp_div(c,num,f));
  }
  HP ex=hp_exp(c,hp_neg(hp_mul(c,x,x)));
  HP den=hp_mul(c,hp_sqrt(c,hp_pi(c)),f);
  return hp_div(c,ex,den);
}
static HP hp_erf(HPContext & c,const HP & x){
  if (hp_zero(x)) return x;
  if (hp_sign(x)<0) return hp_neg(hp_erf(c,hp_neg(x)));
  if (hp_to_double(c,x)<=2.5) return hp_erf_series(c,x);
  return hp_sub(hp_from_int(c,1),hp_erfc_cf(c,x));
}
static HP hp_erfc(HPContext & c,const HP & x){
  if (hp_zero(x)) return hp_from_int(c,1);
  if (hp_sign(x)<0) return hp_sub(hp_from_int(c,2),hp_erf(c,hp_neg(x)));
  if (hp_to_double(c,x)<2.5) return hp_sub(hp_from_int(c,1),hp_erf_series(c,x));
  return hp_erfc_cf(c,x);
}

static bool hp_lambertw(HPContext & c,const HP & x,int n,HP & out){
  HP one=hp_from_int(c,1), zero=hp_from_int(c,0), two=hp_from_int(c,2);
  HP e=hp_exp(c,one);
  HP neg_inv_e=hp_neg(hp_div(c,one,e));
  if (hp_zero(x)){ if (n==0){ out=x; return true; } return false; }
  if (hp_cmp(x,neg_inv_e)<0) return false;
  if (hp_cmp(x,neg_inv_e)==0){ if (n==0 || n==-1){ out=hp_neg(one); return true; } return false; }
  if (n!=0 && n!=-1) return false;
  if (n==-1 && hp_cmp(x,zero)>=0) return false;
  HP w;
  if (n==0){
    if (hp_sign(x)>=0)
      w=hp_ln(c,hp_add(one,x));
    else {
      HP p=hp_sqrt(c,hp_mul_int(hp_add(one,hp_mul(c,e,x)),2));
      w=hp_add(hp_neg(one),p);
    }
  } else {
    HP p=hp_sqrt(c,hp_mul_int(hp_add(one,hp_mul(c,e,x)),2));
    w=hp_sub(hp_neg(one),p);
  }
  for (int it=0;it<200;++it){
    HP ew=hp_exp(c,w);
    HP f=hp_sub(hp_mul(c,w,ew),x);
    if (hp_zero(f)) break;
    HP wp1=hp_add(w,one);
    HP den=hp_mul(c,ew,wp1);
    HP corr=hp_div(c,hp_mul(c,hp_add(w,two),f),hp_mul_int(wp1,2));
    den=hp_sub(den,corr);
    if (hp_zero(den)) break;
    HP nw=hp_sub(w,hp_div(c,f,den));
    HP diff=hp_sub(nw,w);
    w=nw;
    if (hp_zero(diff)) break;
  }
  out=w; return true;
}

static bool hp_from_gen(HPContext & c,const gen & g,HP & out);

static bool hp_args(const gen & f,const vecteur * & v){
  if (f.type==_VECT){ v=f._VECTptr; return true; }
  return false;
}

static bool hp_from_gen(HPContext & c,const gen & g,HP & out){
  switch (g.type){
  case _INT_: out=hp_from_int(c,g.val); return true;
  case _ZINT: { HP r; mp_mul((mp_int *)g._ZINTptr,&c.scale,&r.v); out=r; return true; }
  case _DOUBLE_: { char buf[64]; snprintf(buf,sizeof(buf),"%.17g",g._DOUBLE_val); out=hp_from_decimal(c,buf); return true; }
  case _FRAC: { HP a,b; if (!hp_from_gen(c,g._FRACptr->num,a) || !hp_from_gen(c,g._FRACptr->den,b) || hp_zero(b)) return false; out=hp_div(c,a,b); return true; }
  case _IDNT: {
    const char * name=g._IDNTptr->id_name;
    if (strcmp(name,string_pi)==0){ out=hp_pi(c); return true; }
    if (strcmp(name,string_euler_gamma)==0){ out=hp_from_decimal(c,"0.57721566490153286060651209008240243104215933593992"); return true; }
    if (strcmp(name,"e")==0){ out=hp_exp(c,hp_from_int(c,1)); return true; }
    return false;
  }
  case _SYMB: {
    const unary_function_ptr & s=g._SYMBptr->sommet;
    const gen & f=g._SYMBptr->feuille;
    if (s==at_plus || s==at_prod){
      if (f.type!=_VECT) return false;
      const vecteur & v=*f._VECTptr;
      if (v.empty()) return false;
      HP r; if (!hp_from_gen(c,v[0],r)) return false;
      for (unsigned i=1;i<v.size();++i){ HP t; if (!hp_from_gen(c,v[i],t)) return false; r=(s==at_plus)?hp_add(r,t):hp_mul(c,r,t); }
      out=r; return true;
    }
    if (s==at_neg){
      const gen & a=(f.type==_VECT && f._VECTptr->size()==1)?f._VECTptr->front():f;
      HP x; if (!hp_from_gen(c,a,x)) return false; out=hp_neg(x); return true;
    }
    if (s==at_inv){
      const gen & a=(f.type==_VECT && f._VECTptr->size()==1)?f._VECTptr->front():f;
      HP x; if (!hp_from_gen(c,a,x) || hp_zero(x)) return false; out=hp_div(c,hp_from_int(c,1),x); return true;
    }
    if (s==at_pow){
      if (f.type!=_VECT || f._VECTptr->size()!=2) return false;
      const gen & bg=f._VECTptr->front(), & eg=f._VECTptr->back();
      HP b,e; if (!hp_from_gen(c,bg,b)) return false;
      if (eg.type==_INT_){
        int n=eg.val; if (n>=0 && n<=10000) { out=hp_pow_int(c,b,n); return true; }
        if (n<0 && -n<=10000){ if (hp_zero(b)) return false; out=hp_pow_int(c,b,n); return true; }
      }
      if (!hp_from_gen(c,eg,e)) return false;
      if (hp_sign(b)<0) return false;
      out=hp_exp(c,hp_mul(c,e,hp_ln(c,b))); return true;
    }
    if (s==at_LambertW){
      gen arg=f; int n=0;
      if (f.type==_VECT){
        const vecteur & v=*f._VECTptr;
        if (v.empty() || v.size()>2) return false;
        arg=v.front();
        if (v.size()==2){
          const gen & ng=v.back();
          if (!ng.is_integer()) return false;
          n=ng.val;
        }
      }
      HP x; if (!hp_from_gen(c,arg,x)) return false;
      return hp_lambertw(c,x,n,out);
    }
    const gen & a=(f.type==_VECT && f._VECTptr->size()==1)?f._VECTptr->front():f;
    HP x; if (!hp_from_gen(c,a,x)) return false;
    if (s==at_sqrt){ if (hp_sign(x)<0) return false; out=hp_sqrt(c,x); return true; }
    if (s==at_exp){ out=hp_exp(c,x); return true; }
    if (s==at_ln){ if (hp_sign(x)<=0) return false; out=hp_ln(c,x); return true; }
    if (s==at_sin){ out=hp_sin(c,x); return true; }
    if (s==at_cos){ out=hp_cos(c,x); return true; }
    if (s==at_tan){ HP co=hp_cos(c,x); if (hp_zero(co)) return false; out=hp_div(c,hp_sin(c,x),co); return true; }
    if (s==at_asin){ if (hp_cmp(hp_abs(x),hp_from_int(c,1))>0) return false; out=hp_asin(c,x); return true; }
    if (s==at_acos){ if (hp_cmp(hp_abs(x),hp_from_int(c,1))>0) return false; out=hp_sub(hp_div_int(hp_pi(c),2),hp_asin(c,x)); return true; }
    if (s==at_atan){ out=hp_atan(c,x); return true; }
    if (s==at_sinh){ HP ex=hp_exp(c,x), em=hp_div(c,hp_from_int(c,1),ex); out=hp_div_int(hp_sub(ex,em),2); return true; }
    if (s==at_cosh){ HP ex=hp_exp(c,x), em=hp_div(c,hp_from_int(c,1),ex); out=hp_div_int(hp_add(ex,em),2); return true; }
    if (s==at_tanh){ HP ex=hp_exp(c,x), em=hp_div(c,hp_from_int(c,1),ex), num=hp_sub(ex,em), den=hp_add(ex,em); if (hp_zero(den)) return false; out=hp_div(c,num,den); return true; }
    if (s==at_abs){ out=hp_abs(x); return true; }
    return false;
  }
  default: return false;
  }
}

// ---------------------------------------------------------------------------
// Complex high-precision layer.  It reuses the real fixed-point HP routines
// (and falls back to hp_from_gen for every purely real subtree).
struct HPC {
  HP re, im;
  HPC(){}
  explicit HPC(const HP & r): re(r), im() {}
  HPC(const HP & r,const HP & i): re(r), im(i) {}
};

static HPC hpc_from_int(HPContext & c,long long n){ return HPC(hp_from_int(c,n)); }
static HPC hpc_add(const HPC & a,const HPC & b){ return HPC(hp_add(a.re,b.re),hp_add(a.im,b.im)); }
static HPC hpc_sub(const HPC & a,const HPC & b){ return HPC(hp_sub(a.re,b.re),hp_sub(a.im,b.im)); }
static HPC hpc_neg(const HPC & a){ return HPC(hp_neg(a.re),hp_neg(a.im)); }
static HPC hpc_scale(HPContext & c,const HPC & a,long long n){ return HPC(hp_mul(c,a.re,hp_from_int(c,n)),hp_mul(c,a.im,hp_from_int(c,n))); }
static bool hpc_zero(const HPC & a){ return hp_zero(a.re) && hp_zero(a.im); }
static HPC hpc_mul(HPContext & c,const HPC & a,const HPC & b){
  return HPC(hp_sub(hp_mul(c,a.re,b.re),hp_mul(c,a.im,b.im)),
             hp_add(hp_mul(c,a.re,b.im),hp_mul(c,a.im,b.re)));
}
static HPC hpc_div(HPContext & c,const HPC & a,const HPC & b){
  HP den=hp_add(hp_mul(c,b.re,b.re),hp_mul(c,b.im,b.im));
  return HPC(hp_div(c,hp_add(hp_mul(c,a.re,b.re),hp_mul(c,a.im,b.im)),den),
             hp_div(c,hp_sub(hp_mul(c,a.im,b.re),hp_mul(c,a.re,b.im)),den));
}
static HPC hpc_inv(HPContext & c,const HPC & a){ return hpc_div(c,hpc_from_int(c,1),a); }
static HP hpc_abs(HPContext & c,const HPC & a){ return hp_sqrt(c,hp_add(hp_mul(c,a.re,a.re),hp_mul(c,a.im,a.im))); }
static HP hp_atan2(HPContext & c,const HP & y,const HP & x){
  if (hp_zero(x)){
    if (hp_zero(y)) return HP();
    HP hp=hp_div_int(hp_pi(c),2);
    return hp_sign(y)<0 ? hp_neg(hp) : hp;
  }
  HP a=hp_atan(c,hp_div(c,y,x));
  if (hp_sign(x)<0) a = (hp_sign(y)>=0) ? hp_add(a,hp_pi(c)) : hp_sub(a,hp_pi(c));
  return a;
}
static HPC hpc_exp(HPContext & c,const HPC & z){
  HP ex=hp_exp(c,z.re);
  return HPC(hp_mul(c,ex,hp_cos(c,z.im)),hp_mul(c,ex,hp_sin(c,z.im)));
}
static bool hpc_ln(HPContext & c,const HPC & z,HPC & out){
  if (hpc_zero(z)) return false;
  HP r=hpc_abs(c,z);
  if (hp_zero(r)) return false;
  out=HPC(hp_ln(c,r),hp_atan2(c,z.im,z.re));
  return true;
}
static bool hpc_sqrt(HPContext & c,const HPC & z,HPC & out){
  if (hpc_zero(z)){ out=HPC(); return true; }
  HP r=hpc_abs(c,z);
  HP a=hp_sqrt(c,hp_div_int(hp_add(r,z.re),2));
  HP b=hp_sqrt(c,hp_div_int(hp_sub(r,z.re),2));
  if (hp_sign(z.im)<0) b=hp_neg(b);
  out=HPC(a,b); return true;
}
static HPC hpc_sin(HPContext & c,const HPC & z){
  HP ex=hp_exp(c,z.im), em=hp_div(c,hp_from_int(c,1),ex);
  HP ch=hp_div_int(hp_add(ex,em),2), sh=hp_div_int(hp_sub(ex,em),2);
  return HPC(hp_mul(c,hp_sin(c,z.re),ch),hp_mul(c,hp_cos(c,z.re),sh));
}
static HPC hpc_cos(HPContext & c,const HPC & z){
  HP ex=hp_exp(c,z.im), em=hp_div(c,hp_from_int(c,1),ex);
  HP ch=hp_div_int(hp_add(ex,em),2), sh=hp_div_int(hp_sub(ex,em),2);
  return HPC(hp_mul(c,hp_cos(c,z.re),ch),hp_neg(hp_mul(c,hp_sin(c,z.re),sh)));
}
static HPC hpc_sinh(HPContext & c,const HPC & z){
  HPC ex=hpc_exp(c,z), em=hpc_exp(c,hpc_neg(z));
  return HPC(hp_div_int(hp_sub(ex.re,em.re),2),hp_div_int(hp_sub(ex.im,em.im),2));
}

static HPC hpc_pow_int(HPContext & c,const HPC & a,int n){
  if (n<0) return hpc_inv(c,hpc_pow_int(c,a,-n));
  HPC res=hpc_from_int(c,1), base=a; int e=n;
  while (e>0){ if (e&1) res=hpc_mul(c,res,base); e >>= 1; if (e) base=hpc_mul(c,base,base); }
  return res;
}

static bool hpc_pow(HPContext & c,const HPC & a,const HPC & e,HPC & out){
  if (hpc_zero(a)){
    if (hp_zero(e.im) && hp_sign(e.re)>0){ out=HPC(); return true; }
    return false;
  }
  HPC l; if (!hpc_ln(c,a,l)) return false;
  out=hpc_exp(c,hpc_mul(c,e,l)); return true;
}

static bool hpc_asin(HPContext & c,const HPC & z,HPC & out){
  HPC one=hpc_from_int(c,1);
  HPC iz(hp_neg(z.im),z.re);
  HPC z2=hpc_mul(c,z,z);
  HPC root;
  if (!hpc_sqrt(c,hpc_sub(one,z2),root)) return false;
  HPC l; if (!hpc_ln(c,hpc_add(iz,root),l)) return false;
  out=HPC(l.im,hp_neg(l.re)); // -i * l
  return true;
}

static bool hpc_atan(HPContext & c,const HPC & z,HPC & out){
  HPC one=hpc_from_int(c,1);
  HPC iz(hp_neg(z.im),z.re);
  HPC l1,l2;
  if (!hpc_ln(c,hpc_add(one,iz),l1)) return false;
  if (!hpc_ln(c,hpc_sub(one,iz),l2)) return false;
  HPC d=hpc_sub(l1,l2);
  out=HPC(hp_div_int(d.im,2),hp_neg(hp_div_int(d.re,2))); // -i/2*d
  return true;
}

static bool hpc_lambertw(HPContext & c,const HPC & z,int n,HPC & out){
  if (n==-1 && hp_zero(z.im)){
    HP w; if (!hp_lambertw(c,z.re,-1,w)) return false; out=HPC(w); return true;
  }
  if (n!=0) return false;
  if (hpc_zero(z)){ out=HPC(); return true; }
  HPC one=hpc_from_int(c,1), two=hpc_from_int(c,2);
  HPC w;
  HPC lp;
  if (hpc_ln(c,hpc_add(one,z),lp)) w=lp;
  else w=HPC(hp_ln(c,hpc_abs(c,z)),hp_atan2(c,z.im,z.re));
  // For real z in (-1,-1/e) log(1+z) is real, but the principal LambertW
  // branch immediately becomes a complex conjugate pair at -1/e.  Starting
  // from a real guess makes Halley iterate on the real axis and diverge;
  // seed the upper half-plane branch instead.
  if (n==0 && hp_zero(z.im) && hp_sign(z.re)<0){
    HP hp_one=hp_from_int(c,1);
    HP neg_inv_e=hp_neg(hp_div(c,hp_one,hp_exp(c,hp_one)));
    if (hp_cmp(z.re,neg_inv_e)<0 && hp_cmp(z.re,hp_neg(hp_one))>0){
      HPC lz; if (hpc_ln(c,HPC(hp_neg(z.re)),lz)) w=HPC(lz.re,hp_pi(c));
    }
  }
  for (int it=0; it<180; ++it){
    HPC ew=hpc_exp(c,w);
    HPC f=hpc_sub(hpc_mul(c,w,ew),z);
    if (hpc_zero(f)) break;
    HPC wp1=hpc_add(w,one);
    HPC wp2=hpc_add(w,two);
    HPC corr=hpc_div(c,hpc_mul(c,wp2,f),hpc_scale(c,wp1,2));
    HPC den=hpc_sub(hpc_mul(c,ew,wp1),corr);
    if (hpc_zero(den)) break;
    HPC nw=hpc_sub(w,hpc_div(c,f,den));
    HPC diff=hpc_sub(nw,w);
    w=nw;
    if (hp_zero(diff.re) && hp_zero(diff.im)) break;
    // HP units are 10^-S; a few units of change means S-1 digits are stable.
    HP ar=hp_abs(diff.re), ai=hp_abs(diff.im);
    mp_int lim; mp_init(&lim); mp_set_int(&lim,32);
    bool small = mp_cmp((mp_int*)&ar.v,&lim)<=0 && mp_cmp((mp_int*)&ai.v,&lim)<=0;
    mp_clear(&lim);
    if (small) break;
  }
  out=w; return true;
}

static bool hpc_from_gen(HPContext & c,const gen & g,HPC & out);

static bool hpc_from_gen(HPContext & c,const gen & g,HPC & out){
  HP real;
  if (hp_from_gen(c,g,real)){ out=HPC(real); return true; }
  if (g.type==_CPLX && g._CPLXptr){
    HPC re,im;
    if (!hpc_from_gen(c,*g._CPLXptr,re) || !hpc_from_gen(c,*(g._CPLXptr+1),im)) return false;
    // Real/imaginary parts of the stored pair are themselves real values.
    out=HPC(re.re,im.re); return true;
  }
  if (g.type==_IDNT){
    const char * name=g._IDNTptr->id_name;
    if (name && strcmp(name,"i")==0){ out=HPC(hp_from_int(c,0),hp_from_int(c,1)); return true; }
    return false;
  }
  if (g.type==_FRAC && g._FRACptr){
    HPC num,den;
    if (!hpc_from_gen(c,g._FRACptr->num,num) || !hpc_from_gen(c,g._FRACptr->den,den) || hpc_zero(den)) return false;
    out=hpc_div(c,num,den); return true;
  }
  if (g.type!=_SYMB) return false;
  const unary_function_ptr & s=g._SYMBptr->sommet;
  const gen & f=g._SYMBptr->feuille;
  if (s==at_plus || s==at_prod){
    if (f.type!=_VECT || !f._VECTptr || f._VECTptr->empty()) return false;
    const vecteur & v=*f._VECTptr;
    HPC r;
    if (!hpc_from_gen(c,v[0],r)) return false;
    for (unsigned i=1;i<v.size();++i){
      HPC t; if (!hpc_from_gen(c,v[i],t)) return false;
      r = (s==at_plus) ? hpc_add(r,t) : hpc_mul(c,r,t);
    }
    out=r; return true;
  }
  if (s==at_neg){
    const gen & a=(f.type==_VECT && f._VECTptr && f._VECTptr->size()==1)?f._VECTptr->front():f;
    HPC z; if (!hpc_from_gen(c,a,z)) return false; out=hpc_neg(z); return true;
  }
  if (s==at_inv){
    const gen & a=(f.type==_VECT && f._VECTptr && f._VECTptr->size()==1)?f._VECTptr->front():f;
    HPC z; if (!hpc_from_gen(c,a,z) || hpc_zero(z)) return false; out=hpc_inv(c,z); return true;
  }
  if (s==at_pow){
    if (f.type!=_VECT || !f._VECTptr || f._VECTptr->size()!=2) return false;
    const gen & bg=f._VECTptr->front(), & eg=f._VECTptr->back();
    HPC b,e; if (!hpc_from_gen(c,bg,b)) return false;
    if (eg.type==_INT_ && eg.val>=-10000 && eg.val<=10000){ out=hpc_pow_int(c,b,eg.val); return true; }
    if (!hpc_from_gen(c,eg,e)) return false;
    return hpc_pow(c,b,e,out);
  }
  if (s==at_LambertW){
    gen arg=f; int n=0;
    if (f.type==_VECT && f._VECTptr){
      const vecteur & v=*f._VECTptr;
      if (v.empty() || v.size()>2) return false;
      arg=v.front();
      if (v.size()==2){ if (v.back().type!=_INT_) return false; n=v.back().val; }
    }
    HPC z; if (!hpc_from_gen(c,arg,z)) return false;
    return hpc_lambertw(c,z,n,out);
  }
  const gen & a=(f.type==_VECT && f._VECTptr && f._VECTptr->size()==1)?f._VECTptr->front():f;
  if (s==at_erf || s==at_erfc){
    const gen & a=(f.type==_VECT && f._VECTptr && f._VECTptr->size()==1)?f._VECTptr->front():f;
    HP rx;
    if (!hp_from_gen(c,a,rx)) return false;   /* complex erf is not handled here */
    out=HPC((s==at_erf)?hp_erf(c,rx):hp_erfc(c,rx)); return true;
  }
  HPC z; if (!hpc_from_gen(c,a,z)) return false;
  if (s==at_sqrt){ return hpc_sqrt(c,z,out); }
  if (s==at_exp){ out=hpc_exp(c,z); return true; }
  if (s==at_ln){ return hpc_ln(c,z,out); }
  if (s==at_sin){ out=hpc_sin(c,z); return true; }
  if (s==at_cos){ out=hpc_cos(c,z); return true; }
  if (s==at_tan){ HPC co=hpc_cos(c,z); if (hpc_zero(co)) return false; out=hpc_div(c,hpc_sin(c,z),co); return true; }
  if (s==at_asin){ return hpc_asin(c,z,out); }
  if (s==at_acos){ HPC a1; if (!hpc_asin(c,z,a1)) return false; out=hpc_sub(HPC(hp_div_int(hp_pi(c),2)),a1); return true; }
  if (s==at_atan){ return hpc_atan(c,z,out); }
  if (s==at_sinh){ out=hpc_sinh(c,z); return true; }
  if (s==at_cosh){ HPC ex=hpc_exp(c,z), em=hpc_exp(c,hpc_neg(z)); out=HPC(hp_div_int(hp_add(ex.re,em.re),2),hp_div_int(hp_add(ex.im,em.im),2)); return true; }
  if (s==at_tanh){ HPC ex=hpc_exp(c,z), em=hpc_exp(c,hpc_neg(z)); HPC sh=hpc_sinh(c,z); HPC ch=HPC(hp_div_int(hp_add(ex.re,em.re),2),hp_div_int(hp_add(ex.im,em.im),2)); if (hpc_zero(ch)) return false; out=hpc_div(c,sh,ch); return true; }
  if (s==at_abs){ out=HPC(hpc_abs(c,z)); return true; }
  if (s==at_re){ out=HPC(z.re); return true; }
  if (s==at_im){ out=HPC(z.im); return true; }
  if (s==at_conj){ out=HPC(z.re,hp_neg(z.im)); return true; }
  return false;
}

static gen hp_decimal(HPContext & c,const HP & value,int ndigits){
  gen num(value.v), den(c.scale);
  gen r=fraction(num,den);
  if (r.type==_FRAC) r.subtype=(signed char)(-ndigits);
  return r;
}

} // anonymous namespace

std::string hp_format_fraction(const gen & num,const gen & den,int sig){
  string ns=num.print(0), ds=den.print(0);
  bool neg=(!ns.empty() && ns[0]=='-'); if (neg) ns.erase(0,1);
  if (ns=="0") return "0";
  if (ds.empty() || ds[0]!='1') return num.print(0)+"/"+den.print(0);
  for (unsigned i=1;i<ds.size();++i) if (ds[i]!='0') return num.print(0)+"/"+den.print(0);
  int S=(int)ds.size()-1;
  string digits=ns; if ((int)digits.size()<=S) digits=string(S+1-digits.size(),'0')+digits;
  int intlen=(int)digits.size()-S;
  int first=(int)digits.find_first_not_of('0');
  if (first==(int)string::npos) return "0";
  int exponent=intlen-1-first;
  string kept=digits.substr(first,sig);
  if ((int)kept.size()<sig) kept.append(sig-kept.size(),'0');
  int next=(first+sig<(int)digits.size()) ? digits[first+sig]-'0' : 0;
  bool carry=next>=5;
  for (int i=sig-1;i>=0 && carry;--i){ if (kept[i]<'9'){ kept[i]++; carry=false; } else kept[i]='0'; }
  if (carry){ kept="1"+kept.substr(0,sig-1); ++exponent; }
  string out;
  if (exponent>=0){
    if ((int)kept.size()<=exponent+1) out=kept+string(exponent+1-kept.size(),'0');
    else out=kept.substr(0,exponent+1)+"."+kept.substr(exponent+1);
  } else {
    out="0."+string(-exponent-1,'0')+kept;
  }
  if (out.find('.')!=string::npos){
    while (!out.empty() && out[out.size()-1]=='0') out.erase(out.size()-1);
    if (!out.empty() && out[out.size()-1]=='.') out.erase(out.size()-1);
  }
  if (neg && out!="0") out="-"+out;
  return out;
}

bool hp_evalf(const gen & a,int ndigits,gen & result,GIAC_CONTEXT){
  if (ndigits<15 || ndigits>120) return false;
  HPContext c(ndigits+12);
  HP value;
  if (hp_from_gen(c,a,value)){
    result=hp_decimal(c,value,ndigits);
    return true;
  }
  HPC z;
  if (!hpc_from_gen(c,a,z)) return false;
  if (hp_zero(z.im)){
    result=hp_decimal(c,z.re,ndigits);
    return true;
  }
 gen re=hp_decimal(c,z.re,ndigits), im=hp_decimal(c,z.im,ndigits);
  result=make_complex_gen(re,im);
  return true;
}

#ifndef NO_NAMESPACE_GIAC
}
#endif
