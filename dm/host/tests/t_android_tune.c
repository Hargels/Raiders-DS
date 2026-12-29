// vka_tune.h: the measured choice between two ways to draw
#include "../../gfx/vk_android/vka_tune.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
// a run: way 1 saves `save` ms on a scene that drifts and jitters; the GPU's times come in 3 frames late, one in 9 never does. Returns the frames it took
static int run(vktune *t, double save, double base, int odd) {
    int way[8] = {0}; srand(7); double pend = 0;
    for (int f = 1; f < 40000; f++) {
        way[f & 7] = vktune_frame(t, (uint64_t)f);
        int g = f - 3; if (g < 1 || g % 9 == 4) continue;
        double jit = (rand() % 1000 / 1000.0 - .5) * 6, ms = base + 3 * sin(g / 900.0) + jit - (way[g & 7] ? save : 0), draws = 1800 + 200 * sin(g / 900.0) + (odd && g % 400 < 200 ? 900 : 0);
        if (g & 1) { pend = ms; ms = .1; } else ms += pend;   // two frames' work counted in one, as the logs show it
        if (vktune_add(t, (uint64_t)g, ms, draws, 10)) return f;
    }
    return 0;
}
int main(void) {
    assert(!vkt_way(0) && vkt_way(1) && vkt_way(2) && !vkt_way(3) && !vkt_way(4));
    vktune a = {0}; int n = run(&a, 2, 20, 0); assert(n && a.done && a.pick == 1 && fabs(a.gain - 2) < .8 && vktune_frame(&a, 99999) == 1); printf("2 ms: %d frames, %.2f +- %.2f\n", n, a.gain, a.err);
    vktune b = {0}; n = run(&b, -2, 20, 0); assert(n && b.pick == 0 && b.gain < 0);
    vktune c = {0}; n = run(&c, 0, 20, 0); assert(n && c.pick == 0); printf("nothing: %d frames, %.2f +- %.2f\n", n, c.gain, c.err);
    vktune d = {0}; n = run(&d, 2, 5, 0); assert(n && d.pick == 0 && !d.pairs);   // light scenes tell nothing
    vktune e = {0}; n = run(&e, 1.5, 20, 1); assert(n && e.pick == 1);          // scene changes in between
    puts("measured choice: better, worse, same, light, changing scenes passed"); return 0;
}
