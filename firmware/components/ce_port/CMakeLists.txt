# ce_port: the TI CE "operating system" on an ESP32-S3.
#
# KhiCAS is written against the calculator OS (Bdisp_*/os_*/ti_*). This component
# implements that OS on the board so the shell sources under ti-ce-main/src can be
# compiled unchanged. See include/ce_port.h for the layout.
idf_component_register(
  SRCS "ce_screen.c" "ce_input.c" "ce_fs.c" "ce_misc.c" "ce_time.c"
  INCLUDE_DIRS "include"
  # k_defs.h carries the KEY_* codes the shell's key loop compares against.
  PRIV_INCLUDE_DIRS "${CMAKE_CURRENT_LIST_DIR}/../../../ti-ce-main/src"
  REQUIRES driver esp_lcd esp_driver_spi esp_driver_gpio
           esp_driver_uart esp_driver_usb_serial_jtag
           nvs_flash esp_timer fatfs wear_levelling lodepng)
