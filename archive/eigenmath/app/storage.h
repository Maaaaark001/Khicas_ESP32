// storage.h - the calculator's flash disk.
//
// One FATFS partition ("storage", about 12 MB) is mounted at /storage at boot.
// File access for the UI goes through the ui_fs_* functions in sim/ui_apps.h;
// this header only exposes the mount call and the root path to the rest of main/.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

#define STORAGE_ROOT "/storage"

// Mounts the partition, formatting it the first time (mount failure => format).
// Returns 0 on success, -1 when the disk is unavailable.
int storage_init(void);

#ifdef __cplusplus
}
#endif
