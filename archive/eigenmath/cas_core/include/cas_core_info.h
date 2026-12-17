// cas_core_info.h - small query surface over the engine's private state.
#pragma once

#ifdef __cplusplus
extern "C" {
#endif

int cas_atom_bytes(void); // sizeof(struct atom) on the target (16 on ESP32-S3, 24 on PC)
int cas_pool_bytes(void); // bytes currently committed to the atom pool
int cas_pool_atoms(void); // atoms currently committed

#ifdef __cplusplus
}
#endif
