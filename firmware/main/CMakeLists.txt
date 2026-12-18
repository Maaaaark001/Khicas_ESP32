# ce_port implements the CE OS (screen, keys, time, AppVars), ce_ui the
# launcher/settings and khicas the CAS engine.  WiFi/web is archived under
# archive/wifi-web.
idf_component_register(
    SRCS "app_main.c"
    INCLUDE_DIRS "."
    REQUIRES ce_port ce_ui khicas nvs_flash esp_timer esp_driver_uart
             esp_driver_usb_serial_jtag esp_lcd esp_driver_spi esp_driver_gpio
             fatfs wear_levelling
)
