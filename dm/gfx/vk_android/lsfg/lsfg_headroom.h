// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

// Adaptive frame generation (DM_LSFG_HEADROOM=1, vka_framegen.c): whether one interpolated frame per game frame is generated now. Judged per game frame from
// the time since the previous one arrived, the game's GPU time (render_ms, 0 = no timing yet) and the interpolation's own (interp_ms).
//
// A frame is "slow" when it came more than LSFG_HR_LATE periods after the one before, or the game's GPU time plus the interpolation's took more than the budget
// (LSFG_HR_START of the period to start, LSFG_HR_KEEP to keep going). The last 16 frames are kept as bits: generation starts once at most LSFG_HR_START_SLOW of
// them were slow for LSFG_HR_START_NS, and stops when more than LSFG_HR_KEEP_SLOW are. Before, a single slow frame stopped it and a whole second without one
// was needed to start again: in Ocarina of Time on the Thor Max (GPU-bound at 30 fps, 2,885 frames over 42 ms in 58 minutes, one every 1.2 s) it generated for
// about 2 minutes of the 58 while it cost 0.75 ms a frame (docs/reference/frame-rate.md).
//
// Stops at once (and the 16 frames start over): an asset burst (pipelines or images made now) or a frame the present thread took up late (burst), a gap of more than
// LSFG_HR_GAP periods (a load, a stall: the next frames are not steady yet), a period outside 8..42 ms, or two frames under 6 ms apart.
#define LSFG_HR_LATE 1.3
#define LSFG_HR_GAP 3.0
#define LSFG_HR_START 0.80
#define LSFG_HR_KEEP 0.92
#define LSFG_HR_START_SLOW 3
#define LSFG_HR_KEEP_SLOW 6
#define LSFG_HR_START_NS 500000000ull
// full_gpu (DM_LSFG_FULL_GPU=1, build 700): a game that fills the GPU is judged by the interpolation's own cost, not by the room left. A GPU-bound game never leaves
// 20 % of its frame free, so generation never ran where it helps most (Ocarina of Time, AYN Thor Max, build 699 with DM_LSFG_PACE=1: 1 of 24 fps lines generating, GPU
// 30 of 36 ms), while one generated frame costs under 1 ms. A frame is then over the budget only when the interpolation's measured time takes more than
// LSFG_HR_SHARE of the period; the longest period is LSFG_HR_FULL_MAX_MS. Late frames, bursts and stalls stop it as before
#define LSFG_HR_SHARE 0.10
#define LSFG_HR_MAX_MS 42.0
#define LSFG_HR_FULL_MAX_MS 42.0   // (60 in build 700: generating from 17-20 fps, the player saw odd effects; under 24 fps the frames are too far apart)

// held_ms: the period the player's own frame rate cap holds the game to, when that is longer than the limit above (a cap of 20: 50 ms), else 0. Then frames up to 8 % longer
// than it are taken: a game held to 20 comes in even steps, unlike one that falls to 17-20 on its own, and its cap is most often there for the generated frames. Without it a
// player's Odin 2 with a cap of 20 and frame generation on showed 20 fps in every report, its GPU at 15 to 25 of 50 ms (2.0.787 and 797, 2026-12-26)
#define LSFG_HR_HELD 1.08
#define LSFG_HR_HELD_MAX_MS 67.0   // (a cap of 15)
typedef struct { uint64_t arrival, ready_since; int active, full_gpu; uint16_t slow; double held_ms; } lsfg_headroom;
static inline double lsfg_headroom_held(int limit) { double ms = limit > 0 ? 1000.0 / limit : 0; return ms > LSFG_HR_MAX_MS && ms < LSFG_HR_HELD_MAX_MS ? ms : 0; }

static inline void lsfg_headroom_stop(lsfg_headroom *s) { s->ready_since = 0; s->active = 0; s->slow = 0; }

static inline int lsfg_headroom_tick(lsfg_headroom *s, uint64_t arrival, double period_ms, double render_ms,
                                     double interp_ms, int burst) {
    uint64_t interval = arrival > s->arrival && s->arrival ? arrival - s->arrival : 0;
    s->arrival = arrival;
    double period_ns = period_ms * 1e6;
    double longest = s->full_gpu ? LSFG_HR_FULL_MAX_MS : LSFG_HR_MAX_MS; if (s->held_ms * LSFG_HR_HELD > longest) longest = s->held_ms * LSFG_HR_HELD;
    if (burst || !(period_ms >= 8 && period_ms <= longest) || (interval && (interval < 6000000ull || interval > LSFG_HR_GAP * period_ns))) {
        lsfg_headroom_stop(s);
        return 0;
    }
    int timed = render_ms > 0;
    double cost = render_ms + interp_ms;
    int over = s->full_gpu ? interp_ms > period_ms * LSFG_HR_SHARE : timed && cost >= period_ms * (s->active ? LSFG_HR_KEEP : LSFG_HR_START);
    int late = interval > LSFG_HR_LATE * period_ns;
    s->slow = (uint16_t)(s->slow << 1 | (late || over));
    int n = __builtin_popcount(s->slow);
    if (s->active) {   // a frame without a GPU timing yet is judged by its arrival alone
        if (n > LSFG_HR_KEEP_SLOW) { s->ready_since = 0; s->active = 0; return 0; }
        return 1;
    }
    if (!timed || n > LSFG_HR_START_SLOW) { s->ready_since = 0; return 0; }   // (starting needs the GPU's time: whether it fits)
    if (!s->ready_since) s->ready_since = arrival;
    if (arrival - s->ready_since >= LSFG_HR_START_NS) s->active = 1;
    return s->active;
}

// The game's real pace (DM_LSFG_PACE=1, build 616): the median of the last 16 intervals between game frames, 4 to 200 ms (a load's gap is left out), 0 until 8 are in.
// The adaptive rule above judged a frame against the period the game asks for. With Ocarina of Time's Unlocked frame rate (recommended on the Thor Max since build 521)
// the game asks for 16.7 ms while it renders at 20-35 fps, so every frame was "late" against 1.3 x 16.7 ms and generation never started in play, only at menus
// (AYN Thor Max, builds 607 and 608: "not generating" in 28 of 29 and 11 of 12 fps lines; in November, without it and at 40 fps, the period was 33.3 ms and it ran).
// vka_framegen.c judges against this pace when it is more than 10 % longer than the asked period. It does not make room on the GPU: a game whose GPU time fills its
// frame (Ocarina of Time in play: GPU busy 31 of 34 ms at 29 fps) still has no headroom and is still not generated
#define LSFG_PACE_N 16
typedef struct { uint64_t last; uint32_t iv[LSFG_PACE_N]; int n, i; } lsfg_pace;
static inline double lsfg_pace_ms(lsfg_pace *p, uint64_t arrival) {
    uint64_t d = p->last && arrival > p->last ? arrival - p->last : 0;
    p->last = arrival;
    if (d >= 4000000ull && d <= 200000000ull) { p->iv[p->i] = (uint32_t)(d / 1000); p->i = (p->i + 1) % LSFG_PACE_N; if (p->n < LSFG_PACE_N) p->n++; }
    if (p->n < 8) return 0;
    uint32_t s[LSFG_PACE_N]; int n = p->n;
    for (int a = 0; a < n; a++) { uint32_t v = p->iv[a]; int b = a; while (b > 0 && s[b - 1] > v) { s[b] = s[b - 1]; b--; } s[b] = v; }   // (insertion sort: 16 at most)
    return (n & 1 ? s[n / 2] : (s[n / 2 - 1] + s[n / 2]) / 2.0) / 1000.0;
}
