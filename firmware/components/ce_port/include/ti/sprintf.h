/* ti/sprintf.h - ESP32 replacement.
 *
 * The CE bootcode ships a cut-down C89 sprintf that rejects %l and width
 * specifiers. KhiCAS only needs "format into a buffer", so route it at the
 * newlib implementation and keep the same prototypes.
 */
#ifndef TI_SPRINTF_H
#define TI_SPRINTF_H

#include <stddef.h>
#include <stdarg.h>

#ifdef __cplusplus
extern "C" {
#endif

int boot_sprintf(char *buffer, const char *format, ...) __attribute__((format(__printf__, 2, 3)));
int boot_vsprintf(char *buffer, const char *format, va_list va) __attribute__((format(__printf__, 2, 0)));
int boot_snprintf(char *buffer, size_t count, const char *format, ...) __attribute__((format(__printf__, 3, 4)));
int boot_vsnprintf(char *buffer, size_t count, const char *format, va_list va) __attribute__((format(__printf__, 3, 0)));
char *boot_aprintf(const char *format, ...) __attribute__((format(__printf__, 1, 2)));

#ifdef __cplusplus
}
#endif

#endif
