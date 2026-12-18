/* ce_time.c - wall clock services for the CE port.
 *
 * The ESP32 has no battery-backed RTC, so the clock starts at a fixed date
 * until it is synchronised. It can be set from the host over serial (0x1f +
 * 8-byte Unix epoch), from the serial link used by tools/tests, or from the
 * CE UI time editor. The last synced epoch is persisted in NVS and restored at
 * boot. WiFi/SNTP was archived with the web calculator (archive/wifi-web).
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "nvs.h"
#include "nvs_flash.h"
#include "esp_log.h"

#include "ce_port.h"

static const char *TAG = "ce_time";

static volatile bool s_valid;
static time_t s_last_saved;

/* KhiCAS' RTC registers and boot_GetTime/Date read these. */
extern volatile uint8_t rtc_Seconds, rtc_Minutes, rtc_Hours, rtc_Days, rtc_Months;
extern volatile uint16_t rtc_Years;
extern void ce_rtc_tick(void);

static void save_epoch_to_nvs(time_t epoch)
{
	nvs_handle_t h;
	uint64_t v = (uint64_t) epoch;

	if (nvs_open("ce_time", NVS_READWRITE, &h) != ESP_OK)
		return;
	if (nvs_set_blob(h, "epoch", &v, sizeof v) == ESP_OK)
		nvs_commit(h);
	nvs_close(h);
}

static bool load_epoch_from_nvs(time_t *out)
{
	nvs_handle_t h;
	uint64_t v = 0;
	size_t len = sizeof v;
	bool ok = false;

	if (nvs_open("ce_time", NVS_READONLY, &h) != ESP_OK)
		return false;
	if (nvs_get_blob(h, "epoch", &v, &len) == ESP_OK && len == sizeof v && v > 1577836800ULL) {
		*out = (time_t) v;
		ok = true;
	}
	nvs_close(h);
	return ok;
}

void ce_time_set_epoch(time_t epoch)
{
	struct timeval tv = { .tv_sec = epoch, .tv_usec = 0 };

	if (epoch <= 0)
		return;
	settimeofday(&tv, NULL);
	s_valid = true;
	s_last_saved = epoch;
	save_epoch_to_nvs(epoch);
	ce_rtc_tick();
}

time_t ce_time_get_epoch(void) { return time(NULL); }
bool ce_time_is_valid(void) { return s_valid; }

static void rtc_task(void *arg)
{
	(void) arg;
	for (;;) {
		ce_rtc_tick();
		time_t now = time(NULL);
		if (s_valid && now - s_last_saved >= 60 && now > 1577836800) {
			s_last_saved = now;
			save_epoch_to_nvs(now);
		}
		vTaskDelay(pdMS_TO_TICKS(1000));
	}
}

esp_err_t ce_time_init(void)
{
	/* Default local zone: China Standard Time. Epoch values are UTC; localtime
	 * calls in boot_GetTime/Date and the UI honour this. */
	setenv("TZ", "CST-8", 1);
	tzset();

	time_t saved = 0;
	if (load_epoch_from_nvs(&saved)) {
		struct timeval tv = { .tv_sec = saved, .tv_usec = 0 };
		settimeofday(&tv, NULL);
		s_valid = true;
		s_last_saved = saved;
		ESP_LOGI(TAG, "restored clock from NVS");
	} else {
		/* Deterministic pre-sync clock: 2026-01-01 00:00 local. */
		struct tm t = {0};
		t.tm_year = 126;
		t.tm_mon = 0;
		t.tm_mday = 1;
		t.tm_hour = 0;
		t.tm_min = 0;
		t.tm_sec = 0;
		t.tm_isdst = -1;
		struct timeval tv = { .tv_sec = mktime(&t), .tv_usec = 0 };
		settimeofday(&tv, NULL);
		s_valid = false;
	}
	ce_rtc_tick();
	xTaskCreatePinnedToCore(rtc_task, "rtc", 3072, NULL, 2, NULL, 0);
	return ESP_OK;
}
