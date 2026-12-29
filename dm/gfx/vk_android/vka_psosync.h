// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include "../nvn/dmsh_abi_vk.h"

// A single invocation that writes a buffer: a counter set to its start, or arguments made for a later indirect dispatch or draw. Such a dispatch is not left out while its pipeline is made
// (DM_VK_CS_ASYNC): what reads the buffer afterwards would find the last frame's numbers. Only a direct dispatch has a known group count here. Ported from Banana Native 1d2386f3 (GPL),
// there from Peanuts Native adf6bdaf and ea79f6a3 (GPL; Filip Michalski and X0L0)
static inline int vkps_single_buffer_writer(const dmsh_vk_entry *e, const dmsh_vk_bind *b, int x, int y, int z, uint64_t indirect) {
    if (indirect || x != 1 || y != 1 || z != 1 || e->local[0] != 1 || e->local[1] != 1 || e->local[2] != 1) return 0;
    enum { VKPS_STORAGE_TEXEL_BUFFER = 5 };   // VkDescriptorType in dmsh_vk_bind.desc
    for (unsigned i = 0; i < e->bind_count; i++)
        if ((b[i].flags & DMSH_VK_BF_RW) && (b[i].kind == DMSH_VK_KIND_SBUF || b[i].kind == DMSH_VK_KIND_SBUF_UBO || b[i].desc == VKPS_STORAGE_TEXEL_BUFFER)) return 1;
    return 0;
}
