// SPDX-License-Identifier: GPL-3.0-or-later
// The size of the mesh-draw arenas (vka_memu.c vka_memu_arena, DM_VK_MESH_ARENA_ROOM). A batch past its arena leaves mesh workgroups undrawn for that frame: the ground is gone and
// the sky or the fog shows, a flash of 10-50 % of the picture. All arenas follow the most any batch asked for lately, with room above it. Free of Vulkan for its unit test
// (dm/host/tests/t_android_arena.c). Sizes in words (1 MiB = 1 << 18)
#ifndef VKA_ARENA_H
#define VKA_ARENA_H
#include <stdint.h>
enum { VKAR_STEP = 2u << 20, VKAR_SLACK = 4u << 20 };   // 8 MiB, 16 MiB
#define VKAR_WINDOW_NS 30000000000ull
typedef struct { uint32_t now, before; uint64_t t; } vkar_need;   // the most asked for in this window of 30 s and in the one before
static inline uint32_t vkar_ask(vkar_need *n, uint32_t asked, uint64_t ns) {   // a submission's largest batch noted: the most of the last 30 to 60 s
    if (!n->t) n->t = ns;
    if (ns - n->t >= VKAR_WINDOW_NS) { n->before = ns - n->t >= 2 * VKAR_WINDOW_NS ? 0 : n->now; n->now = 0; n->t = ns; }
    if (asked > n->now) n->now = asked;
    return n->now > n->before ? n->now : n->before;
}
static inline uint32_t vkar_target(uint32_t need, uint32_t start, uint32_t maxw) {   // half as much again, never under start
    uint64_t w = (uint64_t)need + need / 2; if (w < start) w = start;
    w = (w + VKAR_STEP - 1) / VKAR_STEP * VKAR_STEP;
    return w > maxw ? maxw : (uint32_t)w;
}
// An arena of words, about to be used again: the size it should have (its own: kept). Larger before a batch fills it (less than a quarter of room left), smaller once 16 MiB would come back
static inline uint32_t vkar_size(uint32_t words, uint32_t need, uint32_t start, uint32_t maxw) {
    uint32_t t = vkar_target(need, start, maxw); uint64_t low = (uint64_t)need + need / 4;
    if (words < t && (words < low || words < start)) return t;
    return words >= (uint64_t)t + VKAR_SLACK ? t : words;
}
// One arena for every submission in flight (DM_VK_MESH_ARENA_SHARE): the buffers there are, by index. cur is the one new submissions take (-1 none); the others were outgrown or shrunk away
// and wait for the last submission that used them. words 0 = no buffer
enum { VKAR_NBUF = 4 };
typedef struct { struct { uint32_t words; uint64_t fence; } b[VKAR_NBUF]; int cur; } vkar_share;
static inline int vkar_share_dead(const vkar_share *s, uint64_t done) {   // a buffer to let go: not the current one, and the GPU is done with it; -1 none
    for (int i = 0; i < VKAR_NBUF; i++) if (i != s->cur && s->b[i].words && s->b[i].fence <= done) return i;
    return -1;
}
// The buffer a new submission needs: -1 the current one as it is, else the free index to make one of *want words at. With no index free (every one still in use) the current one stays
static inline int vkar_share_need(const vkar_share *s, uint32_t need, uint32_t start, uint32_t maxw, uint32_t *want) {
    *want = s->cur >= 0 ? vkar_size(s->b[s->cur].words, need, start, maxw) : vkar_target(need, start, maxw);
    if (s->cur >= 0 && *want == s->b[s->cur].words) return -1;
    for (int i = 0; i < VKAR_NBUF; i++) if (!s->b[i].words) return i;
    return -1;
}
#endif
