// cas_port.h - the only interface between Eigenmath and the host platform.
// Every platform service the CAS needs (memory, output, files, time, cancellation)
// is declared here and implemented once per target (PC: host/cas_port_host.c,
// ESP32-S3: firmware/components/cas_port/cas_port_esp.c).
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ---------------- memory ----------------
 * All CAS heap traffic is routed here by tools/patch_core.py.
 * On ESP32-S3 these come from PSRAM (see cas_port_esp.c). */
void  *cas_mem_alloc(size_t n);
void  *cas_mem_realloc(void *p, size_t n);
void   cas_mem_free(void *p);
size_t cas_mem_used(void);
size_t cas_mem_peak(void);

/* ---------------- strings ----------------
 * strdup replacement: symbol names are allocated from the same pool they are
 * freed into, so the CAS must not mix in the C library's allocator. */
char *cas_strdup(const char *s);

/* ---------------- output ----------------
 * The engine renders 2D math layout into a UTF-8 string and calls the sink.
 * color: 0 = normal, 1 = blue (trace), 2 = red (error) - matches defs.h BLACK/BLUE/RED. */
typedef void (*cas_out_sink_t)(const char *text, size_t len, int color, void *ctx);
void cas_out_set_sink(cas_out_sink_t sink, void *ctx);
void cas_out_write(const char *text, int color);

/* ---------------- files ----------------
 * Returns a NUL-terminated buffer allocated with cas_mem_alloc(), or NULL.
 * The caller frees it with cas_mem_free(). */
char *cas_port_read_file(const char *name);

/* ---------------- time / randomness ---------------- */
uint32_t cas_port_millis(void);
unsigned cas_port_rand_seed(void);

/* ---------------- cancellation ----------------
 * eval_nib() polls cas_port_interrupt_pending() on every node; another task
 * (UI or console) calls cas_port_interrupt_raise() to abort a long evaluation. */
int  cas_port_interrupt_pending(void);
void cas_port_interrupt_clear(void);
void cas_port_interrupt_raise(void);

/* ---------------- fatal errors ----------------
 * stopf() longjmps back to the setjmp in run(). Code that runs before that frame
 * exists (symbol table build) or that cannot jump (allocation failure) calls
 * abortf() instead, which goes through cas_abort_hook when one is installed. */
void stopf(char *s);
void abortf(char *s);
typedef void (*cas_abort_hook_t)(const char *msg);
extern cas_abort_hook_t cas_abort_hook;

/* ---------------- memory pressure ----------------
 * The engine reports the reachable atom count at the end of every collection; that
 * is the only moment the true size of the expression graph is known. The calculator
 * uses it for the memory meter and for "too large for this pool" diagnostics. */
void cas_port_gc_done(int live_atoms, int block_count, int block_size);
extern int cas_live_atoms;      // reachable atoms after the last collection
extern int cas_live_atoms_peak; // high-water mark over the session

/* ---------------- angle mode ---------------- */
/* RAD (default): trig arguments are radians. DEG: sin/cos/tan convert the
 * argument to radians symbolically (sin(30) -> sin(pi/6) -> 1/2, exact) and
 * asin/acos/atan scale the result by 180/pi (asin(1/2) -> 30). */
enum { CAS_ANGLE_RAD, CAS_ANGLE_DEG };
void cas_angle_mode_set(int mode);
int cas_angle_mode_get(void);

/* ---------------- runtime sizing ----------------
 * Filled by cas_runtime_init() before the first run(). The engine's STACKSIZE /
 * BLOCKSIZE / MAXBLOCKS macros expand to these values. */
extern int cas_stacksize;
extern int cas_blocksize;
extern int cas_maxblocks;
extern int cas_gc_threshold;

/* Allocates mem[] and stack[] for the engine. Returns 0 on success. */
int cas_runtime_init(int stack_entries, int block_size, int max_blocks, int gc_threshold);

#ifdef __cplusplus
}
#endif
