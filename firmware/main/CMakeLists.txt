# The board is a KhiCAS calculator: ce_port implements the CE operating system
# (screen, keys, AppVars) and khicas is the shell plus the giac kernel. KhiCAS
# is the only engine; the old Eigenmath app lives in archive/eigenmath/.
idf_component_register(
    SRCS "app_main.c"
    INCLUDE_DIRS "."
    REQUIRES ce_port khicas nvs_flash esp_timer esp_driver_uart esp_driver_usb_serial_jtag
             esp_lcd esp_driver_spi esp_driver_gpio fatfs wear_levelling
)