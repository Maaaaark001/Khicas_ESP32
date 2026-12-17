/* ti/info.h - ESP32 replacement: the board has no TI bootcode, so the version
 * numbers are fixed values that mean "the shell may assume a CE-class device". */
#ifndef TI_INFO_H
#define TI_INFO_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

uint8_t boot_GetBootMajorVer(void);
uint8_t boot_GetBootMinorVer(void);
uint8_t boot_GetHardwareVer(void);
uint8_t boot_GetHardwareVerLetter(void);

typedef struct {
	uint8_t hardwareType;
	uint8_t osMajorVersion;
	uint8_t osMinorVersion;
	uint8_t osRevisionVersion;
} system_info_t;

const system_info_t *os_GetSystemInfo(void);

#ifdef __cplusplus
}
#endif

#endif
