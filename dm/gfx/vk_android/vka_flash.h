// SPDX-License-Identifier: GPL-3.0-or-later
// Finds one- to three-frame flashes in the game's own picture (vka_flash.c, DM_VK_FLASH_LOG): each frame as a grid of mean colours, a cell that jumps and is back where it was
// after at most three frames counts. A camera move changes cells for good, or few of them. Free of Vulkan for its unit test (dm/host/tests/t_android_flash.c)
#ifndef VKA_FLASH_H
#define VKA_FLASH_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
enum { VFL_W = 32, VFL_H = 18, VFL_N = VFL_W * VFL_H, VFL_RING = 5, VFL_LONG = 3, VFL_JUMP = 32, VFL_BACK = 11, VFL_CELLS = VFL_N / 25 };   // cells; frames kept, the longest flash; a jump and a return, of 255; the least cells (4 %)
typedef struct { uint64_t id; uint8_t c[VFL_N][3]; } vfl_grid;
typedef struct { vfl_grid g[VFL_RING]; int n; uint64_t told; } vfl_watch;   // told: the last frame of the flash reported last
typedef struct { uint64_t id; int len, cells, x0, y0, x1, y1; int was[3], is[3]; } vfl_flash;
static inline int vfl_far(const uint8_t *a, const uint8_t *b) { int m = 0; for (int k = 0; k < 3; k++) { int d = abs(a[k] - b[k]); if (d > m) m = d; } return m; }
// The next frame: 1 with out filled when a flash has just ended before it. A gap in the frames (id not the last one's successor) starts over
static inline int vfl_add(vfl_watch *w, const vfl_grid *g, vfl_flash *out) {
    if (w->n && g->id != w->g[(w->n - 1) % VFL_RING].id + 1) w->n = 0;
    w->g[w->n++ % VFL_RING] = *g;
    int best = 0;
    for (int len = 1; len <= VFL_LONG && len + 2 <= w->n; len++) {
        const vfl_grid *a = &w->g[(w->n - len - 2) % VFL_RING], *z = &w->g[(w->n - 1) % VFL_RING];
        if (w->told && a->id <= w->told) continue;   // (it begins in the flash reported before: the good frames between two flashes are not one)
        vfl_flash f = {.id = a->id + 1, .len = len, .x0 = VFL_W, .y0 = VFL_H}; long was[3] = {0}, is[3] = {0};
        for (int i = 0; i < VFL_N; i++) {
            if (vfl_far(a->c[i], z->c[i]) > VFL_BACK) continue;
            int all = 1; const uint8_t *m = NULL;
            for (int j = 1; j <= len && all; j++) { m = w->g[(w->n - len - 2 + j) % VFL_RING].c[i]; all = vfl_far(m, a->c[i]) >= VFL_JUMP && vfl_far(m, z->c[i]) >= VFL_JUMP; }
            if (!all) continue;
            int x = i % VFL_W, y = i / VFL_W; f.cells++;
            if (x < f.x0) f.x0 = x;
            if (x > f.x1) f.x1 = x;
            if (y < f.y0) f.y0 = y;
            if (y > f.y1) f.y1 = y;
            for (int k = 0; k < 3; k++) { was[k] += a->c[i][k]; is[k] += m[k]; }
        }
        if (f.cells < VFL_CELLS || f.cells <= best) continue;
        best = f.cells; for (int k = 0; k < 3; k++) { f.was[k] = (int)(was[k] / f.cells); f.is[k] = (int)(is[k] / f.cells); }
        *out = f;
    }
    if (best) w->told = out->id + (uint64_t)out->len - 1;
    return best > 0;
}
#endif
