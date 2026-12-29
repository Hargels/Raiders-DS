// SPDX-License-Identifier: GPL-3.0-or-later
// Which KGSL calls may answer EPROTO after doing their work (vka_dev.c kg_eproto): free of Vulkan, checked by t_android_kgeproto
#pragma once
#include <stddef.h>
enum { VKKG_WAIT = 1 };
// 0: not one of them. VKKG_WAIT: a wait, nothing to give back. Else the byte offset of {context_id, timestamp} in the submission's argument
static inline size_t vkkg_eproto_ids(unsigned req) {
    switch (req) {
    case 0x400c0907u: return VKKG_WAIT;   // IOCTL_KGSL_DEVICE_WAITTIMESTAMP_CTXTID {context_id, timestamp, timeout}
    case 0xc040094au: return 56;          // IOCTL_KGSL_GPU_COMMAND, struct kgsl_gpu_command (64 bytes)
    case 0xc0300957u: return 40;          // IOCTL_KGSL_GPU_AUX_COMMAND, struct kgsl_gpu_aux_command (48 bytes)
    default: return 0;
    }
}
