// SPDX-License-Identifier: GPL-3.0-or-later
// A book's page being turned, drawn by the CPU (Native.pageTurn; the second screen of the heavier games is not the GPU's, CoverActivity.byGpu). The sheet bends round a cylinder that
// travels from the right edge to the spine at the left: before it the sheet lies flat, on it the print climbs and goes over, behind it the sheet's back lies on top, moving left. Each
// pixel is looked up from the distance n to the cylinder's foot line: the flat parts are copied row by row, only the bend, the back and the shadows are computed
#pragma once
#include <math.h>
#include <stdint.h>
#include <string.h>

static inline uint32_t pt_mul(uint32_t p, int f) {   // p times f / 256, opaque
    return 0xFF000000u | ((((p & 0xFF00FFu) * (uint32_t)f) >> 8) & 0xFF00FFu) | ((((p & 0xFF00u) * (uint32_t)f) >> 8) & 0xFF00u);
}
static inline uint32_t pt_mix(uint32_t a, uint32_t b, int t) {   // a at t = 0, b at 256
    uint32_t rb = (((a & 0xFF00FFu) * (uint32_t)(256 - t) + (b & 0xFF00FFu) * (uint32_t)t) >> 8) & 0xFF00FFu, g = (((a & 0xFF00u) * (uint32_t)(256 - t) + (b & 0xFF00u) * (uint32_t)t) >> 8) & 0xFF00u;
    return 0xFF000000u | rb | g;
}
static inline uint32_t pt_at(const uint32_t *p, int w, int h, float x, float y) {   // bilinear, x and y in pixels with the centres at .5
    x -= .5f; y -= .5f; if (x < 0) x = 0; if (y < 0) y = 0; int i = (int)x, j = (int)y, fx = (int)((x - (float)i) * 256), fy = (int)((y - (float)j) * 256), i1 = i + 1 < w ? i + 1 : (i = w - 1), j1 = j + 1 < h ? j + 1 : (j = h - 1);
    return pt_mix(pt_mix(p[j * w + i], p[j * w + i1], fx), pt_mix(p[j1 * w + i], p[j1 * w + i1], fx), fy);
}

// over: the sheet that turns, under: the page below it, out: the picture, all w x h ARGB. at: 0 the sheet lies flat, 1 it is gone. tilt: the foot line's lean in radians (above 0 the lower
// corner leads), which straightens out on the way. paper: the colour of the sheet's back
static void page_turn(const uint32_t *restrict over, const uint32_t *restrict under, uint32_t *restrict out, int w, int h, float at, float tilt, uint32_t paper) {
    if (at <= 0) { memcpy(out, over, (size_t)w * (size_t)h * 4); return; }
    if (at >= 1) { memcpy(out, under, (size_t)w * (size_t)h * 4); return; }
    enum { N = 512 };
    const float PI = 3.14159265f, R = (float)w * .115f, S = R * 1.25f, D = R * .8f, foot0 = (float)w + (float)h / 2 * tanf(fabsf(tilt)), foot = foot0 + at * (-R - foot0);
    const float a = tilt * (1 - at), c = cosf(a), s = sinf(a), fade = fminf(1, (1 - at) * 7), W = (float)w, H = (float)h;
    float arc[N + 1]; int front[N + 1], back[N + 1];
    for (int i = 0; i <= N; i++) { float q = asinf((float)i / N); arc[i] = q * R; front[i] = (int)(256 * (1 - .30f * (1 - cosf(q)))); back[i] = (int)(256 * (.70f + .27f * cosf(q))); }
    for (int y = 0; y < h; y++) {
        const float py = (float)y + .5f, n0 = (.5f - foot) * c + (py - H / 2) * s, edge = (W - foot) * c + (py - H / 2) * s;   // n at x = 0, and at the sheet's right edge
        const float lift = fmaxf(0, fminf(1, edge / (R * 1.9f))) * fade;
        uint32_t *o = out + (size_t)y * (size_t)w; const uint32_t *ov = over + (size_t)y * (size_t)w, *un = under + (size_t)y * (size_t)w;
        if (edge <= 0) { memcpy(o, ov, (size_t)w * 4); continue; }
        // left of x0: flat and out of the back's shadow (its edge is where x + (pi R - 2 n) c = w); right of x1: the page below, out of the bend's shadow
        float xb = (W + D - (PI * R - 2 * n0) * c) / (1 - 2 * c * c), xf = -n0 / c;   // (1 - 2 c c < 0: the back's end moves left as x grows)
        int x0 = (int)fminf(xb, xf), x1 = (int)ceilf((R + S - n0) / c); if (x0 < 0) x0 = 0; if (x0 > w) x0 = w; if (x1 > w) x1 = w; if (x1 < x0) x1 = x0;
        memcpy(o, ov, (size_t)x0 * 4); memcpy(o + x1, un + x1, (size_t)(w - x1) * 4);
        for (int x = x0; x < x1; x++) {
            const float px = (float)x + .5f, n = n0 + (float)x * c; uint32_t p; float m;   // m: how far along the sheet the back's point lies from here
            int k = 0;
            if (n >= R) { float d = 1 - (n - R) / S; o[x] = pt_mul(un[x], 256 - (int)(104 * d * d * lift)); continue; }
            if (n >= 0) {
                k = (int)(n / R * N); float al = W - (px + (arc[k] - n) * c), sy = py + (arc[k] - n) * s;
                p = pt_mul(un[x], 256 - (int)(104 * lift));
                if (al > 0 && sy > 0 && sy < H) { uint32_t q = pt_mul(pt_at(over, w, h, W - al, sy), front[k]); p = al < 1 ? pt_mix(p, q, (int)(al * 256)) : q; }
                m = PI * R - arc[k] - n;
            } else { p = ov[x]; m = PI * R - 2 * n; }
            const float al = W - (px + m * c), sy = py + m * s; const int in = sy > 0 && sy < H;
            if (al > 0 && in) {
                uint32_t q = over[(size_t)(int)sy * (size_t)w + (size_t)(int)(W - al)]; q = pt_mul(pt_mix(paper, q, 34), n >= 0 ? back[k] : 248);
                if (al < 2.5f) q = pt_mul(q, 236);   // the sheet's cut edge
                p = al < 1 ? pt_mix(p, q, (int)(al * 256)) : q;
            } else if (n < 0 || al > -D) { float d = 1 + al / D; if (al > 0) d = 1 - fminf(1, fmaxf(-sy, sy - H) / D); if (d > 0) p = pt_mul(p, 256 - (int)(70 * d * d * fade * fminf(1, lift * 1.2f))); }
            o[x] = p;
        }
    }
}
