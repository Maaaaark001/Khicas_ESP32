// ui_esp.h - the device screen: ST7789 panel plus the portable UI task.
#pragma once

#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

// Brings up SPI2 + the ST7789, draws a colour-bar self test, then starts the UI task.
// Safe to call once, after cas_runtime_init() and cas_service_start().
void ui_esp_start(void);

// Feeds one byte from the serial console. Returns true when the byte was consumed
// as a key press (the console then skips its own line editor).
bool ui_esp_serial_key(int ch);

// The live RGB565 framebuffer, or NULL before the panel is up. Used by :fb.
const uint16_t *ui_esp_framebuffer(void);

// True while serial bytes are routed to the screen instead of the REPL.
bool ui_esp_serial_active(void);

// Paints red/green/blue bars for 2.5 s over whatever the UI is showing. Used to
// check colours and orientation without reflashing.
void ui_esp_test_pattern(int hold_ms);

// Hands the panel back to the UI.
void ui_esp_clear_pattern(void);

// The ST7789 handle (an esp_lcd_panel_handle_t), or NULL before the panel is up.
// The CE port adopts it so KhiCAS can draw without opening a second SPI device.
void *ui_esp_panel(void);

// Stops drawing and gives up the panel for good. The UI task keeps running the
// key path so the console still works; call before starting KhiCAS.
void ui_esp_release_screen(void);

#ifdef __cplusplus
}
#endif
