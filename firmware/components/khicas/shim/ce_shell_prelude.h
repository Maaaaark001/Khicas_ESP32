/* ce_shell_prelude.h - force-included into the KhiCAS shell translation units.
 *
 * The shell is compiled against the REAL TI CE headers (ti-ce-main/src/k_csdk.h,
 * k_defs.h, graphic.h) plus this project's ce_port implementations, so unlike the
 * giac build it must not see tools/giac-host/stub/ce_*.h: those are no-argument prototypes
 * without C linkage and they collide with the real declarations.
 */
#pragma once
#ifdef __cplusplus

/* Pull limits.h in first and drop LINE_MAX: newlib defines it as a macro, but
 * console.h uses the same name as an enumerator. Doing it here means every
 * translation unit sees the enumerator regardless of its own include order.
 * (Same collision as AGENTS.md pitfall 9.) */
#include <climits>
#ifdef LINE_MAX
#undef LINE_MAX
#endif

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifndef M_E
#define M_E 2.7182818284590452354
#endif

#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <algorithm>
#include <strings.h>

/* newlib only declares strdup under _GNU_SOURCE; the shell uses it freely. */
extern "C" char *strdup(const char *s);

#include "myostream.h"
#include "ustl.h"

/* The shell spells std::min/std::max through the uSTL alias, and uSTL on the CE
 * carried them; libstdc++ keeps them in <algorithm> only. */
namespace ustl {
	using std::min;
	using std::max;
}

/* stdostream is the CE display stream. global.h guards its declaration out on
 * ESP32_PORT, but kglobal.cc still spells it (and my_CERR) unguarded, so alias
 * both onto the giac stream type used here. */
#define stdostream my_ostream
#define my_CERR my_cerr

#endif
