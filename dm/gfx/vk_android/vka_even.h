// SPDX-License-Identifier: GPL-3.0-or-later
// Even frames (DM_FPS_EVEN): every frame stands on the screen for the same whole number of the panel's refreshes, the hold, and the hold changes seldom.
// A game bound by the GPU at 38 ms a frame on a 120 Hz panel shows its frames for 4 and 5 refreshes in turn (33 and 42 ms): 26 fps that look uneven. At a hold of 5 it is 24, all alike.
// Two parts: the hold is chosen on the game's thread (hle_fpslock.c fps_limit_wait), and the images go to refreshes a hold apart on the present thread (vka_present.c).
// Plain arithmetic: t_android_even.c runs it. Times in ns, all on one clock
#ifndef VKA_EVEN_H
#define VKA_EVEN_H
#include <math.h>
#define EVEN_MAX 8            // the longest hold, in refreshes; a game slower than that is left alone (hold 0)
#define EVEN_RUN 24           // frames looked at before the hold goes up
#define EVEN_OVER 1.025       // their mean interval over the hold by this much: the game does not keep up
#define EVEN_ROOM 3.0e6       // a frame takes this much longer than its GPU work (measured on the Thor, Ocarina of Time: 3 to 4 ms); what is left must hold it
#define EVEN_WAIT 90          // frames with room for a shorter hold before it is tried; doubled when a try fails, to 16 times
typedef struct { int k, n, odd, room, wait, since; double sum; unsigned up, down, failed; } even_hold;
// One frame: its interval (from one release to the next), the mean GPU time of the last ones (0: not known), the panel's refresh, the least hold (the frame rate cap). Back: the hold
static inline int even_step(even_hold *e, double iv, double gpu, double refresh, int kmin) {
    if (kmin < 1) kmin = 1;
    if (e->k < kmin) { e->k = kmin; e->n = 0; e->sum = 0; e->room = 0; }
    if (!e->wait) e->wait = EVEN_WAIT;
    if (e->since < 1 << 20) e->since++;
    if (e->since > 600 && e->wait > EVEN_WAIT) { e->wait = EVEN_WAIT; }   // the last try held for long: the next one needs no more patience than the first
    double hold = e->k * refresh;
    if (iv > 2.2 * hold && ++e->odd < 3) return e->k;   // a stall (an area arriving, a compile) is not a rate
    if (iv <= 2.2 * hold) e->odd = 0;
    e->sum += iv; e->n++;
    if (e->n >= EVEN_RUN) {
        double mean = e->sum / e->n; e->sum = 0; e->n = 0;
        if (mean > hold * EVEN_OVER) {
            int k = (int)ceil(mean / refresh - 0.05); if (k <= e->k) k = e->k + 1;
            if (k > EVEN_MAX) k = EVEN_MAX;
            if (k > e->k) {
                if (e->down && e->since < 180) { e->wait = e->wait < EVEN_WAIT * 16 ? e->wait * 2 : e->wait; e->failed++; }   // it had just come down: the try failed
                e->k = k; e->up++; e->since = 0;
            }
            e->room = 0; return e->k;
        }
    }
    if (e->k > kmin && gpu > 0 && gpu + EVEN_ROOM <= (e->k - 1) * refresh) {
        int far = gpu + EVEN_ROOM <= (e->k - 2) * refresh;   // plenty: after a heavy moment the way back is short
        if (++e->room >= (far ? EVEN_WAIT / 3 : e->wait)) { e->k--; e->down++; e->since = 0; e->room = 0; e->n = 0; e->sum = 0; }
    } else if (e->room) e->room -= e->room > 1 ? 2 : 1;
    return e->k;
}
// The images' timeline: each a hold after the one before, on the panel's refreshes. It moves later when an image came to the screen late, so the next are a hold apart again
// instead of one long and one short, and earlier by a refresh when none has needed the time for a while
#define EVEN_CALM 180
#define EVEN_SPARE 4.0e6
typedef struct { double t, least; int calm, skip; unsigned later, earlier; } even_line;
static inline double even_next(even_line *p, double hold, double now, double vsync, double refresh) {
    double t = p->t > 0 ? p->t + hold : now + refresh;
    if (t < now) { t = now; p->skip = 3; p->calm = 0; p->least = 1e18; }
    if (t > now + 2.5 * hold) t = now + 2.5 * hold;
    if (vsync > 0) { t = vsync + floor((t - vsync) / refresh + 0.5) * refresh; if (t < now) t += refresh; }
    p->t = t;
    return t;
}
// An image was shown: at its refresh or later (late, in ns), and how long before the refresh it had been ready (margin)
static inline void even_shown(even_line *p, double late, double margin, double refresh) {
    if (p->t <= 0) return;
    if (p->skip > 0) { p->skip--; return; }   // on its way before the last move
    if (late > refresh * 0.5) { p->t += floor(late / refresh + 0.5) * refresh; p->later++; p->skip = 3; p->calm = 0; p->least = 1e18; return; }
    if (!p->calm || margin < p->least) p->least = margin;
    if (++p->calm >= EVEN_CALM) {
        if (p->least > refresh + EVEN_SPARE) { p->t -= refresh; p->earlier++; p->skip = 3; }
        p->calm = 0; p->least = 1e18;
    }
}
#endif
