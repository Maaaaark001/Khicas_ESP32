// cas_service.c - dual-core job runner around the CAS engine.
//
// Core 0 keeps the UI responsive; the engine runs alone on core 1. The engine is
// not re-entrant, so there is exactly one worker and a queue of depth one: a second
// request while one is running is rejected instead of silently interleaving.
#include "cas_service.h"
#include "cas_port.h"

#include <setjmp.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "freertos/semphr.h"
#include "freertos/task.h"

void cas_run(char *buf); // provided by cas_core (main.c)

static const char *TAG = "cas_svc";

#define CAS_WORKER_STACK   CAS_WORKER_STACK_BYTES
#define CAS_WORKER_PRIO    5
#define CAS_OUT_LIMIT      (64 * 1024) // a runaway "for" loop must not eat the heap

typedef struct {
	char *expr;
	uint32_t id;
	uint32_t timeout_ms;
} job_t;

static QueueHandle_t s_jobq;
static SemaphoreHandle_t s_done;
static TaskHandle_t s_worker;
static volatile bool s_busy;
static volatile uint32_t s_next_id = 1;
static volatile uint32_t s_running_id;

static char *s_out;
static size_t s_out_len, s_out_cap;
static bool s_out_overflow;

static cas_result_t s_result;
static cas_result_cb_t s_cb;
static void *s_cb_ctx;
static cas_result_cb_t s_result_cb;
static void *s_result_cb_ctx;

static jmp_buf s_abort_jmp;
static char s_abort_msg[128];

static esp_timer_handle_t s_deadline;
static volatile bool s_deadline_fired;
static uint32_t s_default_timeout_ms;

// Runs in the esp_timer task: only touch the flag and the engine's cancel flag.
static void deadline_cb(void *arg)
{
	(void) arg;
	// A deadline that lands after the job already finished must not touch the next
	// one: s_busy is only true while run_job() is inside the engine.
	if (!s_busy)
		return;
	s_deadline_fired = true;
	cas_port_interrupt_raise();
}

// The engine calls abortf() when it cannot recover (allocation failure, stack
// overflow); run()'s own setjmp is not always on the stack at that point, so the
// service installs its own landing pad.
static void abort_hook(const char *msg)
{
	snprintf(s_abort_msg, sizeof s_abort_msg, "%s", msg ? msg : "aborted");
	longjmp(s_abort_jmp, 1);
}

static void out_reset(void)
{
	s_out_len = 0;
	s_out_overflow = false;
	if (s_out)
		s_out[0] = 0;
}

static void out_append(const char *text, size_t len)
{
	if (s_out_overflow)
		return;
	if (s_out_len + len + 1 > CAS_OUT_LIMIT) {
		s_out_overflow = true;
		return;
	}
	if (s_out_len + len + 1 > s_out_cap) {
		size_t cap = s_out_cap ? s_out_cap * 2 : 4096;
		while (cap < s_out_len + len + 1)
			cap *= 2;
		char *p = (char *) heap_caps_realloc(s_out, cap, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
		if (p == NULL)
			p = (char *) heap_caps_realloc(s_out, cap, MALLOC_CAP_8BIT);
		if (p == NULL) {
			s_out_overflow = true;
			return;
		}
		s_out = p;
		s_out_cap = cap;
	}
	memcpy(s_out + s_out_len, text, len);
	s_out_len += len;
	s_out[s_out_len] = 0;
}

// Sink used by the engine: color 2 is the engine's error channel (defs.h RED).
static void out_sink(const char *text, size_t len, int color, void *ctx)
{
	(void) ctx;
	out_append(text, len);
	if (color == 2)
		s_result.status = CAS_ERROR;
}

static void run_job(job_t *job)
{
	uint32_t t0 = cas_port_millis();

	out_reset();
	s_result.status = CAS_OK;
	s_result.live_atoms = 0;
	s_result.elapsed_ms = 0;

	cas_port_interrupt_clear();
	cas_abort_hook = abort_hook;
	s_abort_msg[0] = 0;
	s_deadline_fired = false;

	uint32_t deadline_ms = job->timeout_ms ? job->timeout_ms : s_default_timeout_ms;
	if (deadline_ms > 0 && s_deadline)
		esp_timer_start_once(s_deadline, (uint64_t) deadline_ms * 1000);

	if (setjmp(s_abort_jmp) == 0) {
		cas_run(job->expr);
	} else {
		// abortf() landed here: the engine is in an unknown state, the pool is
		// still consistent because allocation failure happens before mutation.
		s_result.status = CAS_ERROR;
		out_append(s_abort_msg, strlen(s_abort_msg));
	}

	// The engine reports both a cancel and a deadline as "Stop: interrupt" through the
	// error channel, so the interrupt flag decides *whether* the run was cut short and
	// the deadline flag decides *why*.
	bool interrupted = cas_port_interrupt_pending() != 0;
	if (s_deadline)
		esp_timer_stop(s_deadline);

	if (interrupted && s_deadline_fired)
		s_result.status = CAS_TIMEOUT;
	else if (interrupted)
		s_result.status = CAS_CANCELLED;

	s_deadline_fired = false;
	cas_port_interrupt_clear();

	cas_abort_hook = NULL;

	if (s_out_overflow)
		out_append("\n[output truncated]", 18);

	s_result.text = s_out ? s_out : "";
	s_result.len = s_out_len;
	s_result.elapsed_ms = cas_port_millis() - t0;
	s_result.live_atoms = cas_live_atoms;
	s_result.peak_atoms = cas_live_atoms_peak;
}

static void worker(void *arg)
{
	(void) arg;
	job_t job;

	for (;;) {
		if (xQueueReceive(s_jobq, &job, portMAX_DELAY) != pdTRUE)
			continue;

		s_running_id = job.id;
		s_busy = true;
		run_job(&job);
		s_busy = false;

		if (s_cb)
			s_cb(&s_result, s_cb_ctx);
		if (s_result_cb)
			s_result_cb(&s_result, s_result_cb_ctx);

		free(job.expr);
		xSemaphoreGive(s_done);
	}
}

void cas_service_start(void)
{
	if (s_jobq)
		return;

	// Every printf() in the engine goes through cas_out_write(); without a sink the
	// rendered result never reaches the buffer the UI reads.
	cas_out_set_sink(out_sink, NULL);

	s_jobq = xQueueCreate(1, sizeof(job_t));
	s_done = xSemaphoreCreateBinary();
	configASSERT(s_jobq && s_done);

	const esp_timer_create_args_t deadline_args = {
		.callback = deadline_cb,
		.arg = NULL,
		.name = "cas_deadline",
	};
	ESP_ERROR_CHECK(esp_timer_create(&deadline_args, &s_deadline));

	BaseType_t ok = xTaskCreatePinnedToCore(worker, "cas", CAS_WORKER_STACK, NULL,
			CAS_WORKER_PRIO, &s_worker, 1);
	configASSERT(ok == pdPASS);
	ESP_LOGI(TAG, "worker on core 1");
}

uint32_t cas_service_submit(const char *expr, uint32_t timeout_ms)
{
	if (expr == NULL || *expr == 0)
		return 0;
	if (s_busy)
		return 0;

	job_t job;
	job.expr = strdup(expr);
	job.id = s_next_id++;
	job.timeout_ms = timeout_ms;
	if (job.expr == NULL)
		return 0;

	if (xQueueSend(s_jobq, &job, 0) != pdTRUE) {
		free(job.expr);
		return 0;
	}
	return job.id;
}

bool cas_service_cancel(void)
{
	if (!s_busy)
		return false;
	cas_port_interrupt_raise();
	return true;
}

bool cas_service_wait(uint32_t timeout_ms)
{
	if (s_done == NULL)
		return false;
	return xSemaphoreTake(s_done, pdMS_TO_TICKS(timeout_ms)) == pdTRUE;
}

void cas_service_set_default_timeout(uint32_t timeout_ms) { s_default_timeout_ms = timeout_ms; }

uint32_t cas_service_default_timeout(void) { return s_default_timeout_ms; }

bool cas_service_busy(void) { return s_busy; }

const cas_result_t *cas_service_last(void) { return &s_result; }

uint32_t cas_service_stack_free(void)
{
	if (s_worker == NULL)
		return 0;
	return (uint32_t) uxTaskGetStackHighWaterMark(s_worker);
}

void cas_service_set_callback(cas_result_cb_t cb, void *ctx)
{
	s_cb = cb;
	s_cb_ctx = ctx;
}

void cas_service_set_result_callback(cas_result_cb_t cb, void *ctx)
{
	s_result_cb = cb;
	s_result_cb_ctx = ctx;
}
