/* sys/util.h - ESP32 replacement for the CE utility header.
 *
 * The CE version declares its own random()/srandom() plus the bootcode's
 * turn-off/on and battery calls. newlib already has random(), so this header
 * only carries what the shell actually uses.
 */
#ifndef SYS_UTIL_H
#define SYS_UTIL_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Power: the board stays on, so these only blank and restore the panel. */
void boot_TurnOff(void);
void boot_TurnOn(void);
void boot_TurnOffNoDelay(void);

/* Battery: report a full pack; KhiCAS shows it in the status bar. */
uint8_t boot_GetBatteryStatus(void);

#ifdef __cplusplus
}
#endif

#endif
