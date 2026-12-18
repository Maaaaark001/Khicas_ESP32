# Archived: WiFi / Web calculator (v0.2.0, 2026-12-18)

This folder preserves the complete SoftAP web calculator feature that was removed
from the firmware on 2026-12-18.  It was archived (not deleted) at the user's
request after the backlight flicker was traced to WiFi current pulses: with WiFi
off the screen is stable, with WiFi on the whole backlight fluctuated.

Contents:
- firmware/components/ce_web/      ESP-IDF component (SoftAP/STA, HTTP API 80, WebSocket 81, upload, OTA, embedded gzip page)
- tools/build_web_assets.py       gzip index.html -> web_assets.c generator
- tools/test_web_calc.py          host-side HTTP/WS smoke test (join Calc-AP)
- docs/web-calculator.md          protocol/API/partition notes
- logs/ui_wifi.png                old WiFi UI screen

To restore:
1. Move firmware/components/ce_web back under firmware/components/.
2. Add `ce_web` to firmware/main/CMakeLists.txt REQUIRES and call ce_web_start()
   from app_main after ce_ui_splash_begin(); restore the splash progress steps.
3. Restore the ce_net_status_t API/handlers, WiFi app/icon/settings row and
   `ce_ui_set_net_handlers()` calls in ce_ui.c/ce_ui.h (the archived source is
   the 2026-12-18 open-AP version; see git history or this folder's docs).
4. Re-enable the WiFi/HTTPD settings in sdkconfig.defaults/sdkconfig and keep
   the dual-OTA partition table (partitions.csv currently still has it).
5. Restore docs/web-calculator.md and its docs/README.md link if desired.

Known reason not restored in v0.3.0: WiFi transmit bursts make the backlight
flicker on this board's power supply; the web feature worked in software but
the radio was not usable with the current supply.  SPI 80 MHz was NOT the cause
of the flicker; ST7789 80 MHz is used again after WiFi removal.
