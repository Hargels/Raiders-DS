// SPDX-License-Identifier: GPL-3.0-or-later
// Which of two ways to draw takes the GPU less time, found while the game runs (vka_draw.c "Measured choices"): short blocks of frames drawn the one way and the other, in the order
// 0 1 1 0, compared pair by pair, so a scene that slowly gets heavier counts for neither. Only heavy frames with like draws are compared. Free of the replay for its unit test
// (dm/host/tests/t_android_tune.c)
#ifndef VKA_TUNE_H
#define VKA_TUNE_H
#include <math.h>
#include <stdint.h>
enum { VKT_LEN = 20, VKT_SKIP = 5, VKT_MIN = 10, VKT_MAX = 40, VKT_GIVEUP = 600, VKT_RING = 64 };   // frames a block, those left out at its start, pairs before a verdict and at most, blocks at most
typedef struct { double ms; double draws; int n; } vkt_sum;
typedef struct {
    int done, pick, pairs; double gain, err;   // the verdict: pick 0 or 1; gain: what way 1 saves, ms a frame, and its standard error
    uint32_t pos; uint64_t tag_f[VKT_RING]; uint32_t tag[VKT_RING];
    int cur; vkt_sum s, first; double d, d2, heavy;
} vktune;
static inline int vkt_way(uint32_t block) { return (int)((block ^ block >> 1) & 1); }
// The way to draw frame f (each frame asked for once, in order)
static inline int vktune_frame(vktune *t, uint64_t f) {
    if (t->done) return t->pick;
    uint32_t p = t->pos++; t->tag_f[f % VKT_RING] = f; t->tag[f % VKT_RING] = p; return vkt_way(p / VKT_LEN);
}
static inline void vkt_verdict(vktune *t) {
    int n = t->pairs; t->gain = t->d / n; double v = n > 1 ? (t->d2 - t->d * t->d / n) / (n - 1) : 0; t->err = sqrt((v > 0 ? v : 0) / n);
    int sure = fabs(t->gain) > 2.5 * t->err;
    if (n >= VKT_MIN && sure && t->gain > .25) { t->pick = 1; t->done = 1; }
    else if ((n >= VKT_MIN && sure && t->gain < 0) || n >= VKT_MAX) { t->pick = 0; t->done = 1; }
}
static inline void vkt_close(vktune *t) {   // block cur's frames are all in
    vkt_sum s = t->s; int b = t->cur, ok = s.n >= (VKT_LEN - VKT_SKIP) * 2 / 3 && s.ms / s.n >= t->heavy; t->s = (vkt_sum){0};
    if (!ok) s.n = 0;
    if (!(b & 1)) { t->first = s; return; }
    vkt_sum a = t->first; t->first = (vkt_sum){0}; if (!a.n || !s.n) return;
    double da = a.draws / a.n, db = s.draws / s.n; if (fabs(da - db) > .08 * (da + db) / 2) return;   // (another scene)
    double x = a.ms / a.n - s.ms / s.n; if (vkt_way((uint32_t)b)) t->d += x, t->d2 += x * x; else t->d -= x, t->d2 += x * x;
    t->pairs++; vkt_verdict(t);
}
// Frame f took the GPU ms, with that many draws (in the order of the frames; heavy: from how many ms on a block counts). 1 when this brought the verdict
static inline int vktune_add(vktune *t, uint64_t f, double ms, double draws, double heavy) {
    if (t->done || t->tag_f[f % VKT_RING] != f || !t->pos) return 0;
    uint32_t p = t->tag[f % VKT_RING]; int b = (int)(p / VKT_LEN); t->heavy = heavy;
    while (t->cur < b && !t->done) { vkt_close(t); t->cur++; }
    if (!t->done && b > VKT_GIVEUP) { t->done = 1; t->pick = 0; }   // (never heavy enough for long)
    if (t->done) return 1;
    if (p % VKT_LEN >= VKT_SKIP) { t->s.ms += ms; t->s.draws += draws; t->s.n++; }
    return 0;
}
#endif
