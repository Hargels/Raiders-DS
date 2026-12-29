// SPDX-License-Identifier: GPL-3.0-or-later
#ifndef VKA_MEMU_SYNC_H
#define VKA_MEMU_SYNC_H

#include "../nvn/dmsh_abi_vk.h"

// The compute form also writes the synthetic mesh outputs. Every guest binding
// must be a read-only direct buffer or texture/sampler binding (no bindless pool,
// storage image, global memory map/log, or shared spill) to limit the exit
// barrier to those outputs; memu_dispatch clears private_output if a first-use
// texture upload runs during the batch.
static inline int vka_memu_private_output(const dmsh_vk_entry *e, const dmsh_vk_bind *b) {
    if (!e || (e->bind_count && !b)) return 0;
    for (unsigned i = 0; i < e->bind_count; i++) {
        if (b[i].flags & (DMSH_VK_BF_RW | DMSH_VK_BF_ATOMIC)) return 0;
        switch (b[i].kind) {
        case DMSH_VK_KIND_CBUF:
        case DMSH_VK_KIND_C1:
        case DMSH_VK_KIND_DRVCB:
        case DMSH_VK_KIND_SUPPORT:
        case DMSH_VK_KIND_SBUF:
        case DMSH_VK_KIND_SBUF_UBO:
        case DMSH_VK_KIND_UBO_PTR:
        case DMSH_VK_KIND_TEX:
        case DMSH_VK_KIND_TBUF:
        case DMSH_VK_KIND_SAMP:
        case DMSH_VK_KIND_SAMP_TEX:
        case DMSH_VK_KIND_SAMP_ID:
        case DMSH_VK_KIND_TEX_UBO:
        case DMSH_VK_KIND_SAMP_UBO:
        case DMSH_VK_KIND_TEX_C2A:
        case DMSH_VK_KIND_SAMP_C2A:
        case DMSH_VK_KIND_TBUF_UBO: break;
        default: return 0;
        }
    }
    return 1;
}
#endif
