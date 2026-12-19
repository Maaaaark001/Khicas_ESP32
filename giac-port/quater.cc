// Minimal port of the quaternion subset of upstream quater.cc.
// Upstream's Galois-field/char2 code is not part of this old giac snapshot.
#include "giacPCH.h"
#include "quater.h"
#include "unary.h"
#include "usual.h"
#include "symbolic.h"
#include "giacintl.h"

using namespace std;

#ifndef NO_NAMESPACE_GIAC
namespace giac {
#endif

static const char _quaternion_s[] = "quaternion";

quaternion::quaternion(const gen & g) : r(g), i(zero), j(zero), k(zero) {
  if (g.type==_USER && g._USERptr && g._USERptr->user_kind()==1) {
    const quaternion & q = *static_cast<const quaternion *>(g._USERptr);
    r=q.r; i=q.i; j=q.j; k=q.k;
  }
}

gen quaternion::operator + (const gen & g) const {
  quaternion q(g);
  return quaternion(r+q.r, i+q.i, j+q.j, k+q.k);
}

gen quaternion::operator - (const gen & g) const {
  quaternion q(g);
  return quaternion(r-q.r, i-q.i, j-q.j, k-q.k);
}

gen quaternion::operator - () const {
  return quaternion(-r, -i, -j, -k);
}

gen quaternion::operator * (const gen & g) const {
  quaternion q(g);
  return quaternion(
    r*q.r - i*q.i - j*q.j - k*q.k,
    r*q.i + i*q.r + j*q.k - k*q.j,
    r*q.j - i*q.k + j*q.r + k*q.i,
    r*q.k + i*q.j - j*q.i + k*q.r);
}

gen quaternion::inv() const {
  gen n = r*r + i*i + j*j + k*k;
  if (giac::is_zero(n,0))
    return gensizeerr(gettext("Division by zero quaternion"));
  return quaternion(r/n, -i/n, -j/n, -k/n);
}

gen quaternion::operator / (const gen & g) const {
  quaternion q(g);
  return (*this) * q.inv();
}

gen quaternion::conj(GIAC_CONTEXT) const {
  return quaternion(r, -i, -j, -k);
}

gen quaternion::re(GIAC_CONTEXT) const {
  return r;
}

gen quaternion::abs(GIAC_CONTEXT) const {
  return giac::sqrt(r*r + i*i + j*j + k*k, 0);
}

bool quaternion::operator == (const gen & g) const {
  quaternion q(g);
  return r==q.r && i==q.i && j==q.j && k==q.k;
}

bool quaternion::is_zero() const {
  return giac::is_zero(r,0) && giac::is_zero(i,0) && giac::is_zero(j,0) && giac::is_zero(k,0);
}

bool quaternion::is_one() const {
  return r==1 && giac::is_zero(i,0) && giac::is_zero(j,0) && giac::is_zero(k,0);
}

bool quaternion::is_minus_one() const {
  return r==-1 && giac::is_zero(i,0) && giac::is_zero(j,0) && giac::is_zero(k,0);
}

string quaternion::print(GIAC_CONTEXT) const {
  return string(_quaternion_s)+"("+r.print(contextptr)+","+i.print(contextptr)+","+j.print(contextptr)+","+k.print(contextptr)+")";
}

gen _quaternion(const gen & args,GIAC_CONTEXT) {
  if (args.type==_STRNG && args.subtype==-1) return args;
  if (args.type!=_VECT)
    return quaternion(args);
  const vecteur & v = *args._VECTptr;
  if (v.size()==1)
    return quaternion(v.front());
  if (v.size()!=4)
    return gensizeerr(gettext("Quaternion has 1 or 4 arguments"));
  return quaternion(v[0],v[1],v[2],v[3]);
}
static define_unary_function_eval (__quaternion,&_quaternion,_quaternion_s);
define_unary_function_ptr5( at_quaternion ,alias_at_quaternion,&__quaternion,0,true);

#ifndef NO_NAMESPACE_GIAC
}
#endif
