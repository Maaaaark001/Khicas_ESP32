// host/cas_host_main.c - PC regression runner for the ported CAS.
//
//   cas_regress.exe <script>...            run each script, print results
//   cas_regress.exe --quiet <script>...    run each script, print only "Stop:" lines
//   cas_regress.exe --deg   <script>...    run in DEG angle mode (or CAS_ANGLE_MODE=deg)
//
// The default pool matches the calculator (firmware/main/app_main.c) so that a PC run
// exercises the same limits the device will hit. The upstream test suites need a much
// larger pool; override it from the environment:
//
//   CAS_POOL_BLOCKS=200 CAS_POOL_SIZE=8192 ./cas_regress.exe --quiet selftest
//
// A "Stop:" line is an engine error (failed check(), divide by zero, out of memory).
// The engine's setjmp lives in run(), so one bad script never aborts the others.
#include "cas_port.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void cas_run(char *buf);

// Device profile, kept in sync with firmware/main/app_main.c.
#define CAS_STACK_ENTRIES 8192
#define CAS_BLOCK_SIZE    8192
#define CAS_MAX_BLOCKS    48
#define CAS_GC_THRESHOLD  0 // 0 = the runtime's default (10% of the pool)

static int quiet;
static int angle_deg;
static int stops;

static void sink(const char *text, size_t len, int color, void *ctx)
{
	(void) len;
	(void) ctx;
	if (color == 2)
		stops++;
	if (!quiet || color == 2) // quiet mode keeps the error lines, drops the rest
		fputs(text, stdout);
}

static int env_int(const char *name, int fallback)
{
	const char *v = getenv(name);
	return (v && *v) ? atoi(v) : fallback;
}

int main(int argc, char **argv)
{
	int i, ran = 0;
	int blocks = env_int("CAS_POOL_BLOCKS", CAS_MAX_BLOCKS);
	int block_size = env_int("CAS_POOL_SIZE", CAS_BLOCK_SIZE);
	int threshold = env_int("CAS_GC_THRESHOLD", CAS_GC_THRESHOLD);

	for (i = 1; i < argc && (strcmp(argv[i], "--quiet") == 0 || strcmp(argv[i], "--deg") == 0); i++) {
		if (strcmp(argv[i], "--quiet") == 0)
			quiet = 1;
		else
			angle_deg = 1;
		argc--;
		argv++;
	}

	if (cas_runtime_init(CAS_STACK_ENTRIES, block_size, blocks, threshold) != 0) {
		fprintf(stderr, "cas_runtime_init failed\n");
		return 2;
	}
	cas_out_set_sink(sink, NULL);

	// Angle mode: --deg or CAS_ANGLE_MODE=deg; default RAD (upstream behaviour).
	{
		const char *m = getenv("CAS_ANGLE_MODE");
		cas_angle_mode_set((angle_deg || (m && strcmp(m, "deg") == 0)) ? CAS_ANGLE_DEG : CAS_ANGLE_RAD);
	}

	for (i = 1; i < argc; i++) {
		char *buf = cas_port_read_file(argv[i]);
		if (buf == NULL) {
			fprintf(stderr, "cannot read %s\n", argv[i]);
			return 2;
		}
		cas_run(buf);
		cas_mem_free(buf);
		ran++;
	}

	fprintf(stderr, "ran %d script(s), %d stop(s), pool %d x %d atoms, heap %zu bytes (peak %zu)\n",
		ran, stops, blocks, block_size, cas_mem_used(), cas_mem_peak());
	return stops == 0 ? 0 : 1;
}
