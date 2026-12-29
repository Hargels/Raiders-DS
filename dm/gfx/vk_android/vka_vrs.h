// SPDX-License-Identifier: GPL-3.0-or-later
// How coarse the shading is while DM_VK_VRS_AUTO=1 (vka_draw.c vrs_pass): a step from 0 (every pixel) to 3, by the GPU's time a frame against its budget. Free of the replay for
// its unit test (dm/host/tests/t_android_vrs.c). A step up comes soon after the time goes over, one down late and only with room for what the step saved, so the picture does not
// go back and forth; the times take a few frames to come in, and a step waits until those of its own frames do
#ifndef VKA_VRS_H
#define VKA_VRS_H
#include <stdint.h>
typedef struct { int level, over, under; uint64_t last; double ms; int hold; } vkvrs;
enum { VKVRS_MAX = 3, VKVRS_UP = 8, VKVRS_DOWN = 90, VKVRS_HOLD = 24 };
// The GPU time a frame may take: set (above 0) as it is, else 15.5 ms, and with a frame rate cap below 60 five sixths of the cap's frame, the rest being frame generation's
static inline double vkvrs_budget(double set, int cap) { return set > 0 ? set : cap > 0 && cap < 60 ? 1000.0 / cap * 5 / 6 : 15.5; }
// frame's GPU time is in (0 or one already seen: nothing new); budget in ms. The step from now on
static inline int vkvrs_tick(vkvrs *v, uint64_t frame, double ms, double budget) {
    if (!(ms > 0) || frame <= v->last) return v->level;
    v->last = frame; v->ms = v->ms > 0 ? v->ms + (ms - v->ms) * 0.15 : ms;
    if (v->hold > 0) { v->hold--; v->over = v->under = 0; return v->level; }
    v->over = v->ms > budget ? v->over + 1 : 0; v->under = v->ms < budget * 0.78 ? v->under + 1 : 0;
    if (v->over >= VKVRS_UP && v->level < VKVRS_MAX) { v->level++; v->over = 0; v->hold = VKVRS_HOLD; }
    else if (v->under >= VKVRS_DOWN && v->level > 0) { v->level--; v->under = 0; v->hold = VKVRS_HOLD; }
    return v->level;
}
#endif
