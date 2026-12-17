// cas_port_esp.c - cas_port implementation for ESP32-S3 (PSRAM-backed heap).
#include "cas_port.h"

#include <stdio.h>
#include <string.h>

#include "esp_heap_caps.h"
#include "esp_random.h"
#include "esp_timer.h"
#include "esp_log.h"

#define CAS_ALLOC_CAPS (MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT)

static const char *TAG = "cas_port";
static size_t used, peak;

// Accounting uses the allocator's own size (header included) on every path, so
// realloc and free keep the running total exact instead of only ever adding.
static void account_add(void *p)
{
	if (p == NULL)
		return;
	used += heap_caps_get_allocated_size(p);
	if (used > peak)
		peak = used;
}

static void account_sub(void *p)
{
	if (p == NULL)
		return;
	size_t n = heap_caps_get_allocated_size(p);
	used = n < used ? used - n : 0;
}

void *cas_mem_alloc(size_t n)
{
	void *p = heap_caps_malloc(n, CAS_ALLOC_CAPS);
	if (p == NULL)
		p = heap_caps_malloc(n, MALLOC_CAP_8BIT); // fall back to internal RAM
	account_add(p);
	return p;
}

void *cas_mem_realloc(void *p, size_t n)
{
	size_t old = p ? heap_caps_get_allocated_size(p) : 0;
	void *q = heap_caps_realloc(p, n, CAS_ALLOC_CAPS);
	if (q == NULL)
		q = heap_caps_realloc(p, n, MALLOC_CAP_8BIT);
	if (q == NULL)
		return NULL;
	if (q != p) {
		used = old < used ? used - old : 0;
		account_add(q);
	} else {
		// Same block: adjust by the size difference so the total stays exact.
		size_t now = heap_caps_get_allocated_size(q);
		used = now >= old ? used + (now - old) : (old - now < used ? used - (old - now) : 0);
		if (used > peak)
			peak = used;
	}
	return q;
}

void cas_mem_free(void *p)
{
	account_sub(p);
	heap_caps_free(p);
}

size_t cas_mem_used(void) { return used; }
size_t cas_mem_peak(void) { return peak; }

char *cas_port_read_file(const char *name)
{
	// Scripts and demos live on the storage partition; wired up when littlefs lands.
	FILE *f = fopen(name, "rb");
	long n;
	char *buf;

	if (!f) {
		ESP_LOGW(TAG, "cannot open %s", name);
		return NULL;
	}
	fseek(f, 0, SEEK_END);
	n = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (n < 0 || n > 512 * 1024) {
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
	return (uint32_t) (esp_timer_get_time() / 1000);
}

unsigned cas_port_rand_seed(void)
{
	return esp_random();
}

static volatile int pending;

int cas_port_interrupt_pending(void) { return pending; }
void cas_port_interrupt_clear(void) { pending = 0; }
void cas_port_interrupt_raise(void) { pending = 1; }
