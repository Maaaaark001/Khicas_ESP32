// cas_port_host.c - cas_port implementation for the PC regression build.
#include "cas_port.h"

#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <windows.h>

static size_t used, peak;

// _msize() gives the CRT's real block size, so the running total stays exact
// through realloc and free instead of only ever growing.
static void account_add(void *p)
{
	if (p == NULL)
		return;
	used += _msize(p);
	if (used > peak)
		peak = used;
}

static void account_sub(void *p)
{
	if (p != NULL) {
		size_t n = _msize(p);
		used = n < used ? used - n : 0;
	}
}

void *cas_mem_alloc(size_t n)
{
	void *p = malloc(n);
	account_add(p);
	return p;
}

void *cas_mem_realloc(void *p, size_t n)
{
	size_t old = p ? _msize(p) : 0;
	void *q = realloc(p, n);
	if (q == NULL)
		return NULL;
	// Whether the block moved or not, its old size is replaced by the new one.
	used = old < used ? used - old : 0;
	account_add(q);
	return q;
}

void cas_mem_free(void *p)
{
	account_sub(p);
	free(p);
}

size_t cas_mem_used(void) { return used; }
size_t cas_mem_peak(void) { return peak; }

char *cas_port_read_file(const char *name)
{
	FILE *f = fopen(name, "rb");
	long n;
	char *buf;

	if (!f)
		return NULL;
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (n < 0 || n > 4 * 1024 * 1024) {
		fclose(f);
		return NULL;
	}
	buf = (char *) cas_mem_alloc((size_t) n + 1);
	if (!buf) {
		fclose(f);
		return NULL;
	}
	if (fread(buf, 1, (size_t) n, f) != (size_t) n) {
		cas_mem_free(buf);
		fclose(f);
		return NULL;
	}
	buf[n] = 0;
	fclose(f);
	return buf;
}

uint32_t cas_port_millis(void)
{
	return (uint32_t) GetTickCount64();
}

unsigned cas_port_rand_seed(void)
{
	return (unsigned) time(NULL);
}

static volatile int pending;

int cas_port_interrupt_pending(void) { return pending; }
void cas_port_interrupt_clear(void) { pending = 0; }
void cas_port_interrupt_raise(void) { pending = 1; }
