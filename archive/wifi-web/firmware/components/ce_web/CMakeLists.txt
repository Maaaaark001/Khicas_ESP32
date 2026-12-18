# ce_web: WiFi SoftAP/STA, HTTP server, WebSocket screen mirror and OTA.
idf_component_register(
  SRCS "ce_web.c" "web_assets.c"
  INCLUDE_DIRS "include"
  REQUIRES ce_port ce_ui esp_wifi esp_netif esp_http_server esp_event
           nvs_flash app_update esp_timer esp_partition lwip driver)
