/* sys/rtc.h - ESP32 replacement for the CE real-time clock.
 *
 * On the CE these are memory-mapped registers the OS keeps updated. Here they
 * are ordinary variables that a small task refreshes from the system clock, so
 * the shell can read them the same way it always did.
 */
#ifndef SYS_RTC_H
#define SYS_RTC_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
	uint8_t seconds;
	uint8_t minutes;
	uint8_t hours;
	uint8_t day;
	uint8_t month;
	uint16_t year;
} rtc_time_t;

extern rtc_time_t rtc_Time;

/* The register names the CE code reads directly. */
extern volatile uint8_t rtc_Seconds;
extern volatile uint8_t rtc_Minutes;
extern volatile uint8_t rtc_Hours;
extern volatile uint8_t rtc_Days;
extern volatile uint8_t rtc_Months;
extern volatile uint16_t rtc_Years;

void boot_GetTime(uint8_t *seconds, uint8_t *minutes, uint8_t *hours);
void boot_SetTime(uint8_t seconds, uint8_t minutes, uint8_t hours);
void boot_GetDate(uint8_t *day, uint8_t *month, uint16_t *year);
void boot_SetDate(uint8_t day, uint8_t month, uint16_t year);

/* Refresh the shadow registers from the system clock; call once a second. */
void ce_rtc_tick(void);

#ifdef __cplusplus
}
#endif

#endif
