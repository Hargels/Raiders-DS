#include "../../gfx/vk_android/lsfg/lsfg_headroom.h"
#include <assert.h>
#include <stdio.h>

// Adaptive frame generation's rule (lsfg_headroom.h), frame by frame at 30 fps (33.3 ms period)
static const double P = 33.333;
static uint64_t now;
static int tick(lsfg_headroom *s, uint64_t gap_ms, double render, double interp, int burst) {
    now += gap_ms * 1000000ull;
    return lsfg_headroom_tick(s, now, P, render, interp, burst);
}

int main(void) {
    lsfg_headroom s = {0};
    now = 1000000000ull;
    // A load: frames 180 ms apart never start it
    for (int i = 0; i < 12; i++) assert(!tick(&s, 180, 196, 0, 0));
    // Steady frames with room: on after half a second (the first frame after the gap starts the count)
    int on_at = -1;
    for (int i = 0; i < 30 && on_at < 0; i++) if (tick(&s, 33, 12, 1, 0)) on_at = i;
    assert(on_at >= 14 && on_at <= 17);
    // Isolated slow frames (one in four at 45 ms, a GPU-bound game's usual hitches) keep it on
    for (int i = 0; i < 64; i++) assert(tick(&s, i % 4 == 3 ? 45 : 33, 24, 1, 0));
    // A frame without a GPU timing while on: judged by its arrival, stays on
    assert(tick(&s, 33, 0, 0, 0));
    // Most frames slow (two in three): off within 16 frames
    int off_at = -1;
    for (int i = 0; i < 16 && off_at < 0; i++) if (!tick(&s, i % 3 ? 48 : 33, 24, 1, 0)) off_at = i;
    assert(off_at >= 0);
    // Back to steady frames: on again within about 0.5 s plus the 16 frames' history
    on_at = -1;
    for (int i = 0; i < 40 && on_at < 0; i++) if (tick(&s, 33, 12, 1, 0)) on_at = i;
    assert(on_at >= 0 && on_at <= 32);
    // An asset burst stops it at once
    assert(!tick(&s, 33, 12, 1, 1));
    // A few slow frames while waiting to start do not reset the wait
    on_at = -1;
    for (int i = 0; i < 30 && on_at < 0; i++) if (tick(&s, i == 4 || i == 9 ? 45 : 33, 12, 1, 0)) on_at = i;
    assert(on_at >= 14 && on_at <= 17);
    // A stall (1.2 s) stops it at once
    assert(!tick(&s, 1200, 12, 1, 0));
    // No GPU timing yet: does not start
    for (int i = 0; i < 30; i++) assert(!tick(&s, 33, 0, 0, 0));
    // Over the budget to start (80 % of the period) never starts; once on, up to 92 % keeps it
    for (int i = 0; i < 30; i++) assert(!tick(&s, 33, 27, 1, 0));
    on_at = -1;
    for (int i = 0; i < 40 && on_at < 0; i++) if (tick(&s, 33, 20, 1, 0)) on_at = i;
    assert(on_at >= 0);
    for (int i = 0; i < 40; i++) assert(tick(&s, 33, 28, 1, 0));   // 29 ms of 33.3: under 92 %
    off_at = -1;
    for (int i = 0; i < 16 && off_at < 0; i++) if (!tick(&s, 33, 31.5, 1, 0)) off_at = i;   // 32.5 ms: over, every frame
    assert(off_at == LSFG_HR_KEEP_SLOW);
    // The game's real pace (DM_LSFG_PACE): nothing until 8 intervals, then their median; a load's gap left out; 2- and 3-vsync frames mixed give the middle one
    lsfg_pace pc = {0}; uint64_t t = 1000000000ull;
    assert(lsfg_pace_ms(&pc, t) == 0);
    for (int i = 0; i < 7; i++) { t += 33333333ull; assert(lsfg_pace_ms(&pc, t) == 0); }
    t += 33333333ull; double m = lsfg_pace_ms(&pc, t); assert(m > 33.2 && m < 33.5);
    t += 900000000ull; m = lsfg_pace_ms(&pc, t); assert(m > 33.2 && m < 33.5);   // (a load: left out)
    for (int i = 0; i < 16; i++) { t += i % 3 ? 33333333ull : 50000000ull; m = lsfg_pace_ms(&pc, t); }
    assert(m > 33.2 && m < 33.5);
    for (int i = 0; i < 16; i++) { t += i % 3 ? 50000000ull : 33333333ull; m = lsfg_pace_ms(&pc, t); }
    assert(m > 49.9 && m < 50.1);
    // A game that asks for 16.7 ms and renders at 30 fps with room on the GPU: against the asked period every frame is late and it never starts; against the pace it does
    lsfg_headroom a = {0}, b = {0}; uint64_t u = 5000000000ull; int on_a = 0, on_b = 0;
    for (int i = 0; i < 40; i++) { u += 33333333ull; on_a |= lsfg_headroom_tick(&a, u, 16.667, 20, 1, 0); on_b |= lsfg_headroom_tick(&b, u, 33.333, 20, 1, 0); }
    assert(!on_a && on_b);
    // GPU-bound at 30 fps (31 ms of 33.3): no headroom against the pace either
    lsfg_headroom g = {0}; int on_g = 0;
    for (int i = 0; i < 40; i++) { u += 33333333ull; on_g |= lsfg_headroom_tick(&g, u, 33.333, 31, 1, 0); }
    assert(!on_g);
    // The same with full_gpu (DM_LSFG_FULL_GPU): one generated frame costs 1 ms, so it starts and stays; not at 20 fps
    lsfg_headroom fg = {.full_gpu = 1}; int on_f = 0;
    for (int i = 0; i < 40; i++) { u += 33333333ull; on_f = lsfg_headroom_tick(&fg, u, 33.333, 33, 1, 0); }
    assert(on_f);
    for (int i = 0; i < 40; i++) { u += 50000000ull; on_f = lsfg_headroom_tick(&fg, u, 50, 49, 1, 0); }
    assert(!on_f);   // 20 fps: the frames are too far apart
    for (int i = 0; i < 40; i++) { u += 40000000ull; on_f = lsfg_headroom_tick(&fg, u, 40, 39, 1, 0); }
    assert(on_f);   // 25 fps
    // An interpolation past a tenth of the period stops it, as do a burst and a stall
    for (int i = 0; i < 16; i++) { u += 33333333ull; on_f = lsfg_headroom_tick(&fg, u, 33.333, 33, 5, 0); }
    assert(!on_f);
    for (int i = 0; i < 40; i++) { u += 33333333ull; on_f = lsfg_headroom_tick(&fg, u, 33.333, 33, 1, 0); }
    assert(on_f && !lsfg_headroom_tick(&fg, u += 33333333ull, 33.333, 33, 1, 1) && fg.full_gpu);
    for (int i = 0; i < 40; i++) { u += 33333333ull; on_f = lsfg_headroom_tick(&fg, u, 33.333, 33, 1, 0); }
    assert(on_f && !lsfg_headroom_tick(&fg, u += 1200000000ull, 33.333, 33, 1, 0));
    // The player's own cap of 20 (held_ms): even 50 ms frames are taken with the GPU half free, one that falls under it (62 ms) or a cap of 30 or none is not
    assert(lsfg_headroom_held(20) == 50.0 && lsfg_headroom_held(30) == 0 && lsfg_headroom_held(0) == 0 && lsfg_headroom_held(10) == 0);
    for (int full = 0; full < 2; full++) {
        lsfg_headroom h = {.full_gpu = full, .held_ms = lsfg_headroom_held(20)}; int on_h = 0;
        for (int i = 0; i < 40; i++) { u += 50000000ull; on_h = lsfg_headroom_tick(&h, u, 50, 20, 1, 0); }
        assert(on_h);
        for (int i = 0; i < 20; i++) { u += 62000000ull; on_h = lsfg_headroom_tick(&h, u, 62, 20, 1, 0); }
        assert(!on_h);
    }
    puts("adaptive frame generation: start after steady frames, isolated slow frames tolerated, mostly slow frames, bursts, stalls, missing timings, the GPU budget and the game's real pace passed");
}
