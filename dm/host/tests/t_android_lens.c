// vka_lens.h: a companion screen's parts of the picture in texels, and their rows to RGBA8
#include "../../gfx/vk_android/vka_lens.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
int main(void) {
    lens_px p = lens_rect((float[4]){.75f, .25f, .25f, .5f}, 0, 0, 1280, 720, 0);
    assert(p.x == 960 && p.y == 180 && p.w == 320 && p.h == 360);
    p = lens_rect((float[4]){.75f, .75f, .25f, .25f}, 0, 1440, 1280, 720, 1);   // a bottom-up texture: the picture's bottom is the crop's first rows
    assert(p.y == 1440 && p.h == 180);
    srand(1);
    for (int i = 0; i < 200000; i++) {   // any request stays inside the crop and is never empty
        float r[4]; for (int k = 0; k < 4; k++) r[k] = i % 997 == 0 ? NAN : (rand() % 4000 - 1000) / 1000.f;
        int cw = 1 + rand() % 3840, ch = 1 + rand() % 2160; p = lens_rect(r, 7, 9, cw, ch, i & 1);
        assert(p.w >= 1 && p.h >= 1 && p.x >= 7 && p.y >= 9 && p.x + p.w <= 7 + cw && p.y + p.h <= 9 + ch);
    }
    uint8_t s[2 * 3 * 4], d[2 * 3 * 4]; for (int i = 0; i < 24; i++) s[i] = (uint8_t)i;
    assert(lens_rows(d, s, 2, 3, 1, LENS_RGBA, 0, 0, 0) == 24 && d[0] == 0 && d[3] == 255 && d[20] == 20);
    lens_rows(d, s, 2, 3, 1, LENS_BGRA, 0, 1, 0); assert(d[0] == 18 && d[1] == 17 && d[2] == 16);   // bottom row first, red and blue exchanged
    lens_rows(d, s, 2, 3, 1, LENS_BGRA, 1, 0, 0); assert(d[0] == 0 && d[2] == 2);
    assert(lens_rows(d, s, 2, 3, 2, LENS_RGBA, 0, 0, 0) == 8 && d[4] == 16);   // every second texel: 1 x 2
    uint32_t v = 1023u | 512u << 10 | 4u << 20; lens_rows(d, (uint8_t *)&v, 1, 1, 1, LENS_RGB10, 0, 0, 0); assert(d[0] == 255 && d[1] == 128 && d[2] == 1);
    assert(lens_rows(d, s, 2, 3, 1, LENS_RGBA, 0, 0, 1) == 24 && d[3] == 3 && d[23] == 23); lens_rows(d, s, 2, 3, 1, LENS_BGRA, 0, 0, 1); assert(d[0] == 2 && d[3] == 3);   // their own alpha
    puts("lens: parts, rows, formats passed"); return 0;
}
