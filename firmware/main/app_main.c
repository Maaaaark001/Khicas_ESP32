// app_main.c - boot: screen/OS -> time -> UI -> splash -> launcher.
//
// KhiCAS runs on core 1; the launcher and screen refresh stay on core 0.
// Quitting KhiCAS (KEY_CTRL_QUIT) returns to the launcher instead of parking
// the task forever.  WiFi/web was archived (see archive/wifi-web) because its
// transmit bursts caused backlight flicker on this power supply.
#include <stdio.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs_flash.h"

#include "ce_port.h"
#include "ce_ui.h"
#include "khicas.h"

static const char *TAG = "app";

void app_main(void)
{
	esp_err_t err = nvs_flash_init();
	if (err == ESP_ERR_NVS_NO_FREE_PAGES || err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
		nvs_flash_erase();
		err = nvs_flash_init();
	}
	if (err != ESP_OK)
		ESP_LOGW(TAG, "nvs init failed: %s", esp_err_to_name(err));

	ESP_LOGI(TAG, "PSRAM free: %u KB, internal free: %u KB",
	         (unsigned) (heap_caps_get_free_size(MALLOC_CAP_SPIRAM) / 1024),
	         (unsigned) (heap_caps_get_free_size(MALLOC_CAP_INTERNAL) / 1024));

	if (ce_screen_init() != ESP_OK) {
		ESP_LOGE(TAG, "no screen; halting");
		return;
	}
	if (ce_fs_init() != ESP_OK)
		ESP_LOGW(TAG, "no flash disk; sessions will not persist");

	ce_input_init();
	ce_input_start();

	if (ce_time_init() != ESP_OK)
		ESP_LOGW(TAG, "clock init failed");

	if (ce_ui_init() != ESP_OK)
		ESP_LOGW(TAG, "UI init failed");
	/* Reserve KhiCAS's 32 KB internal stack while the heap is still whole. */
	khicas_init();

	ce_ui_splash_begin();
	ce_ui_splash_progress(30, "Loading KhiCAS core...");
	ce_ui_splash_progress(70, "Preparing workspace...");
	ce_ui_splash_finish();

	for (;;) {
		ce_ui_set_khicas_active(false);
		ce_ui_launcher_run();

		ce_ui_set_khicas_active(true);
		const char *script = ce_ui_take_launch_script();
		if (script != NULL)
			khicas_start_script(script);
		else
			khicas_start();
		uint32_t tick = 0;
		while (khicas_is_running()) {
			vTaskDelay(pdMS_TO_TICKS(1000));
			/* Cheap dirty-band refresh so the status-bar clock stays live while
			 * the calculator is idle. */
			ce_screen_flush();
			(void) tick;
		}
		/* KhiCAS writes its session into the in-RAM AppVar cache; persist it
		 * before the launcher can inspect /storage or the user powers off. */
		ce_fs_flush_all();
		ce_ui_set_khicas_active(false);
		ESP_LOGI(TAG, "KhiCAS closed; returning to launcher");
	}
}
