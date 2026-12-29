// One- to three-frame flashes in the picture (dm/gfx/vk_android/vka_flash.h; vka_flash.c), and how long a wait for a CPU thread's fence stays parked (vka_qsched.h qs_stuck)
#include "../../gfx/vk_android/vka_flash.h"
#include "../../gfx/vk_android/vka_qsched.h"
#include <stdio.h>
static int bad;
#define CK(c) do { if (!(c)) { bad++; printf("FAIL %d: %s\n", __LINE__, #c); } } while (0)
static vfl_grid fr(uint64_t id, int base, int cells, int v) { vfl_grid g = {.id = id}; memset(g.c, base, sizeof g.c); for (int i = 0; i < cells; i++) memset(g.c[i], v, 3); return g; }
static int run(const int (*f)[3], int n, vfl_flash *o, int gap) { static vfl_watch w; memset(&w, 0, sizeof w); int k = 0; for (int i = 0; i < n; i++) { vfl_grid g = fr(10 + (uint64_t)i + (gap && i >= gap), f[i][0], f[i][1], f[i][2]); k += vfl_add(&w, &g, o); } return k; }
int main(void) {
    vfl_flash o;
    CK(run((const int[][3]){{60, 0, 0}, {60, 0, 0}, {60, 200, 250}, {60, 0, 0}, {60, 0, 0}, {60, 0, 0}}, 6, &o, 0) == 1 && o.id == 12 && o.len == 1 && o.cells == 200 && o.was[0] == 60 && o.is[1] == 250);
    CK(run((const int[][3]){{60, 0, 0}, {60, 0, 0}, {60, 576, 5}, {60, 576, 5}, {60, 576, 5}, {60, 0, 0}, {60, 0, 0}}, 7, &o, 0) == 1 && o.id == 12 && o.len == 3);
    CK(run((const int[][3]){{60, 0, 0}, {60, 0, 0}, {200, 0, 0}, {200, 0, 0}, {200, 0, 0}, {200, 0, 0}}, 6, &o, 0) == 0);     // a cut
    CK(run((const int[][3]){{20, 0, 0}, {60, 0, 0}, {100, 0, 0}, {140, 0, 0}, {180, 0, 0}, {220, 0, 0}}, 6, &o, 0) == 0);     // a fade
    CK(run((const int[][3]){{60, 0, 0}, {60, 0, 0}, {60, 15, 250}, {60, 0, 0}, {60, 0, 0}}, 5, &o, 0) == 0);                  // something small
    CK(run((const int[][3]){{60, 0, 0}, {60, 0, 0}, {60, 200, 250}, {60, 0, 0}, {60, 0, 0}}, 5, &o, 3) == 0);                 // frames missing in it
    CK(run((const int[][3]){{60, 0, 0}, {60, 200, 250}, {60, 0, 0}, {60, 0, 0}, {60, 200, 250}, {60, 0, 0}}, 6, &o, 0) == 2);  // two
    qs_stuck k = {0}; int r = 0;
    for (uint64_t t = 1; t <= 3; t++) r |= qs_stuck_step(&k, 1, 1, t * 1000000, 2000000, 0) == 1;   // as before: 2 ms, whatever the GPU does
    CK(r == 1);
    k = (qs_stuck){0}; r = 0; uint64_t t = 1;
    for (; t <= 50; t++) r |= qs_stuck_step(&k, 1, 1, t * 1000000, 2000000, 20000000);   // the GPU is at earlier work: never given up
    CK(r == 0);
    for (; t <= 65; t++) r |= qs_stuck_step(&k, 1, 0, t * 1000000, 2000000, 20000000);
    CK(r == 0); CK(qs_stuck_step(&k, 0, 0, t * 1000000, 2000000, 20000000) == 2 && k.worst >= 60000000);   // its producer came: kept past the old limit
    r = 0; for (uint64_t e = t + 25; t <= e && !r; t++) r = qs_stuck_step(&k, 1, 0, t * 1000000, 2000000, 20000000);
    CK(r == 1);   // nothing left to wait for: released
    CK(qs_stuck_step(&k, 0, 0, ++t * 1000000, 2000000, 20000000) == 0);
    puts(bad ? "FAILED" : "flash watch: one, three frames, cut, fade, small, gap, two; parked waits: old limit, GPU busy, kept, released passed"); return bad != 0;
}
