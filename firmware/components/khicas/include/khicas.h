/* khicas.h - entry point for the KhiCAS application on this board. */
#ifndef KHICAS_H
#define KHICAS_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Reserve the core-1 task and its 32 KB internal stack early in boot while the
 * internal heap is still whole. It stays blocked until khicas_start(). */
void khicas_init(void);
/* Wake the reserved task. Returns immediately; poll khicas_is_running() until
 * the user quits back to the launcher. */
void khicas_start(void);
/* Wake the task and run one stored script (KhiCAS AppVar filename, e.g.
 * "quad.xw" or "pylist.py") once the shell has initialized. */
void khicas_start_script(const char *script);
bool khicas_is_running(void);

#ifdef __cplusplus
}
#endif

#endif
