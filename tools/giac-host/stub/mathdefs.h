// stub: expose M_PI + C math funcs under -std=gnu++14
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#include <cmath>
#include <string.h>
#ifndef isinf
using ::isinf;
#endif
#ifndef isnan
using ::isnan;
#endif
inline void dbg_printf(const char *, ...) { (void)0; }
