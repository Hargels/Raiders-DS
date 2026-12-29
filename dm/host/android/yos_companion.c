// SPDX-License-Identifier: GPL-3.0-or-later
// Yoshi and the Mysterious Book (update 131072): what the running game holds of the player's progress, for the work on its companion. The game instance has the game's data in one object (gameData_), whose
// parts are each an object: achievements, picture book, characters, world map, tools. Which part is where was read from the reflection tables in this build's main; what lies in them is C++ without such
// a table, so nxhost_yos_dump writes them as they lie in memory into a file the companion's work asked for (YoshiCompanionView). Read only; how an Unreal game is read is ue_live.h's
#include "ue_live.h"
#include <stdio.h>
#include "hle.h"
#include "dm.h"
#include "plat/plat.h"
#include <stdatomic.h>

enum { GI_DATA = 0x2c0, GD_FIRST = 0x28, GD_LAST = 0xe8, OUTER = 0x20 };   // YsGameInstance.gameData_; YsGameData's parts (playData_ to balloonRocketSaveData_)
static const char BUILD[] = "893c30e75521afb8b23326eb6aa0e2dc";
static struct { ue_t u; uint64_t from, to, table; } Y;
static int yos_rd(uint64_t a, void *out, size_t n) { return a > 0xffff && !plat_mem_read(a, out, n); }

// A file of records {where it lay u64, bytes u32, kind u32, name 48} and their bytes; memory that ends early ends the record early
typedef struct { FILE *f; uint64_t seen[4096]; int n; size_t all; } out_t;
static int yos_new(out_t *o, uint64_t a) { for (int i = 0; i < o->n; i++) if (o->seen[i] == a) return 0; if (o->n >= 4096) return 0; o->seen[o->n++] = a; return 1; }
static uint32_t yos_put(out_t *o, uint64_t a, size_t want, uint32_t kind, const char *name) {
    enum { MOST = 1 << 20 }; static uint8_t *b; if (!b && !(b = malloc(MOST))) return 0; if (want > MOST) want = MOST; if (o->all > 48u << 20) return 0;
    size_t n = 0; while (n < want) { size_t k = 4096 - ((a + n) & 4095); if (k > want - n) k = want - n; if (!yos_rd(a + n, b + n, k)) break; n += k; }
    if (!n) return 0; struct { uint64_t a; uint32_t n, kind; char name[48]; } h = {a, (uint32_t)n, kind, {0}}; snprintf(h.name, sizeof h.name, "%s", name); fwrite(&h, sizeof h, 1, o->f); fwrite(b, 1, n, o->f); o->all += n + sizeof h; return (uint32_t)n;
}
/** What the lists and pointers in a piece of memory lead to: a list {where, how many i32, room i32} by its length, another pointer 512 bytes of it */
static void yos_follow(out_t *o, uint64_t a, size_t len, int deep) {
    static uint64_t w[2][512]; uint64_t *q = w[deep & 1]; if (len > sizeof w[0]) len = sizeof w[0]; if (!yos_rd(a, q, len)) return;
    for (size_t i = 0; i + 1 < len / 8; i++) {
        uint64_t p = q[i]; int32_t n[2]; memcpy(n, q + i + 1, 8); if (p <= 0xffffff || (p & 7) || p >= Y.from - (1u << 28) && p < Y.to) continue; char s[48];
        snprintf(s, sizeof s, "%llx+%zx", (unsigned long long)a, i * 8);
        if (n[0] > 0 && n[1] >= n[0] && n[1] < 1 << 18) { if (yos_new(o, p)) yos_put(o, p, (size_t)n[1] * 0x140 < 1 << 20 ? (size_t)n[1] * 0x140 : 1 << 20, 2, s); }
        else if (yos_new(o, p)) { uint32_t got = yos_put(o, p, 512, 3, s); if (deep < 1 && got == 512) yos_follow(o, p, 512, deep + 1); }
    }
}
/** The game's name and object tables: 1 once they are found, 0 not yet, -1 another build */
static int yos_open(void) {
    static _Atomic int looked; ue_t *u = &Y.u;
    if (!atomic_load(&looked)) {
        const char *id = dm_main_build(); if (!id) return 0; int ok = -1;
        if (!strcmp(id, BUILD)) for (int i = 0; i < g_nmod; i++) if (!strcmp(g_mod[i].name, "main")) { u->rd = yos_rd; Y.from = (uint64_t)(uintptr_t)g_mod[i].base + g_mod[i].data_off; Y.to = (uint64_t)(uintptr_t)g_mod[i].base + (g_mod[i].image_size > g_mod[i].size ? g_mod[i].image_size : g_mod[i].size); ok = 1; }
        atomic_store(&looked, ok);
    }
    if (atomic_load(&looked) < 0) return -1;
    if (!u->names || !u->objs) { u->names = u->objs = 0; int ok = ue_find(u, Y.from, Y.to, &Y.table); LOG("the book's companion: the name table %s, the object table %s", u->names ? "found" : "not found", u->objs ? "found" : "not found"); if (!ok) return 0; }
    int32_t cnt[4]; if (yos_rd(Y.table + 16, cnt, 16) && cnt[1] > 0 && cnt[1] <= cnt[0]) u->num = cnt[1];
    return 1;
}

// ---- the player's progress. YsGameData's parts by where they lie in it (reflection), and what lies in them (compared in a running game, 2.0.857: six discoveries made against none)
enum { D_PLAY = 0x28, D_MAP = 0x40, D_FINDS = 0x70, MAP_COURSE = 0x30, MAP_CREATURE = 0x38, MAP_WORLD = 0x48,   // WorldMapData: the habitat being played (none on the map), its creature, the chapter
       FINDS_LIST = 0x90, FIND_ID = 0x28, FIND_FLAGS = 0x30, FIND_MADE = 1,                                      // AchievementsData's list of AchievementsObject: its name, EAchievementsFlag (Achieved, HintOpened, ...)
       PLAY_LIST = 0x28, COURSE_ID = 0x28, COURSE_FLOWERS = 0x40, COURSE_MOST = 0x44,                            // PlayData's list of PlayCourseData
       STATE_TAKEN = 0x430, STATE_HAD = 0x440 };                                                                // CourseGameState: a byte each for the Smiley Flowers taken in this visit and those from before (CountTakenFlower reads them)
static uint64_t yos_find(const char *cls, uint64_t *kept) {   // the one living object of a class; looked for through every object at most once in some seconds
    ue_t *u = &Y.u; if (*kept && ue_alive(u, *kept) && ue_isa(u, *kept, cls)) return *kept;
    *kept = 0; for (int32_t i = u->num - 1; i >= 0; i--) { uint64_t x = ue_obj(u, i); uint32_t f; if (x && yos_rd(x + 8, &f, 4) && !(f & 0x10) && ue_isa(u, x, cls)) { *kept = x; break; } }
    return *kept;
}
static int yos_word(char *out, size_t cap, const char *what, uint64_t at, const char *end) {   // a line of a word and a name in the game; the name without `end`
    uint32_t id; char s[128]; if (!yos_rd(at, &id, 4) || !id || !ue_name(&Y.u, id, s, sizeof s) || !strcmp(s, "None")) return 0;
    size_t n = strlen(s), e = strlen(end); if (n > e && !strcmp(s + n - e, end)) s[n - e] = 0;
    int k = snprintf(out, cap, "%s %s\n", what, s); return k > 0 && (size_t)k < cap ? k : 0;
}
/** The progress as lines of words (YoshiLive.java) into out: how many bytes, 0 before the game has it, -1 when this build cannot be read */
__attribute__((visibility("default"))) int nxhost_yos_live(char *out, size_t cap) {
    ue_t *u = &Y.u; int ok = yos_open(); if (ok <= 0) return ok; static uint64_t game, state; static unsigned turn; turn++;
    if (!(game && ue_alive(u, game)) && turn % 4 != 1) return 0;
    if (!yos_find("YsGameInstance", &game)) return 0;
    uint64_t data = ue_ptr(u, game + GI_DATA), map = ue_ptr(u, data + D_MAP), finds = ue_ptr(u, data + D_FINDS), play = ue_ptr(u, data + D_PLAY), at; if (!data || !map || !finds || !play) return 0;
    size_t n = 0; int here = yos_word(out, cap, "place", map + MAP_COURSE, "_Course"); n += (size_t)here; n += (size_t)yos_word(out + n, cap - n, "chapter", map + MAP_WORLD, "");
    static uint64_t q[4096]; int all = ue_list(u, finds + FINDS_LIST, 4096, &at); if (all <= 0 || !yos_rd(at, q, 8 * (size_t)all)) return 0;
    for (int i = 0; i < all; i++) { uint32_t f; if (q[i] > 0xffff && yos_rd(q[i] + FIND_FLAGS, &f, 4) && (f & FIND_MADE)) n += (size_t)yos_word(out + n, cap - n, "found", q[i] + FIND_ID, ""); }
    if (!here) state = 0; else if (!(state && ue_alive(u, state)) && turn % 4 == 1) yos_find("CourseGameState", &state);
    uint32_t in = 0; if (here) yos_rd(map + MAP_COURSE, &in, 4);
    all = ue_list(u, play + PLAY_LIST, 4096, &at); if (all <= 0 || !yos_rd(at, q, 8 * (size_t)all)) return (int)n;
    for (int i = 0; i < all; i++) {
        struct { uint32_t id, num; uint64_t again; uint32_t no, pad, got, most; } c; if (q[i] <= 0xffff || !yos_rd(q[i] + COURSE_ID, &c, sizeof c) || !c.most || c.most > 8) continue; char w[9]; for (uint32_t k = 0; k < c.most; k++) w[k] = c.got >> k & 1 ? '1' : '0'; w[c.most] = 0;
        if (c.id == in && state) for (int s = 0; s < 2; s++) { uint8_t t[8]; uint64_t p = ue_ptr(u, state + (s ? STATE_HAD : STATE_TAKEN)); if (p && yos_rd(p, t, c.most)) for (uint32_t k = 0; k < c.most; k++) if (t[k] == 1) w[k] = '1'; }
        if (!strchr(w, '1')) continue; int k = yos_word(out + n, cap - n, "flowers", q[i] + COURSE_ID, "_Course"); if (!k || n + (size_t)k + 12 > cap) continue; n += (size_t)k - 1; n += (size_t)snprintf(out + n, cap - n, " %s\n", w);
    }
    return (int)n;
}
__attribute__((visibility("default"))) int nxhost_yos_dump(const char *path) {
    ue_t *u = &Y.u; int ok = yos_open(); if (ok <= 0) return ok;
    static out_t o; memset(&o, 0, sizeof o); o.f = fopen(path, "wb"); if (!o.f) return 0; static int times; int whole = times++ % 4 == 0, parts = 0; uint64_t game = 0;
    // every object {itself, its class, its outer, its name's number, flags}, now and then with the names
    typedef struct { uint64_t o, cls, outer; uint32_t name, flags; } row; row *r = whole ? malloc((size_t)u->num * sizeof *r) : NULL; int nr = 0;
    for (int32_t i = 0; i < u->num; i++) {
        uint64_t x = ue_obj(u, i); struct { uint32_t flags, place; uint64_t cls, name, outer; } h; if (!x || !yos_rd(x + 8, &h, sizeof h) || h.place != (uint32_t)i) continue;
        if (r) r[nr++] = (row){x, h.cls, h.outer, (uint32_t)h.name, h.flags}; if (!game && !(h.flags & 0x10) && ue_isa(u, x, "YsGameInstance")) game = x; if (game && !r) break;
    }
    if (r) { struct { uint64_t a; uint32_t n, kind; char name[48]; } h = {0, (uint32_t)(nr * sizeof *r), 4, "objects"}; fwrite(&h, sizeof h, 1, o.f); fwrite(r, sizeof *r, (size_t)nr, o.f); free(r);
             for (uint32_t b = 0; b < 1024; b++) { uint64_t p = ue_ptr(u, u->names + 8ull * b); if (!p) break; char s[48]; snprintf(s, sizeof s, "names %u", b); yos_put(&o, p, 1 << 17, 5, s); } }
    uint64_t data = game ? ue_ptr(u, game + GI_DATA) : 0;
    if (data) for (uint32_t at = GD_FIRST; at <= GD_LAST; at += 8) {
        uint64_t p = ue_ptr(u, data + at); char c[96], s[48]; if (!p || !ue_oname(u, ue_class(u, p), c, sizeof c)) continue;
        snprintf(s, sizeof s, "%x %.40s", at, c); if (yos_new(&o, p) && yos_put(&o, p, 2048, 1, s)) { parts++; yos_follow(&o, p + 0x28, 2048 - 0x28, 0); }
    }
    fclose(o.f); LOG("the book's companion: %d objects, the game instance %s, %d parts of its data, %zu KiB", u->num, game ? "found" : "not found", parts, o.all >> 10); return parts;
}
