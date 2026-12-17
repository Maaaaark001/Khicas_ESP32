// app_main.c - boot sequence: the board is a KhiCAS calculator, nothing else.
//
//   1. NVS
//   2. the CE screen: SPI2 + ST7789 in 320x240 landscape, palette VRAM in PSRAM
//   3. the FATFS partition the AppVars live in
//   4. the serial key feed (the board has no physical keypad yet)
//   5. KhiCAS itself: giac plus its own console, on core 1
#include <stdio.h>

#include "esp_heap_caps.h"
#include "esp_log.h"
#include "nvs_flash.h"

#include "ce_port.h"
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

	khicas_start();
}