/* Force-included before every giac translation unit on ESP32.
 *
 * tommath is plain C and is compiled with the same -include, so everything that
 * needs C++ (the ostream shadow, the CE class stubs) sits behind __cplusplus.
 */
#pragma once
#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif
#ifndef M_E
#define M_E 2.7182818284590452354
#endif
#ifndef M_LN2
#define M_LN2 0.69314718055994530942
#endif
#ifdef __cplusplus
/* myostream.h first: first.h includes the real header by quoted name; this shadow
   pre-defines MYOSTREAM_H so the real class is skipped and my_ostream stays a
   std::ostream typedef (kglobal.cc:1086 needs that). */
#include "myostream.h"
#include "ce_ui.h"
#include "sys/keypadc.h"
#include "ce_display.h"
#include "ustl.h"
#endif
