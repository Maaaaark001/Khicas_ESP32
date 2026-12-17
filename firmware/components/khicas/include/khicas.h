/* khicas.h - entry point for the KhiCAS application on this board. */
#ifndef KHICAS_H
#define KHICAS_H

#ifdef __cplusplus
extern "C" {
#endif

/* Bring the shell up: screen, keys, files, then the KhiCAS main loop.
 * Never returns. */
void khicas_start(void);

#ifdef __cplusplus
}
#endif

#endif
