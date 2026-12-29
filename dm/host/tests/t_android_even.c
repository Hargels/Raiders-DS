// The even frames' hold and timeline (vka_even.h, DM_FPS_EVEN)
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include "../../gfx/vk_android/vka_even.h"
#define R (1e9 / 120)
static double noise(void) { return (rand() % 2001 - 1000) / 1000.0; }
// a game bound by its GPU: its interval is its cost or the hold; back: the hold at the end, *moves how often it changed in the last half
static int run(even_hold *e, double cost, double jit, int frames, int kmin, int *moves) {
    int k = e->k, m = 0; double debt = 0;
    for (int i = 0; i < frames; i++) {
        double c = (cost + jit * noise()) * 1e6, hold = k * R, iv = c + debt > hold ? c : hold - debt; if (iv < c) iv = c;
        debt += iv - hold; if (debt < 0) debt = 0; if (debt > hold / 2) debt = 0;
        int nk = even_step(e, iv, c - 3.5e6, R, kmin); if (nk != k && i > frames / 2) m++; k = nk;
    }
    if (moves) *moves = m;
    return k;
}
int main(void) {
    int m; even_hold e = {0};
    assert(run(&e, 38, 2, 600, 2, &m) == 5 && !m);       // the field: 38 ms, 4 and 5 in turn before; now 5
    assert(run(&e, 31, 1.5, 600, 2, &m) == 4 && !m);     // room: 30 fps
    assert(run(&e, 20, 1.5, 900, 2, &m) == 3 && !m);     // 40
    assert(run(&e, 14, 1, 900, 2, &m) == 2 && !m);       // 60
    assert(run(&e, 14, 1, 900, 4, &m) == 4 && !m);       // a 30 fps cap
    assert(run(&e, 45, 2, 600, 2, &m) == 6 && !m);
    for (double c = 15; c < 60; c += 0.25) { e = (even_hold){0}; run(&e, c, 1.5, 6000, 2, &m); assert(m <= 8); }   // at an edge: seldom back and forth (3,000 frames)
    e = (even_hold){0}; run(&e, 30, 1, 300, 2, NULL); assert(e.k == 4);
    even_step(&e, 400e6, 27e6, R, 2); even_step(&e, 200e6, 27e6, R, 2); assert(run(&e, 30, 1, 200, 2, &m) == 4 && !m);   // a stall alone changes nothing
    // the timeline: frames of 5 refreshes done 0 to 9 ms after they were handed over
    even_line l = {0}; double now = 1e9, last = 0; int even = 0, n = 0; double qt[4] = {0}, qm[4] = {0}, ql[4] = {0};
    for (int i = 0; i < 2000; i++, now += 5 * R) {
        double at = now + 1.5e6 * noise(), done = at + 5e6 + 4.5e6 * noise() + 2e6, t = even_next(&l, 5 * R, at, 1e9, R);
        assert(fabs(remainder(t - 1e9, R)) < 1);
        double shown = t; while (shown < done) shown += R;
        if (i > 200) { n++; even += fabs(shown - last - 5 * R) < R / 2; }
        last = shown;
        if (i >= 2) even_shown(&l, ql[i & 1], qm[i & 1], R);   // the times come back two frames later
        ql[i & 1] = shown - t; qm[i & 1] = t - done; (void)qt;
        assert(shown - now < 5 * R);
    }
    printf("even %d of %d, moved later %u, earlier %u\n", even, n, l.later, l.earlier);
    assert(even > n * 98 / 100);
    printf("t_android_even: ok\n");
    return 0;
}
