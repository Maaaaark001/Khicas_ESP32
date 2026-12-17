/* debug.h - ESP32 replacement for the CE debug console.
 *
 * KhiCAS calls dbg_printf() all over the place; on this board the serial console
 * is the debug channel. The real CE header declares a memory-mapped debug port.
 */
#ifndef CE_DEBUG_H
#define CE_DEBUG_H

#include <stdio.h>
#include <stdarg.h>

#ifdef __cplusplus
extern "C" {
#endif

static inline void dbg_printf(const char *fmt, ...)
{
	va_list va;

	va_start(va, fmt);
	vprintf(fmt, va);
	va_end(va);
}

static inline void dbgputs(const char *s) { fputs(s, stdout); }
static inline int dbggetc(void) { return -1; }
static inline void dbg_init(void) {}
static inline void dbg_clear(void) {}

#ifdef __cplusplus
}
#endif

#endif
