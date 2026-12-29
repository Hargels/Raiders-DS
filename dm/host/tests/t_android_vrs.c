// vka_vrs.h: the shading steps by the GPU's time
#include "../../gfx/vk_android/vka_vrs.h"
#include <assert.h>
#include <stdio.h>
int main(void) {
    vkvrs v = {0}; uint64_t f = 0; const double B = 15.5;
    for (int i = 0; i < 500; i++) assert(vkvrs_tick(&v, ++f, 13, B) == 0);                    // in budget: every pixel
    for (int i = 0; i < 3; i++) assert(vkvrs_tick(&v, ++f, 30, B) == 0); for (int i = 0; i < 40; i++) vkvrs_tick(&v, ++f, 12, B); assert(v.level == 0);   // a single hitch
    int up = 0; while (v.level == 0 && up < 200) { up++; vkvrs_tick(&v, ++f, 18.5, B); } assert(up < 30);
    int two = 0; while (v.level == 1 && two < 200) { two++; vkvrs_tick(&v, ++f, 17.5, B); } assert(two > VKVRS_HOLD && two < 60);
    for (int i = 0; i < 600; i++) vkvrs_tick(&v, ++f, 14.5, B); assert(v.level == 2);         // it helped: held, no step back while a step back would go over again
    uint64_t was = v.last; for (int i = 0; i < 50; i++) vkvrs_tick(&v, was, 40, B); assert(v.level == 2);   // the same frame again tells nothing
    vkvrs_tick(&v, ++f, 0, B); vkvrs_tick(&v, ++f, -1, B); assert(v.level == 2);
    for (int i = 0; i < 400; i++) vkvrs_tick(&v, ++f, 30, B); assert(v.level == VKVRS_MAX);
    for (int i = 0; i < 1000; i++) vkvrs_tick(&v, ++f, 9, B); assert(v.level == 0);
    int flips = 0, l = 0; for (int i = 0; i < 6000; i++) { double ms = 17.4 - 1.6 * v.level; int n = vkvrs_tick(&v, ++f, ms, B); flips += n != l; l = n; } assert(flips <= 2 && l == 2);   // a scene that needs one step and a bit: settles
    assert(vkvrs_budget(0, 0) == 15.5 && vkvrs_budget(0, 60) == 15.5 && vkvrs_budget(12, 30) == 12 && vkvrs_budget(0, 30) > 27 && vkvrs_budget(0, 30) < 28);
    puts("shading steps: up, held, down, settled passed"); return 0;
}
