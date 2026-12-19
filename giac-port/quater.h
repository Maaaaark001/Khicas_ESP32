// -*- mode:C++ ; compile-command: "g++ -I.. -g -c quater.cc -DHAVE_CONFIG_H -DIN_GIAC" -*-
#ifndef _GIAC_QUATER_H
#define _GIAC_QUATER_H
#include "first.h"
#include "gen.h"
#include <string>

#ifndef NO_NAMESPACE_GIAC
namespace giac {
#endif

  extern const unary_function_ptr * const at_quaternion;

  // Ported from upstream quater.h without RTTI: user objects identify
  // themselves through gen_user::user_kind().  The Galois-field half of
  // upstream quater.cc uses the newer char2 API and is intentionally not
  // part of this port.
  class quaternion : public gen_user {
  public:
    gen r,i,j,k;
    virtual int user_kind() const { return 1; }
    virtual gen_user * memory_alloc() const { return new quaternion(*this); }
    quaternion(const quaternion & q):r(q.r),i(q.i),j(q.j),k(q.k){}
    quaternion(const gen & myr,const gen & myi,const gen & myj,const gen & myk):r(myr),i(myi),j(myj),k(myk){}
    quaternion():r(zero),i(zero),j(zero),k(zero){}
    quaternion(const gen & g);
    virtual gen operator + (const gen & g) const;
    virtual gen operator - (const gen & g) const;
    virtual gen operator - () const;
    virtual gen operator * (const gen & g) const;
    virtual gen operator / (const gen & g) const;
    virtual gen inv() const;
    virtual gen conj(GIAC_CONTEXT) const;
    virtual gen re(GIAC_CONTEXT) const;
    virtual gen abs(GIAC_CONTEXT) const;
    virtual bool operator == (const gen & g) const;
    virtual bool is_zero() const;
    virtual bool is_one() const;
    virtual bool is_minus_one() const;
    virtual std::string print(GIAC_CONTEXT) const;
  };

  gen _quaternion(const gen & args,GIAC_CONTEXT);

#ifndef NO_NAMESPACE_GIAC
}
#endif

#endif // _GIAC_QUATER_H
