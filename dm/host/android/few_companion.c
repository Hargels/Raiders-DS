// SPDX-License-Identifier: GPL-3.0-or-later
// Fire Emblem: Fortune's Weave (v131072): what the companion screen shows, read from the running game: the route, the date and the deadline, gold and renown, the game's named variables (who
// was met, who joined, when a weekly action or a gift is possible again), supports, the player's units, what is owned, and the states of paralogues, subquests and map spots. Read only, through
// plat_mem_read (a page that went away fails instead of faulting), and only while the companion asks. No function of the game is called and nothing of it is written.
// What the fields mean is from "Fortune's Weave save editing" (github.com/stephenjayakar/fortune_weave_save_editing, CC BY 4.0), a reference of the save format that names the runtime fields
// too; where the objects are in memory was read from this build's code (the game's note, "The companion").
#include "hle.h"
#include "dm.h"
#include "plat/plat.h"
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static const char BUILD[] = "db93b0125f4850601d61c3edde012f8e";
enum { USER = 0x220ab10, CLOCK = 0x222e310, UNITS = 0x220a350, STORE = 0x2231828, ITEMS = 0x22099f8, SIDE = 0x220a060, QUESTS = 0x2209758, SPOTS = 0x222eaf0 };   // in main: pointers to the objects

static uint64_t base(void) {
    static _Atomic uint64_t at; static _Atomic int looked;
    if (!atomic_load(&looked)) { const char *id = dm_main_build(); if (!id) return 0; if (!strcmp(id, BUILD)) for (int i = 0; i < g_nmod; i++) if (!strcmp(g_mod[i].name, "main")) atomic_store(&at, (uint64_t)(uintptr_t)g_mod[i].base); atomic_store(&looked, 1); }
    return atomic_load(&at);
}
static int rd(uint64_t a, void *out, size_t n) { return a >= 0x100000000ull && !plat_mem_read(a, out, n); }
static uint64_t ptr(uint64_t a) { uint64_t v = 0; return rd(a, &v, 8) && !(v & 7) ? v : 0; }
/** The name's hash of a row of the game's tables (its first word: FNV-1 64 of the name; the low half is what the companion compares) */
static uint32_t name(uint64_t row) { uint32_t h = 0; return row && rd(row, &h, 4) ? h : 0; }
typedef struct { uint8_t *p; size_t n, cap; } out_t;
static void put(out_t *o, const void *v, size_t n) { if (o->n + n <= o->cap) memcpy(o->p + o->n, v, n); o->n += n; }
#define PUT(o, type, v) do { type v_ = (type)(v); put(o, &v_, sizeof v_); } while (0)
/** Room for a list's length, and the length once it is known */
static size_t count(out_t *o) { size_t at = o->n; PUT(o, uint32_t, 0); return at; }
static void counted(out_t *o, size_t at, uint32_t n) { if (at + 4 <= o->cap) memcpy(o->p + at, &n, 4); }
/** begin and end of a vector of the game's, checked: how many entries of size each, below 0 when it is none */
static int64_t vec(uint64_t a, uint32_t each, uint32_t most, uint64_t *begin) { uint64_t v[2]; if (!rd(a, v, 16) || v[1] < v[0] || (v[1] - v[0]) % each) return -1; uint64_t n = (v[1] - v[0]) / each; *begin = v[0]; return n <= most ? (int64_t)n : -1; }

/** An item's name by its place in the item table; the places do not move while the game runs */
static uint32_t item(uint64_t rows, uint32_t n, uint32_t i) {
    static uint32_t known[4096]; static uint64_t of; if (of != rows) { memset(known, 0, sizeof known); of = rows; } if (i >= n || i >= 4096) return 0;
    if (!known[i]) known[i] = name(ptr(rows + 8ull * i)); return known[i];
}

// "FEW2"; route, part, chapter, difficulty, scene, 0 0 0 (u8); gold, renown, karma (u32); the time and the deadline (each year u16, month, day, hour, minute u8, 0 u16); the language (8 bytes);
// then lists, each its length (u32) and its entries: variables that are not 0 {name u32, value s32}; supports {pair u32, points u16, level u8, 0}; units of the player's {person u32, class u32,
// force, level, hit points, motivation u8, the experience in 13 skills u16, 0 u16, six things carried u32}; what is owned {item u32, how many u16, 1 when a unit carries it u8, 0}; paralogues, subquests and map spots {name u32, state u8, flags u8, 0 u16};
// the foes on the map {person u32, class u32, force, level, hit points, 0 u8}.
// A name is the low half of FNV-1 64 of the game's own. 0: nothing yet. One caller at a time (the companion's reader thread)
__attribute__((visibility("default"))) int nxhost_few_live(uint8_t *buf, size_t cap) {
    uint64_t b = base(), u = b ? ptr(b + USER) : 0, clk = b ? ptr(b + CLOCK) : 0; if (!u || !clk) return 0;
    uint8_t g[0x58]; int16_t t[12]; if (!rd(u, g, sizeof g) || !rd(clk + 8, t, sizeof t)) return 0; if (t[0] < 1000 || t[0] > 2000 || t[1] < 1 || t[1] > 12 || t[2] < 1 || t[2] > 31) return 0;
    uint32_t w[3]; memcpy(w, g + 0x48, 12); if (g[0x0f] > 9 || g[0x3c] > 3 || g[0x40] > 30 || w[0] > 9999999) return 0;
    out_t o = {buf, 0, cap}; put(&o, "FEW2", 4); PUT(&o, uint8_t, g[0x0f]); PUT(&o, uint8_t, g[0x3c]); PUT(&o, uint8_t, g[0x40]); PUT(&o, uint8_t, g[0x0d]); PUT(&o, uint8_t, g[0x38]); PUT(&o, uint8_t, 0); PUT(&o, uint16_t, 0); put(&o, w, 12);
    for (int k = 0; k < 12; k += 6) { PUT(&o, uint16_t, t[k]); for (int i = 1; i < 5; i++) PUT(&o, uint8_t, t[k + i]); PUT(&o, uint16_t, 0); }
    char lang[8] = "en-US"; const char *e = getenv("DM_LANG"); if (e && *e) { memset(lang, 0, sizeof lang); strncpy(lang, e, 7); } put(&o, lang, 8);
    // the variables: a hash map; its entries hang on one chain from the first: next, hash, name (u64), then a pointer to the variable (main+0x65cd00 returns it), whose value is at 0x20. The variables
    // are 112 bytes each in one pool inside their manager, which is read in pieces: one read for hundreds of them
    enum { POOL = 0x30, EACH = 0x70, MOST = 32767, PIECE = 512 }; static uint32_t key[MOST]; static uint8_t part[PIECE * EACH]; memset(key, 0, sizeof key);
    uint64_t v = ptr(u + 0x30), node = v ? ptr(v + 0x18) : 0, size = 0; if (!v || !rd(v + 0x20, &size, 8) || size > MOST) return 0;
    size_t at = count(&o); uint32_t n = 0, seen = 0;
    while (node && seen <= size) { uint64_t x[4]; if (!rd(node, x, sizeof x) || x[2] != x[1] || (x[0] & 7) || x[3] < v + POOL || (x[3] - v - POOL) % EACH || (x[3] - v - POOL) / EACH >= MOST) return 0; key[(x[3] - v - POOL) / EACH] = (uint32_t)x[2]; node = x[0]; seen++; }
    if (seen != size) return 0;   // (changed meanwhile: the next time)
    for (int i = 0; i < MOST; i += PIECE) {
        int k = MOST - i < PIECE ? MOST - i : PIECE, any = 0; for (int j = 0; j < k; j++) any |= key[i + j] != 0; if (!any) continue; if (!rd(v + POOL + (uint64_t)i * EACH, part, (size_t)k * EACH)) return 0;
        for (int j = 0; j < k; j++) if (key[i + j]) { int32_t x; memcpy(&x, part + j * EACH + 0x20, 4); if (x) { PUT(&o, uint32_t, key[i + j]); PUT(&o, int32_t, x); n++; } }
    } counted(&o, at, n); uint32_t set = n;
    // supports
    uint64_t q, r = ptr(u + 0x80); int64_t m = r ? vec(r + 8, 0x38, 6000, &q) : -1; at = count(&o); n = 0;
    for (int64_t i = 0; i < m; i++) { uint8_t x[0x38]; if (!rd(q + 0x38ull * (uint64_t)i, x, sizeof x)) break; uint16_t p; memcpy(&p, x + 0x0c, 2); if (!p) continue; put(&o, x + 0x30, 4); PUT(&o, uint16_t, p); PUT(&o, uint8_t, x[0x0b]); PUT(&o, uint8_t, 0); n++; } counted(&o, at, n);
    // units, and what they carry
    uint64_t sheet = ptr(b + ITEMS), rows = 0; int64_t nrow = sheet ? vec(sheet + 0x40, 8, 4096, &rows) : -1; if (nrow < 0) nrow = 0; uint32_t has[1500][2], foe[250][3]; size_t nh = 0; uint32_t nf = 0;
    uint64_t pool = ptr(b + UNITS), first = pool ? ptr(pool + 0x38) : 0; at = count(&o); n = 0;
    for (int i = 0; first && i < 250; i++) {
        uint64_t a = first + 0x8b0ull * (unsigned)i, d; uint8_t force = 9, lv[4]; uint16_t s[24]; if (!rd(a + 0x1b8, &d, 8) || !d || !rd(d + 0x10, &force, 1) || (force > 1 && (force < 4 || force > 7))) continue;
        uint32_t who = name(ptr(a + 0x188)); if (!who) continue; rd(a + 0x1f2, &lv[0], 1); rd(a + 0x1ec, &lv[1], 1); rd(a + 0x82a, &lv[2], 1);
        if (force == 1) { uint32_t st = 0; if (!lv[1] || !rd(a + 0x1a0, &st, 4) || (st & 8)) continue; foe[nf][0] = who; foe[nf][1] = name(ptr(a + 0x190)); foe[nf++][2] = 1u | (uint32_t)lv[0] << 8 | (uint32_t)lv[1] << 16; continue; }   // (8: it left the map)
        uint16_t skill[14] = {0}; uint32_t gear[6] = {0}; if (!rd(a + 0x202, skill, 26)) memset(skill, 0, sizeof skill); skill[13] = 0;   // the skills of the unit's class record at 0x200
        if (rd(a + 0x33c, s, sizeof s)) for (int k = 0; k < 6 && nh < 1500; k++) if (s[4 * k]) { has[nh][0] = s[4 * k]; has[nh++][1] = 1u << 16 | 1; gear[k] = item(rows, (uint32_t)nrow, s[4 * k]); }
        PUT(&o, uint32_t, who); PUT(&o, uint32_t, name(ptr(a + 0x190))); PUT(&o, uint8_t, force); PUT(&o, uint8_t, lv[0]); PUT(&o, uint8_t, lv[1]); PUT(&o, uint8_t, lv[2]); put(&o, skill, sizeof skill); put(&o, gear, sizeof gear); n++;
    } counted(&o, at, n);
    // the convoy: twelve bytes a place, how many and the item
    uint64_t c = ptr(b + STORE), box = c ? ptr(c + 0x10) : 0; m = box ? vec(box + 8, 12, 4000, &q) : -1; at = count(&o); n = 0;
    for (size_t i = 0; i < nh; i++) { uint32_t k = item(rows, (uint32_t)nrow, has[i][0]); if (k) { PUT(&o, uint32_t, k); PUT(&o, uint16_t, 1); PUT(&o, uint8_t, 1); PUT(&o, uint8_t, 0); n++; } }
    static uint8_t shelf[4000 * 12]; if (m > 0 && rd(q, shelf, (size_t)m * 12)) for (int64_t i = 0; i < m; i++) { uint16_t x[3]; memcpy(x, shelf + 12 * i, 6); if (!x[1] || !x[2] || x[1] > 999) continue; uint32_t k = item(rows, (uint32_t)nrow, x[2]); if (k) { PUT(&o, uint32_t, k); PUT(&o, uint16_t, x[1]); PUT(&o, uint8_t, 0); PUT(&o, uint8_t, 0); n++; } } counted(&o, at, n);
    // paralogues: a list of pointers to {row, state, flag}
    uint64_t s = ptr(b + SIDE); m = s ? vec(s + 0x10, 8, 64, &q) : -1; at = count(&o); n = 0;
    for (int64_t i = 0; i < m; i++) { uint64_t a = ptr(q + 8ull * (uint64_t)i); uint8_t x[2]; uint32_t k = a ? name(ptr(a)) : 0; if (k && rd(a + 8, x, 2)) { PUT(&o, uint32_t, k); put(&o, x, 2); PUT(&o, uint16_t, 0); n++; } } counted(&o, at, n);
    // subquests: {row, route, state, 0, flags} for every route; the ones of this route that have begun
    uint32_t nq = 0; s = ptr(b + QUESTS); q = s ? ptr(s + 0x10) : 0; if (!q || !rd(s + 0x18, &nq, 4) || nq > 4000) nq = 0; at = count(&o); n = 0;
    for (uint32_t i = 0; i < nq; i++) { struct { uint64_t row; uint8_t route, state, x, flags; uint32_t y; } x; if (!rd(q + 16ull * i, &x, 16)) break; if (x.route != g[0x0f] || !x.state) continue; uint32_t k = name(x.row); if (k) { PUT(&o, uint32_t, k); PUT(&o, uint8_t, x.state); PUT(&o, uint8_t, x.flags); PUT(&o, uint16_t, 0); n++; } } counted(&o, at, n);
    // the map's spots: the newest of the managers the game keeps in a list
    uint64_t last = ptr(b + SPOTS), mgr = last && last != b + SPOTS ? ptr(last + 0x10) : 0; m = mgr ? vec(mgr + 0x30, 8, 2000, &q) : -1; at = count(&o); n = 0;
    for (int64_t i = 0; i < m; i++) { uint64_t a = ptr(q + 8ull * (uint64_t)i); uint32_t k = 0; uint8_t x[3]; if (!a || !rd(a + 0x60, &k, 4) || !rd(a + 0xb0, x, 3) || x[0] < 2) continue; PUT(&o, uint32_t, k); PUT(&o, uint8_t, x[0]); PUT(&o, uint8_t, x[2]); PUT(&o, uint16_t, 0); n++; } counted(&o, at, n);
    at = count(&o); if (o.n + 12ull * nf <= cap) put(&o, foe, 12ull * nf); else nf = 0; counted(&o, at, nf);
    if (o.n > cap) return 0;
    static _Atomic int told; static _Atomic uint32_t lastat = 0xffffffff; uint32_t now = (uint32_t)g[0x0f] << 16 | (uint32_t)g[0x3c] << 8 | g[0x40];   // once a chapter, so a log says whether these places are right
    if (now != atomic_load(&lastat) && atomic_fetch_add(&told, 1) < 40) { atomic_store(&lastat, now); LOG("few companion: route %u part %u chapter %u, %d-%d-%d %d:%02d, deadline %d-%d-%d, %u gold, %u renown, %u variables, %u of them set, %zu bytes", g[0x0f], g[0x3c], g[0x40], t[0], t[1], t[2], t[3], t[4], t[6], t[7], t[8], w[0], w[1], seen, set, o.n); }
    return (int)o.n;
}
