// cas_service.h - the single entry point the UI uses to evaluate an expression.
//
// The CAS engine keeps global state (one symbol table, one atom pool, one evaluation
// stack), so exactly one expression can be evaluated at a time. This service owns
// that engine: it runs a worker task on core 1, queues one request at a time, and
// publishes the rendered result back to the caller.
#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
	CAS_OK = 0,
	CAS_ERROR,    // the engine reported an error (parse, domain, out of memory)
	CAS_CANCELLED,// cancelled by the user
	CAS_TIMEOUT,  // the caller gave up waiting
} cas_status_t;

typedef struct {
	cas_status_t status;
	const char *text;   // rendered output, UTF-8, 2D layout with box drawing
	size_t len;
	uint32_t elapsed_ms;
	int live_atoms;     // reachable atoms after the final collection
	int peak_atoms;
} cas_result_t;

// Called from the worker task (core 1) when a job finishes. Keep it short; the
// buffer is only valid for the duration of the call.
typedef void (*cas_result_cb_t)(const cas_result_t *r, void *ctx);

// Worker stack size in bytes: the engine recurses (measured max_eval_level 29 on
// the host), and a 32 KB stack leaves room for the deepest upstream demos.
#define CAS_WORKER_STACK_BYTES 32768

// Starts the worker. Call once, after cas_runtime_init().
void cas_service_start(void);

// Queues an expression. Returns the request id, or 0 when a job is already running.
// timeout_ms > 0 arms a deadline: when it expires the engine is interrupted and the
// result is reported as CAS_TIMEOUT (a user cancel still reports CAS_CANCELLED).
// 0 means no deadline, which is what the interactive REPL uses.
uint32_t cas_service_submit(const char *expr, uint32_t timeout_ms);

// Default deadline for submissions that pass 0 (0 = none). The REPL sets this from
// ":timeout <ms>"; the UI can leave it at 0 and cancel interactively.
void cas_service_set_default_timeout(uint32_t timeout_ms);
uint32_t cas_service_default_timeout(void);

// Asks the running job to stop. The engine polls the flag on every evaluation
// step, so this returns in microseconds even for a long integral.
bool cas_service_cancel(void);

// Blocks until the current job finishes or the timeout expires.
// Returns true when a job finished (result available via cas_service_last()).
bool cas_service_wait(uint32_t timeout_ms);

bool cas_service_busy(void);
const cas_result_t *cas_service_last(void);

// Free bytes on the worker stack (uxTaskGetStackHighWaterMark). Call from the UI
// task, never from the worker itself.
uint32_t cas_service_stack_free(void);

void cas_service_set_callback(cas_result_cb_t cb, void *ctx);

// Second callback, invoked right after the first one, still on the worker task.
// The UI uses it to typeset the live result before the next job can touch the atoms;
// the REPL keeps its own callback for the text output.
void cas_service_set_result_callback(cas_result_cb_t cb, void *ctx);

#ifdef __cplusplus
}
#endif
