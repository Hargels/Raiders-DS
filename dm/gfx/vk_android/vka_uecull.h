// SPDX-License-Identifier: GPL-3.0-or-later
// Unreal 5's draws that lie wholly outside the view (DM_VK_UE_CULL; vka_uecull.inc reads the guest's memory for it): the arithmetic alone, free of Vulkan (t_android_uecull.c).
// Unreal leaves out objects outside the view by their bounds, but an object is drawn a part (a section of its mesh) at a time, and a part may lie outside while another is in sight. The
// vertex shader still runs over all of its vertices. What a translated static mesh vertex shader does with a position: the instance's three rows (GPU scene, instance data: four vectors a
// record in tiles, the first one flags and the primitive's number), the primitive's tile position, the view's offset, then the view-projection matrix in four rows of the view's buffer
#pragma once
#include <stdint.h>
#include <string.h>
typedef struct { float lo[3], hi[3]; } uec_box;
// Where record id's vector k (0-3) stands in the instance data: tiles of 1 << shift records, stride vectors a tile
static inline uint64_t uec_inst_off(const uint32_t info[3], uint32_t id, int k) {
    uint32_t sh = info[0] & 31; return ((uint64_t)(id >> sh) * info[2] + (id & info[1]) + ((uint64_t)k << sh)) << 4;
}
// 1 = every corner of the box is beyond one and the same side of the view (or behind it), by a margin: nothing of what it holds can be drawn. rows: the instance's three; off: tile position + view
// offset; vp: four rows, clip = x * vp[0] + y * vp[1] + z * vp[2] + vp[3]
static inline int uec_outside(const uec_box *b, const float rows[3][4], const float off[3], const float vp[4][4], float margin) {
    unsigned all = 31;
    for (int c = 0; c < 8 && all; c++) {
        float p[3] = {c & 1 ? b->hi[0] : b->lo[0], c & 2 ? b->hi[1] : b->lo[1], c & 4 ? b->hi[2] : b->lo[2]}, w[3], q[4];
        for (int i = 0; i < 3; i++) w[i] = rows[i][0] * p[0] + rows[i][1] * p[1] + rows[i][2] * p[2] + rows[i][3] + off[i];
        for (int i = 0; i < 4; i++) q[i] = w[0] * vp[0][i] + w[1] * vp[1][i] + w[2] * vp[2][i] + vp[3][i];
        float m = q[3] + margin * (q[3] < 0 ? -q[3] : q[3]) + 1.f; unsigned o = 0;   // (one unit more: a centimetre)
        if (q[0] > m) o |= 1; if (-q[0] > m) o |= 2; if (q[1] > m) o |= 4; if (-q[1] > m) o |= 8; if (q[3] < -1.f) o |= 16;
        if (!(q[0] == q[0] && q[1] == q[1] && q[3] == q[3])) return 0;   // not a number: in sight
        all &= o;
    }
    return all != 0;
}
// A record's words as one number: what stands in it changed when this did
static inline uint64_t uec_hash(uint64_t h, const void *p, size_t n) { const uint32_t *w = p; for (size_t i = 0; i < n / 4; i++) h = (h ^ w[i]) * 0x9E3779B97F4A7C15ull, h ^= h >> 29; return h; }
