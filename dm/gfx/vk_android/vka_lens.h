// The parts of the picture a companion screen shows (vka_lens.c), free of Vulkan for its unit test (dm/host/tests/t_android_lens.c)
#ifndef VKA_LENS_H
#define VKA_LENS_H
#include <stdint.h>
#include <string.h>
enum { LENS_MAX = 5, LENS_RGBA = 0, LENS_BGRA = 1, LENS_RGB10 = 2 };
typedef struct { int x, y, w, h; } lens_px;
// A part of the picture (x, y, w, h as shares of it, from the top left) in the window texture's texels: inside the crop, at least 1 texel; flip: the texture is stored bottom-up
static inline lens_px lens_rect(const float r[4], int cx, int cy, int cw, int ch, int flip) {
    float v[4]; for (int i = 0; i < 4; i++) v[i] = r[i] > 0 ? (r[i] < 1 ? r[i] : 1) : 0;   // (a NaN: 0)
    int x0 = (int)(v[0] * cw), y0 = (int)(v[1] * ch), x1 = (int)((v[0] + v[2]) * cw + 0.5f), y1 = (int)((v[1] + v[3]) * ch + 0.5f);
    if (x0 > cw - 1) x0 = cw - 1;
    if (y0 > ch - 1) y0 = ch - 1;
    if (x1 > cw) x1 = cw;
    if (y1 > ch) y1 = ch;
    if (x1 <= x0) x1 = x0 + 1;
    if (y1 <= y0) y1 = y0 + 1;
    return (lens_px){cx + x0, cy + (flip ? ch - y1 : y0), x1 - x0, y1 - y0};
}
// w x h texels of the copy to RGBA8 rows from the top, opaque unless alpha asks for the texels' own; step: every step-th texel both ways (a cheap small picture). Returns the bytes written
static inline size_t lens_rows(uint8_t *d, const uint8_t *s, int w, int h, int step, int fmt, int swap_rb, int flip, int alpha) {
    int ow = (w + step - 1) / step, oh = (h + step - 1) / step; uint8_t *d0 = d;
    for (int y = 0; y < oh; y++) {
        int sy = y * step; if (flip) sy = h - 1 - sy;
        const uint8_t *p = s + (size_t)sy * w * 4;
        if (fmt == LENS_RGBA && !swap_rb && step == 1) { memcpy(d, p, (size_t)w * 4); if (!alpha) for (int x = 0; x < w; x++) d[4 * x + 3] = 255; d += (size_t)w * 4; continue; }
        for (int x = 0; x < ow; x++, d += 4) {
            const uint8_t *q = p + (size_t)x * step * 4; uint8_t a = q[0], g = q[1], b = q[2];
            if (fmt == LENS_RGB10) { uint32_t v; memcpy(&v, q, 4); a = (uint8_t)(v >> 2); g = (uint8_t)(v >> 12); b = (uint8_t)(v >> 22); }
            int sw = (fmt == LENS_BGRA) != (swap_rb != 0);
            d[0] = sw ? b : a; d[1] = g; d[2] = sw ? a : b; d[3] = !alpha ? 255 : fmt == LENS_RGB10 ? (uint8_t)((q[3] >> 6) * 85) : q[3];
        }
    }
    return (size_t)(d - d0);
}
#endif
