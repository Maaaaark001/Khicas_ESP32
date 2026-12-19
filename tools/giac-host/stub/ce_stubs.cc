// ESP32-S3 stubs for the last CE-layer symbols giac still references.
// Everything here belongs to the TI screen/keyboard/sheet layer that this project
// does not use: the calculator has its own UI (sim/calc_ui.c) and its own renderer
// (cas_render.c). Defining them lets the link complete so the code size is real.
#include "giacPCH.h"
#include <cstdlib>
#include <streambuf>

namespace {

// my_ostream is typedef'd to std::ostream here, and std::ostream has no default
// constructor: give the error stream a sink that throws the bytes away.
class null_buf : public std::streambuf {
protected:
	int overflow(int c) override { return c; }
};

null_buf s_null_buf;

} // namespace

// giac's tommmath shim declares this with C linkage and calls it on every
// big-integer allocation step; 0 means "not interrupted".
extern "C" int ctrl_c_interrupted(int) { return 0; }

// ESP32_PORT small-object hooks (firmware maps these to PSRAM/alloc_hot).
extern "C" void *giac_small_alloc(size_t n) { return std::malloc(n); }
extern "C" void giac_small_free(void *p) { std::free(p); }

// TI CE screen refresh; the real UI redraws on its own schedule.
// console.h declares it inside extern "C", so it must be defined that way too.
extern "C" void dConsoleRedraw(void) {}

namespace giac {

my_ostream my_cerr(&s_null_buf);

// The spreadsheet functions and _scatterplot now come from kvecteur.cc and
// kmisc.cc because the host build defines WITH_SHEET and WITH_PLOT.

} // namespace giac

namespace xcas {
void *sheetptr = 0;
}

// TI CE console / RTC / keypad
void Console_Disp(int) {}
bool confirm(const char *, const char *, bool) { return false; }
bool freeze = false;
unsigned char kb_Data[8];
unsigned rtc_Minutes = 0, rtc_Seconds = 0;
void inputline(const char *, const char *, std::string &s, bool, int) { s.clear(); }
