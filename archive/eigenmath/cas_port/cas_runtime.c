// cas_runtime.c - platform-neutral runtime sizing and the output dispatcher.
#include "cas_port.h"

#include <string.h>

int cas_stacksize;
int cas_blocksize;
int cas_maxblocks;
int cas_gc_threshold;

cas_abort_hook_t cas_abort_hook;

// The engine's two pointer arrays (declared extern in defs.h) live here and are
// allocated from the platform heap by cas_runtime_init().
struct atom;
struct atom **mem;
struct atom **stack;

static cas_out_sink_t out_sink;
static void *out_ctx;

int cas_live_atoms;
int cas_live_atoms_peak;

// Global trig argument mode: CAS_ANGLE_RAD (default) or CAS_ANGLE_DEG.
static int angle_mode = CAS_ANGLE_RAD;

void cas_angle_mode_set(int mode)
{
	angle_mode = mode;
}

int cas_angle_mode_get(void)
{
	return angle_mode;
}

// The engine calls this at the end of every collection: that is the only moment the
// true reachable size of the expression graph is known.
void cas_port_gc_done(int live_atoms, int block_count, int block_size)
{
	(void) block_count;
	(void) block_size;
	cas_live_atoms = live_atoms;
	if (live_atoms > cas_live_atoms_peak)
		cas_live_atoms_peak = live_atoms;
}

void cas_out_set_sink(cas_out_sink_t sink, void *ctx)
{
	out_sink = sink;
	out_ctx = ctx;
}

void cas_out_write(const char *text, int color)
{
	if (text == NULL || *text == 0)
		return;
	if (out_sink)
		out_sink(text, strlen(text), color, out_ctx);
}

char *cas_strdup(const char *s)
{
	size_t n;
	char *p;

	if (s == NULL)
		return NULL;
	n = strlen(s) + 1;
	p = (char *) cas_mem_alloc(n);
	if (p)
		memcpy(p, s, n);
	return p;
}

void abortf(char *s)
{
	if (cas_abort_hook)
		cas_abort_hook(s);
	else
		stopf(s);
}

int cas_runtime_init(int stack_entries, int block_size, int max_blocks, int gc_threshold)
{
	if (stack_entries < 1024 || block_size < 256 || max_blocks < 4)
		return -1;

	cas_stacksize = stack_entries;
	cas_blocksize = block_size;
	cas_maxblocks = max_blocks;
	// Collect once a tenth of the pool has been consumed since the last collection:
	// the same ratio the upstream default used, but relative to the real pool.
	cas_gc_threshold = gc_threshold > 0 ? gc_threshold : max_blocks * block_size / 10;

	mem = (struct atom **) cas_mem_alloc(sizeof(struct atom *) * (size_t) max_blocks);
	stack = (struct atom **) cas_mem_alloc(sizeof(struct atom *) * (size_t) stack_entries);
	if (mem == NULL || stack == NULL)
		return -1;

	memset(mem, 0, sizeof(struct atom *) * (size_t) max_blocks);
	memset(stack, 0, sizeof(struct atom *) * (size_t) stack_entries);
	return 0;
}