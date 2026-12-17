/* ti/ui.h - ESP32 replacement for the CE user-interface routines.
 *
 * The status bar and run indicator are drawn by the KhiCAS shell itself
 * (k_csdk.c calls os_fill_rect), so these are no-ops apart from the backlight
 * and the brightness register.
 */
#ifndef TI_UI_H
#define TI_UI_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define tiflags

void boot_ClearVRAM(void);
void os_RunIndicOn(void);
void os_RunIndicOff(void);
void os_DrawStatusBar(void);
void os_ForceCmdNoChar(void);
void os_ClrLCD(void);
void os_ClrLCDFull(void);
void os_HomeUp(void);
void os_DisableCursor(void);
void os_EnableCursor(void);
uint8_t os_GetContrast(void);
void os_SetContrast(uint8_t contrast);
uint8_t os_GetBrightness(void);
void os_SetBrightness(uint8_t brightness);
void os_WaitNoKey(void);
void os_WaitKey(void);

#ifdef __cplusplus
}
#endif

#endif
