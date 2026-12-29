// SPDX-License-Identifier: MIT
// Mario Kart World's race HUD for the companion screen (KartCompanionView.java): the place, lap, coins, items, a time trial's clock and the racers' faces, from the panes the 2D
// layer draws (mkw_hud.h). The gate mkw_wide.c has before a pane's draw names the pane. The pictures' names only: the companion reads the pictures from the
// player's own game file (nxhost_oot_extract_map). Read only, and only while a companion asks.
#include "hle.h"
#include "mkw_hud.h"
#include <pthread.h>
#include <stdatomic.h>
#include <time.h>
void mkw_map_face(const char *name);   // mkw_map.c
int mkw_map_faces(char *out, int max);
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static mkh_state g_st;
static _Atomic uint64_t g_asked;
static uint64_t ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static int rd(uint64_t a, void *o, size_t n) { return plat_mem_read(a, o, n); }
static int asked(uint64_t now) { uint64_t a = atomic_load_explicit(&g_asked, memory_order_relaxed); return a && (now < a || now - a < 2000000000ull); }
static const char *const KIND[MKH_KINDS] = {"?", "place", "lap", "laps", "coins", "item", "time", "face", "another number"};
static void note(uint64_t p, int kind, const char *says, const mkh_ent *e) {   // what the HUD is made of, once each: what a later build can use. g_mu held
    static uint64_t seen[120]; static int n; if (n >= 120) return;
    uint64_t h = 1469598103934665603ull + (uint64_t)kind, up = mkm_parent(p); const char *s[3] = {MKM_NAME(p), up ? MKM_NAME(up) : "", MKM_NAME(p)[0] == 'P' || says[0] == '(' ? says : ""};
    for (int k = 0; k < 3; k++) for (int i = 0; i < 24 && s[k][i]; i++) h = (h ^ (uint8_t)s[k][i]) * 1099511628211ull;
    for (int i = 0; i < n; i++) if (seen[i] == h) return;
    seen[n++] = h;
    LOG("kart hud: %s: '%.24s' under '%.24s' (%.0f x %.0f) at %.0f,%.0f: \"%s\"", KIND[kind], s[0], s[1], mkm_size(p)[0], mkm_size(p)[1], e ? e->x : 0, e ? e->y : 0, says);
}
static void number(uint64_t p, uint64_t now) {   // a text box beside a plate. g_mu held
    char s[MKH_TEXT]; uint32_t raw[MKH_RAW]; int kind = mkh_kind(p), n = mkh_text(p, rd, s, raw);
    if (s[0]) { mkh_ent *e = mkh_put(&g_st, p, kind, now); memcpy(e->text, s, sizeof e->text); note(p, kind, s, e); return; }
    char x[96] = "(no digits:"; int o = 11; for (int i = 0; i < n && i < 8; i++) o += snprintf(x + o, sizeof x - (size_t)o, " %x", raw[i]);
    uint32_t c = 0, l = 0; rd(p + MKH_TX_COUNT, &c, 4); rd(p + 0x208, &l, 4); snprintf(x + o, sizeof x - (size_t)o, "; %u glyphs, %u of its own)", c, l); note(p, kind, x, NULL);
}
// Before a pane's draw (mkw_map.c). face: not 0 when this is the picture of an icon on the map
void mkw_hud_pane(uint64_t p, uint64_t face) {
    int kind = face ? MKH_FACE : mkh_kind(p), plate = !kind && mkh_plate(p);
    if (!plate && kind != MKH_FACE && kind != MKH_ITEM && kind != MKH_RANK) return;
    uint64_t now = ns(); if (!asked(now)) return;
    if (plate) {
        uint64_t up = mkm_parent(p), q[12]; if (!mkh_addr(up, 8)) return;
        int n = mkh_boxes(up, q, 12, 0); if (!n) return;
        pthread_mutex_lock(&g_mu); for (int i = 0; i < n; i++) number(q[i], now); pthread_mutex_unlock(&g_mu);
        return;
    }
    char nm[MKH_NAME]; int ok = mkh_tex(p, kind, rd, nm); mkh_ent *e = NULL;
    pthread_mutex_lock(&g_mu);
    if (ok && kind != MKH_FACE) { e = mkh_put(&g_st, p, kind, now); snprintf(e->name, sizeof e->name, "%s", nm); }
    char not[MKH_NAME + 24]; if (!ok) snprintf(not, sizeof not, "(not one of its pictures: %s)", nm[0] ? nm : "no name");
    note(p, kind, ok ? nm : not, e);
    pthread_mutex_unlock(&g_mu);
    if (ok && kind == MKH_FACE) mkw_map_face(nm);
}
// "place=5 lap=2/3 coins=12 items=IconItem.005^w,… behind=IconItem.002^w time=1:02.345 faces=<icon>:<texture>,…" (a part only when it is known); returns the length
__attribute__((visibility("default"))) int nxhost_kart_hud(char *out, int max) {
    uint64_t now = ns(); const char *it[2]; char s[16]; int o = 0; if (max < 1) return 0;
    atomic_store_explicit(&g_asked, now, memory_order_relaxed);
    out[0] = 0;
    #define ADD(...) do { if (o < max - 1) { int w_ = snprintf(out + o, (size_t)(max - o), __VA_ARGS__); o += w_ < 0 ? 0 : w_ < max - o ? w_ : max - 1 - o; } } while (0)
    pthread_mutex_lock(&g_mu);
    int r = mkh_rank(&g_st, now), l = mkh_number(&g_st, MKH_LAP, now), z = mkh_number(&g_st, MKH_LAPS, now), c = mkh_number(&g_st, MKH_COIN, now);
    if (r) ADD("place=%d ", r);
    if (l >= 0) { if (z > 0) ADD("lap=%d/%d ", l, z); else ADD("lap=%d ", l); }
    if (c >= 0) ADD("coins=%d ", c);
    int n = mkh_items(&g_st, now, 0, it, 2); for (int i = 0; i < n; i++) ADD("%s%s%s", i ? "," : "items=", it[i], i == n - 1 ? " " : "");
    if (mkh_items(&g_st, now, 1, it, 1)) ADD("behind=%s ", it[0]);
    if (mkh_time(&g_st, now, s)) ADD("time=%s ", s);
    pthread_mutex_unlock(&g_mu);
    if (o < max - 8) { ADD("faces="); o += mkw_map_faces(out + o, max - o); }
    #undef ADD
    return o;
}
