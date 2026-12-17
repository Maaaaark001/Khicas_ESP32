// PORT: facts about the engine that the application layer needs but cannot see
// from outside the CAS component (the struct layout is private to defs.h).
//
// defs.h is force-included by the component's build flags, and it has no include
// guard, so this file must not include it again.
#include "cas_core_info.h"

int cas_atom_bytes(void)
{
	return (int) sizeof(struct atom);
}

int cas_pool_bytes(void)
{
	return block_count * BLOCKSIZE * (int) sizeof(struct atom);
}

int cas_pool_atoms(void)
{
	return block_count * BLOCKSIZE;
}
