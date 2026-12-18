/* ce_misc.c - the small CE services: formatted output, floats, flags, clock.
 *
 * None of these need hardware; they exist so the shell links and behaves.
 */
#include <stdio.h>
#include <stdarg.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>

#include "esp_timer.h"
#include "esp_system.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "ce_port.h"
#include "ti/sprintf.h"
#include "ti/real.h"
#include "ti/info.h"
#include "ti/flags.h"
#include "ti/vars.h"
#include "sys/rtc.h"

/* --- formatted output: the CE bootcode has its own, newlib's is better ----- */

int boot_vsprintf(char *buffer, const char *format, va_list va)
{
	return vsprintf(buffer, format, va);
}

int boot_sprintf(char *buffer, const char *format, ...)
{
	va_list va;
	int n;

	va_start(va, format);
	n = vsprintf(buffer, format, va);
	va_end(va);
	return n;
}

int boot_vsnprintf(char *buffer, size_t count, const char *format, va_list va)
{
	return vsnprintf(buffer, count, format, va);
}

int boot_snprintf(char *buffer, size_t count, const char *format, ...)
{
	va_list va;
	int n;

	va_start(va, format);
	n = vsnprintf(buffer, count, format, va);
	va_end(va);
	return n;
}

char *boot_aprintf(const char *format, ...)
{
	va_list va;
	char *out = NULL;
	int n;

	va_start(va, format);
	n = vasprintf(&out, format, va);
	va_end(va);
	return n < 0 ? NULL : out;
}

/* --- real_t: the CE float is sign + base-10 exponent + 7 BCD bytes ---------
 *
 * KhiCAS uses this only to print and to convert continued-fraction results, so
 * a double round trip is enough and keeps the code short. The 7-byte mantissa
 * caps the precision at 14 digits, which is exactly what the format can hold.
 */
float os_RealToFloat(const real_t *arg)
{
	double v = 0.0;

	if (arg == NULL)
		return 0.0f;
	for (int i = 0; i < 7; i++) {
		uint8_t b = arg->mant[i];

		v = v * 100.0 + (b >> 4) * 10 + (b & 15);
	}
	/* 7 BCD bytes = 14 digits, value = 0.mantissa * 10^exp. */
	v *= __builtin_pow(10.0, (double) arg->exp - 14.0);
	return (float) (arg->sign ? -v : v);
}

real_t os_FloatToReal(float f)
{
	real_t r;
	double v = f;
	int exp10 = 0;

	memset(&r, 0, sizeof r);
	r.sign = v < 0;
	if (v < 0)
		v = -v;
	if (v != 0.0) {
		while (v >= 1.0) { v /= 10.0; exp10++; }
		while (v < 0.1) { v *= 10.0; exp10--; }
		/* v is now in [0.1, 1) and the format stores it as 0.ddddddd * 10^exp. */
		r.exp = (int8_t) exp10;
	}
	for (int i = 0; i < 7; i++) {
		v *= 100.0;
		int d = (int) v;

		if (d < 0) d = 0;
		if (d > 99) d = 99;
		r.mant[i] = (uint8_t) (((d / 10) << 4) | (d % 10));
		v -= d;
	}
	return r;
}

real_t os_RealCopy(const real_t *src)
{
	real_t r;

	if (src == NULL) {
		memset(&r, 0, sizeof r);
		return r;
	}
	return *src;
}

#define REAL_BINOP(name, expr) \
	real_t name(const real_t *a, const real_t *b) { \
		double x = os_RealToFloat(a), y = os_RealToFloat(b); \
		return os_FloatToReal((float) (expr)); \
	}

REAL_BINOP(os_RealAdd, x + y)
REAL_BINOP(os_RealSub, x - y)
REAL_BINOP(os_RealMul, x * y)
REAL_BINOP(os_RealDiv, y == 0.0 ? 0.0 : x / y)

real_t os_RealInv(const real_t *a)
{
	double x = os_RealToFloat(a);

	return os_FloatToReal((float) (x == 0.0 ? 0.0 : 1.0 / x));
}

real_t os_RealNeg(const real_t *a)
{
	real_t r = os_RealCopy(a);

	r.sign = !r.sign;
	return r;
}

real_t os_RealAbs(const real_t *a)
{
	real_t r = os_RealCopy(a);

	r.sign = 0;
	return r;
}

real_t os_Int24ToReal(int24_t v) { return os_FloatToReal((float) v); }
int24_t os_RealToInt24(const real_t *a) { return (int24_t) os_RealToFloat(a); }

/* --- OS flags -------------------------------------------------------------
 *
 * The CE flag API packs a group index in the high byte and a bit mask in the low
 * byte (see OS_FLAG_ID in ti/flags.h). A byte array is the whole implementation.
 */
static uint8_t s_flags[128];

void os_SetFlagByte(int offset, uint8_t set)
{
	if (offset >= 0 && offset < (int) sizeof s_flags)
		s_flags[offset] |= set;
}

uint8_t os_GetFlagByte(int offset)
{
	if (offset >= 0 && offset < (int) sizeof s_flags)
		return s_flags[offset];
	return 0;
}

int os_TestFlagBits(uint16_t offset_pattern)
{
	int offset = (offset_pattern >> 8) & 0xFF;
	uint8_t bits = (uint8_t) (offset_pattern & 0xFF);

	return (os_GetFlagByte(offset) & bits) != 0;
}

bool os_TestFlagBitsFast(uint16_t offset_pattern)
{
	return os_TestFlagBits(offset_pattern) != 0;
}

void os_SetFlagBits(int16_t offset_pattern)
{
	os_SetFlagByte((offset_pattern >> 8) & 0xFF, (uint8_t) (offset_pattern & 0xFF));
}

void os_ResetFlagBits(int16_t offset_pattern)
{
	int offset = (offset_pattern >> 8) & 0xFF;

	if (offset >= 0 && offset < (int) sizeof s_flags)
		s_flags[offset] &= (uint8_t) ~(offset_pattern & 0xFF);
}

/* --- clock ---------------------------------------------------------------- */

/* millis() and os_wait_1ms() come from the shell (k_csdk.c:370); only the
 * primitive it sleeps on belongs to the platform. */
void msleep(unsigned ms)
{
	if (ms > 0)
		vTaskDelay(pdMS_TO_TICKS(ms));
}

void boot_GetTime(uint8_t *seconds, uint8_t *minutes, uint8_t *hours)
{
	time_t now = time(NULL);
	struct tm t;

	localtime_r(&now, &t);
	if (seconds) *seconds = (uint8_t) t.tm_sec;
	if (minutes) *minutes = (uint8_t) t.tm_min;
	if (hours) *hours = (uint8_t) t.tm_hour;
}

void boot_SetTime(uint8_t seconds, uint8_t minutes, uint8_t hours)
{
	time_t now = time(NULL);
	struct tm t;

	localtime_r(&now, &t);
	if (seconds < 60) t.tm_sec = seconds;
	if (minutes < 60) t.tm_min = minutes;
	if (hours < 24) t.tm_hour = hours;
	ce_time_set_epoch(mktime(&t));
}

void boot_GetDate(uint8_t *day, uint8_t *month, uint16_t *year)
{
	time_t now = time(NULL);
	struct tm t;

	localtime_r(&now, &t);
	if (day) *day = (uint8_t) t.tm_mday;
	if (month) *month = (uint8_t) (t.tm_mon + 1);
	if (year) *year = (uint16_t) (t.tm_year + 1900);
}

void boot_SetDate(uint8_t day, uint8_t month, uint16_t year)
{
	time_t now = time(NULL);
	struct tm t;

	localtime_r(&now, &t);
	if (day >= 1 && day <= 31) t.tm_mday = day;
	if (month >= 1 && month <= 12) t.tm_mon = month - 1;
	if (year >= 2000 && year <= 2100) t.tm_year = year - 1900;
	t.tm_isdst = -1;
	ce_time_set_epoch(mktime(&t));
}

/* --- system info ---------------------------------------------------------- */

/* KhiCAS refuses to start on OS 5.8.5 and later (main.cc:1229: "please do not
 * remove this check, it's here for TI" - that release blocks third-party apps).
 * Report the last version before the gate, 5.8.4, so the shell takes its normal
 * path; hardwareType 0 is a TI84+CE, the model this shell is built for. */
static const system_info_t s_info = {
	.hardwareType = 0,
	.osMajorVersion = 5,
	.osMinorVersion = 8,
	.osRevisionVersion = 4,
};

const system_info_t *os_GetSystemInfo(void) { return &s_info; }

uint8_t boot_GetBootMajorVer(void) { return 5; }
uint8_t boot_GetBootMinorVer(void) { return 8; }
uint8_t boot_GetHardwareVer(void) { return 0; }
uint8_t boot_GetHardwareVerLetter(void) { return 0; }

/* --- real-time clock registers ------------------------------------------- */

/* The shell reads these names directly, as it did on the CE where they were
 * memory-mapped registers the OS kept current. Here they are ordinary
 * variables refreshed once a second by ce_rtc_tick(). */
volatile uint8_t rtc_Seconds;
volatile uint8_t rtc_Minutes;
volatile uint8_t rtc_Hours;
volatile uint8_t rtc_Days;
volatile uint8_t rtc_Months;
volatile uint16_t rtc_Years;
rtc_time_t rtc_Time;

/* Called once a second by ce_time.c's tick task. */
void ce_rtc_tick(void)
{
	time_t now = time(NULL);
	struct tm t;

	localtime_r(&now, &t);
	rtc_Seconds = (uint8_t) t.tm_sec;
	rtc_Minutes = (uint8_t) t.tm_min;
	rtc_Hours = (uint8_t) t.tm_hour;
	rtc_Days = (uint8_t) t.tm_mday;
	rtc_Months = (uint8_t) (t.tm_mon + 1);
	rtc_Years = (uint16_t) (t.tm_year + 1900);
	rtc_Time.seconds = rtc_Seconds;
	rtc_Time.minutes = rtc_Minutes;
	rtc_Time.hours = rtc_Hours;
	rtc_Time.day = rtc_Days;
	rtc_Time.month = rtc_Months;
	rtc_Time.year = rtc_Years;
}

/* --- power and battery ---------------------------------------------------- */

/* There is no soft-off on this board: blanking the panel is what the shell's
 * "turn off" looks like, and waking restores it. */
void boot_TurnOff(void) { ce_screen_backlight(0); }
void boot_TurnOffNoDelay(void) { ce_screen_backlight(0); }
void boot_TurnOn(void) { ce_screen_backlight(1); }

/* KhiCAS draws a battery gauge in its status bar; report a healthy pack. */
uint8_t boot_GetBatteryStatus(void) { return 4; }

/* --- misc ---------------------------------------------------------------- */

/* The shell reads equations (y1..y9) from the OS symbol table. Nothing here
 * stores them, so report "no such equation". */
equ_t *os_GetEquationData(const char *name, int *archived)
{
	(void) name;
	if (archived != NULL)
		*archived = 0;
	return NULL;
}

/* Writing equations back to the OS (y1..y9) is not supported; the shell only
 * uses the result to decide whether to show an error. */
int os_CreateEquation(const char *name, const equ_t *data)
{
	(void) name;
	(void) data;
	return 1;
}

/* Matrices live in the OS symbol table on the CE. The shell only reaches these
 * when the user imports a TI matrix; report "not found" (the shell shows an
 * empty list). */
int os_GetMatrixDims(const char *name, int *rows, int *cols)
{
	(void) name;
	if (rows != NULL)
		*rows = 0;
	if (cols != NULL)
		*cols = 0;
	return 1;
}

int os_GetMatrixElement(const char *name, int row, int col, real_t *value)
{
	(void) name;
	(void) row;
	(void) col;
	if (value != NULL)
		*value = os_FloatToReal(0.0f);
	return 1;
}
