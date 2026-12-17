/* ce_shell_prelude.h - force-included into the KhiCAS shell translation units.
 *
 * The shell is compiled against the REAL TI CE headers (ti-ce-main/src/k_csdk.h,
 * k_defs.h, graphic.h) plus this project's ce_port implementations, so unlike the
 * giac build it must not see logs/stub/ce_*.h: those are no-argument prototypes
 * without C linkage and they collide with the real declarations.
 */
#pragma once
#ifdef __cplusplus
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifndef M_E
#define M_E 2.7182818284590452354
#endif
#include <cstring>
#include <algorithm>
#include "myostream.h"
#include "ustl.h"

/* The shell spells std::min/std::max through the uSTL alias, and uSTL on the CE
 * carried them; libstdc++ keeps them in <algorithm> only. */
namespace ustl {
	using std::min;
	using std::max;
}

/* newlib has strncasecmp in <strings.h>, which the shell does not include. */
#include <strings.h>
#endif
