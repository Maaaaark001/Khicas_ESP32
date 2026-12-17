/* khicas_stubs.cc - the last few symbols giac and the shell expect.
 *
 * giac was written against a calculator that has a screen, a keypad and a
 * spreadsheet; the parts of that surface it still references even in a
 * headless build are defined here. Nothing in this file draws anything.
 */
#include "giacPCH.h"
#include <streambuf>
#include <cstdio>
#include <cstdlib>
#include <new>

#include "esp_heap_caps.h"

/* --- allocation ----------------------------------------------------------
 *
 * giac allocates every gen/vecteur with new. The internal SRAM has to stay
 * free for DMA buffers and task stacks, and the atom pool already lives in
 * PSRAM, so giac's objects go there too. These are strong symbols and apply to
 * the whole firmware; anything that truly needs internal RAM asks for it
 * through heap_caps_* instead of new.
 *
 * Hot objects (<= 4 KB: gen 16 B, ref_vecteur 16 B, ref_symbolic 32/36 B,
 * ref_complex 40 B, ref_eqwdata 64 B) are the most pointer-chased data in the
 * engine. They go to internal SRAM while at least INTERNAL_RESERVE bytes stay
 * free for task stacks, the SPI band and lodepng's scratch buffers; once the
 * reserve is reached (or the block is large) they fall back to PSRAM.
 */
#define HOT_MAX 4096
#define INTERNAL_RESERVE (64 * 1024)

static void *alloc_hot(size_t n)
{
	void *p;

	if (n > 0 && n <= HOT_MAX) {
		size_t avail = heap_caps_get_free_size(MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);

		if (avail > n + INTERNAL_RESERVE) {
			p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
			if (p != NULL)
				return p;
		}
	}
	p = heap_caps_malloc(n, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
	if (p == NULL)
		p = heap_caps_malloc(n, MALLOC_CAP_INTERNAL | MALLOC_CAP_8BIT);
	/* -fno-exceptions: a failed allocation returns null and giac's own oom
	 * path (gen_oom / ctrl_c) reports it instead of an uncaught bad_alloc. */
	return p;
}

void *operator new(size_t n) { return alloc_hot(n); }

void *operator new[](size_t n) { return alloc_hot(n); }

/* giac's small-object allocator (ALLOCSMALL) falls back to malloc() for
 * sizes the four CE pools don't cover. Route that through the same hot path. */
extern "C" void *giac_small_alloc(size_t n) { return alloc_hot(n); }

extern "C" void giac_small_free(void *p) { heap_caps_free(p); }
void operator delete(void *p) noexcept { heap_caps_free(p); }
void operator delete[](void *p) noexcept { heap_caps_free(p); }
void operator delete(void *p, size_t) noexcept { heap_caps_free(p); }
void operator delete[](void *p, size_t) noexcept { heap_caps_free(p); }

namespace {

/* my_ostream is a typedef of std::ostream here and std::ostream has no default
 * constructor: give giac's error stream a sink that discards the bytes. */
class null_buf : public std::streambuf {
protected:
	int overflow(int c) override { return c; }
};

null_buf s_null_buf;

} // namespace

/* giac's tommath shim calls this on every big-integer step; 0 = not interrupted. */
extern "C" int ctrl_c_interrupted(int) { return 0; }

/* TI CE screen refresh; this port redraws on its own schedule. */
extern "C" void dConsoleRedraw(void) {}

namespace giac {

my_ostream my_cerr(&s_null_buf);

/* The spreadsheet symbols (extractmatricefromsheet/iscell/
 * makespreadsheetmatrice/printcell/xcas::sheetptr) used to be stubbed here
 * while WITH_SHEET was off; the build now defines WITH_SHEET and gets the
 * real implementations from kvecteur.cc/kdisplay.cc. */

} // namespace giac
