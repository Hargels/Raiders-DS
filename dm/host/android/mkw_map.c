// SPDX-License-Identifier: MIT
// Mario Kart World's map for the companion screen (KartCompanionView.java): the map's place in the picture and every icon's place on it, read from the panes the 2D layer draws
// (mkw_map.h) at the gate mkw_wide.c already has before each pane's draw. Read only; nothing is looked at while no companion asks (nxhost_kart_map within the last 2 s).
// The course itself: the game opens the course's own map picture, one Layout/MiniMap_<course> file each, as a race loads; the last few names are kept (hle_fs.c's opens) and the
// companion reads that file from the player's own game (nxhost_kart_maps, nxhost_oot_extract_map).
#include "hle.h"
#include "mkw_map.h"
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
void mkw_hud_pane(uint64_t p, uint64_t face);   // mkw_hud.c
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static mkm_state g_st;
static _Atomic uint64_t g_asked;
static uint64_t ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
// The gate before a pane's draw: x23 its global matrix, x22 its size (they belong together: size == matrix - 0x20)
void mkw_map_pane(uint64_t mtx, uint64_t size) {
    uint64_t asked = atomic_load_explicit(&g_asked, memory_order_relaxed);
    if (!asked || size != mtx - 0x20 || mtx < 0x10070 || (mtx & 7)) return;
    uint64_t now = ns(), p = mtx - 0x70;
    if (now - asked > 2000000000ull) return;
    pthread_mutex_lock(&g_mu);
    int was = g_st.mode, k = mkm_pane(&g_st, p, now);
    static int nlog; static uint64_t seen[64];   // the icons' pictures by name, once each: what a later build can tell racers apart by
    static float lw, lh; static int nmap; float w = g_st.x1 - g_st.x0, h = g_st.y1 - g_st.y0;
    if (k == 1 && nmap < 60 && (was != g_st.mode || fabsf(w - lw) > 2 || fabsf(h - lh) > 2)) { nmap++; lw = w; lh = h; LOG("kart map: the %s map is drawn at %.1f,%.1f to %.1f,%.1f (%.0f x %.0f), its picture across %.2f,%.2f down %.2f,%.2f", g_st.mode == MKM_RACE ? "race's" : "free roam", g_st.x0, g_st.y0, g_st.x1, g_st.y1, w, h, g_st.m[0], g_st.m[2], g_st.m[1], g_st.m[3]); }
    if (k == 2 && nlog < 64) {
        uint64_t h = 1469598103934665603ull, up = mkm_parent(p); const char *n = MKM_NAME(p), *u = up ? MKM_NAME(up) : "";
        for (int i = 0; i < 24 && n[i]; i++) h = (h ^ (uint8_t)n[i]) * 1099511628211ull;
        for (int i = 0; i < 24 && u[i]; i++) h = (h ^ (uint8_t)u[i]) * 1099511628211ull;
        int i = 0; while (i < nlog && seen[i] != h) i++;
        if (i == nlog) { seen[nlog++] = h; LOG("kart map: icon picture '%.24s' under '%.24s', %.1f x %.1f, scale %.2f", n, u, mkm_size(p)[0], mkm_size(p)[1], mkm_g(p)[0]); }
    }
    uint64_t face = k == 2 && mkm_is(p, "P_Icon_00") ? p : 0;
    static int most; if (k == 1 && g_st.most > most) { most = g_st.most; int r = 0, y = 0, m = 0; for (int i = 0; i < MKM_ICONS; i++) if (g_st.ic[i].at && now - g_st.ic[i].at < 100000000ull) { r += g_st.ic[i].kind != MKM_ITEM; y += g_st.ic[i].kind == MKM_YOU; m += g_st.ic[i].kind == MKM_ITEM; } LOG("kart map: %d icons in a frame: %d racers (%d with the player's arrow), %d other", most, r, y, m); }
    pthread_mutex_unlock(&g_mu);
    mkw_hud_pane(p, face);
}
// The face of the icon being drawn: the name of the texture its picture shows
void mkw_map_face(const char *name) {
    pthread_mutex_lock(&g_mu); mkm_icon *e = mkm_last(&g_st); if (e) snprintf(e->face, sizeof e->face, "%s", name); pthread_mutex_unlock(&g_mu);
}
int mkw_map_faces(char *out, int max) {   // "<icon>:<texture>,…" for the icons with one, numbered as in mkm_read
    int o = 0; uint64_t now = ns(); pthread_mutex_lock(&g_mu);
    for (int i = 0; i < MKM_ICONS && o < max - 56; i++) if (g_st.ic[i].face[0] && g_st.ic[i].at && now - g_st.ic[i].at < 1000000000ull) o += snprintf(out + o, (size_t)(max - o), "%s%d:%s", o ? "," : "", i, g_st.ic[i].face);
    pthread_mutex_unlock(&g_mu); return o;
}
// mkm_read's numbers; 0 when there are none to give
__attribute__((visibility("default"))) int nxhost_kart_map(float *out, int max) {
    uint64_t now = ns(); atomic_store_explicit(&g_asked, now, memory_order_relaxed);
    pthread_mutex_lock(&g_mu); int n = mkm_read(&g_st, now, out, max); pthread_mutex_unlock(&g_mu);
    return n;
}

enum { FILES = 8 };
static struct { char name[120]; uint64_t at; } g_file[FILES];   // under g_fmu
static pthread_mutex_t g_fmu = PTHREAD_MUTEX_INITIALIZER;
// The game opened a file (hle_fs.c, for names with Layout/MiniMap_ in them)
void mkw_note_file(const char *path) {
    const char *p = path ? strstr(path, "Layout/MiniMap_") : NULL;
    if (!p || !strstr(p, ".bntx") || strlen(p) >= sizeof g_file[0].name) return;   // (MiniMap_01's own layout is no picture)
    pthread_mutex_lock(&g_fmu);
    int k = 0; for (int i = 0; i < FILES; i++) { if (!strcmp(g_file[i].name, p)) { k = i; break; } if (g_file[i].at < g_file[k].at) k = i; }
    int again = !strcmp(g_file[k].name, p);
    if (!again) snprintf(g_file[k].name, sizeof g_file[k].name, "%s", p);
    g_file[k].at = ns();
    pthread_mutex_unlock(&g_fmu);
    static _Atomic int n; if (!again && atomic_fetch_add(&n, 1) < 60) LOG("kart map: the game opens %s", p);
}
// Their names, the last opened first, a line each. Returns the length
__attribute__((visibility("default"))) int nxhost_kart_maps(char *out, int max) {
    int o = 0; uint64_t below = UINT64_MAX; if (max < 1) return 0;
    pthread_mutex_lock(&g_fmu);
    for (;;) {
        int k = -1; for (int i = 0; i < FILES; i++) if (g_file[i].at && g_file[i].at < below && (k < 0 || g_file[i].at > g_file[k].at)) k = i;
        if (k < 0 || o + (int)strlen(g_file[k].name) + 2 > max) break;
        below = g_file[k].at; o += snprintf(out + o, (size_t)(max - o), "%s\n", g_file[k].name);
    }
    pthread_mutex_unlock(&g_fmu);
    out[o] = 0; return o;
}
