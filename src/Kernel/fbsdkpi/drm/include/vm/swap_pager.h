// SPDX-License-Identifier: MIT
// FreeBSD's vm/swap_pager.h: how much graphics memory can still be moved to pageable memory, see
// pd_drm_shmem.c. i915 lets go of buffers in use only when this is not zero
#pragma once
void pd_shmem_swap_status(int *total, int *used);

static inline void
swap_pager_status(int *total, int *used)
{
	pd_shmem_swap_status(total, used);
}
