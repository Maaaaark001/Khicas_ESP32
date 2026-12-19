#ifndef GIAC_HIGHPREC_H
#define GIAC_HIGHPREC_H
#include "gen.h"
#include <string>

namespace giac {

// Software decimal high-precision evaluator for the no-MPFR ESP32 build.
// The returned value is a _FRAC whose denominator is a power of ten; a
// negative subtype (-significant_digits) tells print_FRAC to render it as a
// decimal instead of an exact fraction.
bool hp_evalf(const gen & a,int ndigits,gen & result,GIAC_CONTEXT);
std::string hp_format_fraction(const gen & num,const gen & den,int sig);

}

#endif
