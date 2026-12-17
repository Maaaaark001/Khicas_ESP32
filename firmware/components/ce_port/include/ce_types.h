/* ce_types.h - eZ80 integer types.
 *
 * The CE SDK headers use int24_t/uint24_t, which exist because the eZ80 has a
 * 24-bit address space. On the ESP32-S3 they are ordinary 32-bit integers; the
 * only place the width matters is bit arithmetic, and no CE code here relies on
 * the extra byte being truncated.
 */
#ifndef CE_TYPES_H
#define CE_TYPES_H

#include <stdint.h>

typedef int32_t int24_t;
typedef uint32_t uint24_t;

/* The CE SDK marks OS entry points with __attribute__((__tiflags__)), which tells
 * its linker to route the call through a table. GCC does not know the attribute
 * and -Werror turns the warning into a failure, so define it away. */
#ifndef tiflags
#define tiflags
#endif

#endif
