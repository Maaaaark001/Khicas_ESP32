/* ce_web.h - WiFi SoftAP/STA, HTTP server, WebSocket screen mirror and OTA. */
#ifndef CE_WEB_H
#define CE_WEB_H

#include <stdbool.h>
#include <stdint.h>
#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

esp_err_t ce_web_start(void);
void ce_web_toggle_mode(void);
const char *ce_web_version(void);

#ifdef __cplusplus
}
#endif
#endif
