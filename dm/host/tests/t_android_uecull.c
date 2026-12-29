// Unreal's parts outside the view (dm/gfx/vk_android/vka_uecull.h): where an instance's vectors stand, and which boxes are outside: against every corner taken by hand on random boxes
#include <stdio.h>
#include <stdlib.h>
#include "../../gfx/vk_android/vka_uecull.h"
static int fails; static float rnd(float a, float b) { return a + (b - a) * (float)rand() / (float)RAND_MAX; }
int main(void) {
    uint32_t info[3] = {14, 0x3fff, 0x10000}; if (uec_inst_off(info, 5, 0) != 80 || uec_inst_off(info, 5, 1) != (5 + 16384) * 16ull || uec_inst_off(info, 0x4005, 2) != (0x10000ull + 5 + 32768) * 16) fails++;
    float vp[4][4] = {{0, 0, 0, 1}, {2, 0, 0, 0}, {0, 1.8f, 0, 0}, {0, 0, 10, 0}}, rows[3][4] = {{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}}, off[3] = {0, 0, 0};   // looking along x: w = x, z reversed
    struct { uec_box b; int out; } c[] = {{{{100, -10, -10}, {120, 10, 10}}, 0}, {{{-120, -10, -10}, {-100, 10, 10}}, 1}, {{{100, 80, -10}, {120, 90, 10}}, 1}, {{{100, -10, 70}, {120, 10, 90}}, 1}, {{{100, 40, 0}, {120, 90, 10}}, 0}, {{{-100, 200, 0}, {10, 300, 10}}, 1}, {{{-100, -300, -300}, {100, 300, 300}}, 0}};
    for (unsigned i = 0; i < sizeof c / sizeof *c; i++) if (uec_outside(&c[i].b, rows, off, vp, .03f) != c[i].out) { printf("case %u\n", i); fails++; }
    int out = 0;
    for (int n = 0; n < 20000; n++) {   // no point of a box called outside is in sight
        uec_box b; for (int i = 0; i < 3; i++) { b.lo[i] = rnd(-300, 300); b.hi[i] = b.lo[i] + rnd(0, 200); off[i] = rnd(-50, 50); for (int j = 0; j < 4; j++) rows[i][j] = rnd(-1, 1) * (j == 3 ? 100 : 1); }
        if (!uec_outside(&b, rows, off, vp, .03f)) continue; out++;
        for (int k = 0; k < 40; k++) { float p[3], w[3]; for (int i = 0; i < 3; i++) p[i] = rnd(b.lo[i], b.hi[i]); for (int i = 0; i < 3; i++) w[i] = rows[i][0] * p[0] + rows[i][1] * p[1] + rows[i][2] * p[2] + rows[i][3] + off[i];
            float x = 2 * w[1], y = 1.8f * w[2], q = w[0]; if (q > 0 && x <= q && x >= -q && y <= q && y >= -q) { fails++; break; } }
    }
    vp[0][3] = 0.f / 0.f; if (uec_outside(&c[1].b, rows, off, vp, .03f)) fails++;
    if (!out) fails++; if (fails) { printf("FAIL %d\n", fails); return 1; } printf("Unreal's parts outside the view: %d random boxes judged outside, none with a point in sight\n", out); return 0;
}
