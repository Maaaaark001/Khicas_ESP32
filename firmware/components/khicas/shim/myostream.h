#ifndef MYOSTREAM_H
#define MYOSTREAM_H
#include <ostream>
#include "iostream"
/* ESP32_PORT: giac's real myostream.h wraps std::ostream in a class, but
   kglobal.cc:1086 assigns &cout (std::ostream*) to a stdostream* while
   global.h:844 redeclares logptr as my_ostream*. A typedef keeps the two
   consistent. This shadow is force-included BEFORE first.h, and its guard
   matches the real header's MYOSTREAM_H so the real class is skipped. */
#ifndef NO_NAMESPACE_GIAC
namespace giac {
#endif
typedef std::ostream my_ostream;
#ifndef NO_NAMESPACE_GIAC
}
#endif
#endif
