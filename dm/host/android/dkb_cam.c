// SPDX-License-Identifier: GPL-3.0-or-later
// Donkey Kong Bananza (main v458752): where the player is, which way the camera looks and in which stage, for the companion's radar.
// A scene's camera updater holds its view matrix at +0x58 (a sead::LookAtCamera's: three rows of a rotation and a translation; its place, the point looked at and up follow it. That point
// is by the player: within 6 m of the bananas found on the device, 2026-12-23). The gate dkb_wide.c already has in the updaters' projection update names them, twice when each is made
// (dkb_cam_seen); a new one looks from (0, 0, 10). A room behind a door has a camera of its own, and the layer's stays in memory, still, meanwhile; so the one whose view moved last is
// played. Coming out the game makes the layer's again, often in the same place, WITHOUT opening the layer's file again: a camera made with no stage opened since the one before is
// either the layer's or the same room's once more, and the companion tells which by where it is (nxhost_dkb_stage gives both).
// In menus the game parks the view at (0, 1000, 0): the last place stays then. Read only, through plat_mem_read (a page that went away fails instead of faulting).
#include "hle.h"
#include "dm.h"
#include "plat/plat.h"
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>

enum { NUPD = 8, VIEW = 0x58, LOOK = 0x88 };
typedef struct { uint64_t at; char stage[80], layer[80]; int sure, n; uint64_t made, moved; float m[12]; int told; } cam;   // sure: a stage was opened for it; n: the how many-th made
static cam g_c[NUPD]; static cam *g_cur; static char g_stage[80], g_layer[80]; static int g_opened, g_n; static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;   // all under g_mu
static uint64_t ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000 + (uint64_t)t.tv_nsec / 1000000; }
static int is_layer(const char *s) { size_t n = strlen(s); return n > 10 && !strcmp(s + n - 10, "LevelStage"); }

// [R | t] of a view: rows of length 1, at right angles, right-handed; the eye is -R^T t, the way it looks the third row turned round. 0 = not one, or one at the origin
int dkb_cam_view(const float *m, float *p, float *f) {
    for (int i = 0; i < 12; i++) if (!isfinite(m[i]) || fabsf(m[i]) > 1e5f) return 0;
    for (int r = 0; r < 3; r++) for (int s = r; s < 3; s++) { float d = m[4 * r] * m[4 * s] + m[4 * r + 1] * m[4 * s + 1] + m[4 * r + 2] * m[4 * s + 2]; if (fabsf(d - (r == s)) > 2e-3f) return 0; }
    float det = m[0] * (m[5] * m[10] - m[6] * m[9]) - m[1] * (m[4] * m[10] - m[6] * m[8]) + m[2] * (m[4] * m[9] - m[5] * m[8]); if (det < 0.9f) return 0;
    if (fabsf(m[3]) + fabsf(m[7]) + fabsf(m[11]) < 0.5f) return 0;
    for (int k = 0; k < 3; k++) { p[k] = -(m[k] * m[3] + m[4 + k] * m[7] + m[8 + k] * m[11]); f[k] = -m[8 + k]; }
    return 1;
}
static int fresh(const float *p) { return p[0] == 0 && p[1] == 0 && fabsf(p[2] - 10) < 1e-3f; }
static void name(cam *c, uint64_t t) {   // a camera just made: of the stage opened since the last one was, or of one that is loaded already
    uint64_t at = c->at; memset(c, 0, sizeof *c); c->at = at; c->made = t; c->n = ++g_n; c->sure = g_opened; g_opened = 0;
    snprintf(c->stage, sizeof c->stage, "%s", g_stage); snprintf(c->layer, sizeof c->layer, "%s", g_layer);
}
// An updater's projection update (any of the game's threads; rare: as a scene's cameras are made)
void dkb_cam_seen(uint64_t upd) {
    if (!upd || (upd & 7)) return;
    pthread_mutex_lock(&g_mu); uint64_t t = ms(); cam *c = NULL; float m[12], p[3], f[3];
    for (int i = 0; i < NUPD; i++) if (g_c[i].at == upd) c = &g_c[i];
    if (c) { if (t - c->made > 1500 && !plat_mem_read(upd + VIEW, m, sizeof m) && dkb_cam_view(m, p, f) && fresh(p)) name(c, t); }   // made again in the same place
    else {
        for (int i = 0; i < NUPD; i++) {   // the slot used longest ago, never the played one's
            cam *o = &g_c[i]; if (o == g_cur) continue;
            if (!c || (o->moved > o->made ? o->moved : o->made) < (c->moved > c->made ? c->moved : c->made)) c = o;
        }
        c->at = upd; name(c, t);
    }
    pthread_mutex_unlock(&g_mu);
}
// The stage the game loaded last (hle_fs.c: StageData/<name>.alsarc.zs)
void dkb_note_file(const char *path) {
    const char *p = path ? strstr(path, "StageData/") : NULL; if (!p || strcmp(dm_main_build(), "e25c90c1c136638885659fd55bf8a03b")) return;
    p += 10; size_t n = strcspn(p, "."); if (n < 6 || n >= sizeof g_stage || strncmp(p + n - 5, "Stage", 5)) return;   // (the demos' own pieces)
    pthread_mutex_lock(&g_mu); memcpy(g_stage, p, n); g_stage[n] = 0; g_opened = 1; if (is_layer(g_stage)) memcpy(g_layer, g_stage, sizeof g_layer); pthread_mutex_unlock(&g_mu);
    static _Atomic int k; if (atomic_fetch_add(&k, 1) < 200) LOG("dkb cam: the game opens stage %.*s", (int)n, p);
}
// The player's point: what the camera looks at when the updater says so, else 10 m along the view
static void aim(uint64_t upd, float *p, const float *f) {
    float l[6], n = 0; int ok = !plat_mem_read(upd + LOOK, l, sizeof l);
    if (ok) { float d[3] = {l[3] - l[0], l[4] - l[1], l[5] - l[2]}; n = sqrtf(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
              ok = fabsf(l[0] - p[0]) + fabsf(l[1] - p[1]) + fabsf(l[2] - p[2]) < 0.3f && n > 0.5f && n < 80 && (d[0] * f[0] + d[1] * f[1] + d[2] * f[2]) / n > 0.99f; }
    for (int k = 0; k < 3; k++) p[k] = ok ? l[3 + k] : p[k] + 10 * f[k];
}
// out: the player's place and the way the camera looks (6 numbers); 1 = known. One caller (the companion's thread), as often as it draws
__attribute__((visibility("default"))) int nxhost_dkb_cam(float *out) {
    static float last[6]; static int have; static uint64_t t_log; static int logs; int r = 0;
    pthread_mutex_lock(&g_mu); uint64_t t = ms(); cam *best = NULL; float bp[3], bf[3];
    for (int i = 0; i < NUPD; i++) {
        cam *c = &g_c[i]; float m[12], p[3], f[3]; if (!c->at || plat_mem_read(c->at + VIEW, m, sizeof m) || !dkb_cam_view(m, p, f)) continue;
        if (fresh(p)) { if (c->moved && t - c->made > 1500) name(c, t); c->moved = 0; memcpy(c->m, m, sizeof m); continue; }   // not placed yet
        float d = 0; for (int k = 0; k < 12; k++) d += fabsf(m[k] - c->m[k]);
        if (d > 1e-3f) { if (c->m[0] || c->m[1] || c->m[2]) c->moved = t; memcpy(c->m, m, sizeof m); }
        if (!c->moved) continue;
        // the one that moved last; the present one keeps its place while it moves or everything stands still
        if (!best || (c == g_cur ? c->moved + 150 >= best->moved : best == g_cur ? c->moved > best->moved + 150 : c->moved > best->moved)) { best = c; memcpy(bp, p, sizeof p); memcpy(bf, f, sizeof f); }
    }
    if (best) {
        if (best != g_cur || !best->told) { g_cur = best; best->told = 1; have = 0; LOG("dkb cam: camera %d (slot %d) is played, of stage %s%s%s", best->n, (int)(best - g_c), best->stage[0] ? best->stage : "?", best->sure ? "" : " or ", best->sure ? "" : best->layer); }
        if (!(bp[0] == 0 && bp[2] == 0 && bp[1] == 1000)) { aim(best->at, bp, bf); memcpy(last, bp, 12); memcpy(last + 3, bf, 12); have = 1; }
        if (have) { memcpy(out, last, sizeof last); r = 1; }
        if (have && t - t_log > 20000 && logs < 60) { t_log = t; logs++; LOG("dkb cam: at %.1f %.1f %.1f in %s", last[0], last[1], last[2], best->stage); }
    }
    pthread_mutex_unlock(&g_mu); return r;
}
// The played camera's stage: "<stage>|<the layer loaded last>|<1: the stage was opened for it, 0: it is of either>|<camera's number>"
__attribute__((visibility("default"))) void nxhost_dkb_stage(char *buf, size_t n) {
    if (!n) return;
    pthread_mutex_lock(&g_mu); if (g_cur && g_cur->moved) snprintf(buf, n, "%s|%s|%d|%d", g_cur->stage, g_cur->layer, g_cur->sure, g_cur->n); else buf[0] = 0; pthread_mutex_unlock(&g_mu);
}
