/* sys/lcd.h - ESP32-S3 replacement for the TI CE LCD controller header.
 *
 * The CE shell and KhiCAS's graphic.c address the screen as one flat 8-bit
 * palette buffer (lcd_Ram, 320x240 bytes) and then program the PL111 controller
 * through lcd_Control. On this board the "controller" is an ST7789 behind SPI,
 * so lcd_Ram points at an ordinary RAM buffer and lcd_Control is a variable the
 * panel task watches: 8 bpp means "expand the palette buffer to RGB565 and send
 * it", anything else is ignored.
 *
 * Sizes and offsets are kept identical to the real header so that code written
 * against it (graphic.c, k_csdk.c) needs no changes.
 */
#ifndef SYS_LCD_H
#define SYS_LCD_H

#include <stdint.h>
#include "ce_types.h"

#ifdef __cplusplus
extern "C" {
#endif

/* The panel is driven from ce_screen.c; these are the only two symbols the CE
 * code touches directly. */
/* Filled in by ce_screen_init(): the CE code addresses these as if they were
 * memory-mapped registers, but here they point at PSRAM buffers. */
extern uint8_t *lcd_Ram;              /* 320*240 bytes, 8 bpp palette indices */
extern uint16_t *lcd_Palette;         /* 256 entries, RGB565 */
extern volatile uint32_t lcd_Control; /* written by the shell; see LCD_CTRL_8BPP */

#define LCD_WIDTH    (320)
#define LCD_HEIGHT   (240)
#define LCD_SIZE     (LCD_WIDTH * LCD_HEIGHT * 2)
#define LCD_SIZE_8BPP (LCD_WIDTH * LCD_HEIGHT)

/* The value KhiCAS writes after boot_TurnOn: PL111 control word for 8 bpp. */
#define LCD_CTRL_8BPP 0x927u

/* The CE code also pokes these registers by name; keep them as plain variables
 * so that a write is harmless instead of a fault. */
extern volatile uint32_t lcd_Timing0, lcd_Timing1, lcd_Timing2, lcd_Timing3;
extern volatile uint32_t lcd_UpBase, lcd_LpBase;
extern volatile uint8_t lcd_EnableInt, lcd_IntStatus, lcd_IntStatusMasked;

#ifdef __cplusplus
}
#endif

#endif
