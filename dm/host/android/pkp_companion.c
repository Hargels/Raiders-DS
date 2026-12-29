// SPDX-License-Identifier: GPL-3.0-or-later
// Pokemon Pokopia (main 3.0.0 and 2.0.1): what the companion screen shows, read from the running game: where the player is and which way the camera looks, the Pokemon around, the bag and
// the boxes of the area, what the Pokedex and the other lists know, the jobs under way. Read only, through plat_mem_read (a page that went away fails instead of faulting), and only while
// the companion asks. No function of the game is called and nothing of it is written.
// Where these things are is from Recompia (github.com/Dittobyte/Recompia, rev 67b72f29, GPL-3.0-or-later: runtime/games/pkp/core/pkp_layout.h and its 2.0.1 table, pkp_items.h,
// pkp_journal_items.cpp, world/shared/pkp_world_residents.cpp, render/pkp_view_projection.h).
#include "hle.h"
#include "dm.h"
#include "plat/plat.h"
#include <math.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *build;
    // in main
    uint32_t players, root, state, views, lang, stage, goals, slot_n, slot_at, cab_n, cab_at, kinds, vt_slot, vt_res;
    // in the player manager, a player, a resident
    uint32_t me, res, nres, pos, turn, chara;
    // in the game's state
    uint32_t gstage, session;
    // in the save block
    uint32_t common, boxes, nboxes, cabs, dex, hab, recipe, cook, item, nitem, goal, money, time, day, weather, status, ai, craft;
    uint32_t goal_list, goal_n;
    // in the stage's block (stage): who hides at a habitat now, the area's habitats (0: not known for this version)
    uint32_t wild, spots;
} pkp_at;
static const pkp_at AT[] = {
    {"24b7f2793553d9d274609fdd0db4b90f",   // 3.0.0
     0x36e3e70, 0x36e3e78, 0x36e3c50, 0x36e3c98, 0x3852570, 0x35fa568, 0x36e8070, 0x29531b0, 0x29531f8, 0x2953240, 0x2953288, 0x294ff00, 0x33961f8, 0x3399840,
     0x38, 0x58, 128, 0x2200, 0x25ac, 0x3a9c, 0x30, 0xb0,
     0x1401df0, 0x1417e78, 31465, 0xa310e8, 0x717e7c, 0x71667c, 0x6ed4cc, 0x75de9c, 0x6f3859, 6000, 0x718d86, 0x75f794, 0x4b1d38, 0x1400b04, 0x1400f1e, 0x855ce0, 0x7d28d8, 0x62820, 0x18184, 0x18670, 0xa638e0, 0xa63b78},
    {"76a489f3bd3642fa5e18bd83d32c98ba",   // 2.0.1
     0x3561928, 0x3561930, 0x3561710, 0x3561758, 0x36ca680, 0x3483b60, 0x3565170, 0x280baf0, 0x280bb2e, 0x280bb6c, 0x280bbaa, 0x2808bcc, 0x322c1d8, 0x322f7f8,
     0x30, 0x50, 64, 0x20c0, 0x2404, 0x382c, 0x18, 0x90,
     0x13d4920, 0x13ea9a8, 30633, 0xa0ee28, 0x6fa1a4, 0x6f89a4, 0x6cfdec, 0x740158, 0x6d6179, 4600, 0x6fb0ae, 0x7416ac, 0x4a5418, 0x13d363c, 0x13d3a56, 0x835af0, 0x7b26e8, 0x62820, 0x18114, 0x18600, 0, 0},
};
enum { NCHARA = 1050, NDEX = 1024, NHAB = 512, NRECIPE = 1500, NCOOK = 101, NBAG = 130, NCOMMON = 1509, NCAB = 0x610, NGOAL = 0x4b0, TOWN = 0x11, NWILD = 20, NSPOT = 0x401 };

static const pkp_at *at(uint64_t *base) {
    static const pkp_at *_Atomic known; static _Atomic uint64_t main_base; static _Atomic int looked;
    if (!atomic_load(&looked)) {
        const char *id = dm_main_build(); if (!id) return NULL;
        for (int i = 0; i < g_nmod; i++) if (!strcmp(g_mod[i].name, "main"))
            for (size_t k = 0; k < sizeof AT / sizeof *AT; k++) if (!strcmp(id, AT[k].build)) { atomic_store(&main_base, (uint64_t)(uintptr_t)g_mod[i].base); atomic_store(&known, &AT[k]); }
        atomic_store(&looked, 1);
    }
    *base = atomic_load(&main_base); return *base ? atomic_load(&known) : NULL;
}
static int rd(uint64_t a, void *out, size_t n) { return a >= 0x100000000ull && !plat_mem_read(a, out, n); }
static uint64_t ptr(uint64_t a) { uint64_t v = 0; return rd(a, &v, 8) && !(v & 7) ? v : 0; }
static int real(const float *p) { for (int i = 0; i < 3; i++) if (!isfinite(p[i]) || fabsf(p[i]) > 2e5f) return 0; return 1; }
typedef struct { uint8_t *p; size_t n, cap; } out_t;
static void put(out_t *o, const void *v, size_t n) { if (o->n + n <= o->cap) memcpy(o->p + o->n, v, n); o->n += n; }
#define PUT(o, type, v) do { type v_ = (type)(v); put(o, &v_, sizeof v_); } while (0)

// A habitat that stands in the area (0x28 bytes): its corners (s16 x y z twice), the cell a Pokemon comes to (s16 at +0x14), which habitat (u16 at +0x1c). A cell's middle in the
// game's units. main 3.0.0: 0xa184a0 writes one, 0xa1944c reads which habitat it is
typedef struct { uint16_t kind; int16_t at[3]; } spot_t;
static int spot(const uint8_t *e, spot_t *s) { memcpy(&s->kind, e + 0x1c, 2); memcpy(s->at, e + 0x14, 6); return s->kind && s->kind <= 500; }
static void middle(const spot_t *s, float *q) { for (int i = 0; i < 3; i++) q[i] = i == 1 ? 100.0f * s->at[1] : 100.0f * s->at[i] - 102400 + 50; }
// The place: "PKL1", flags (1 a player, 2 the camera's way is known, 4 an online session, 8 a visitor in it, 32 the camera's right is the other way round), the area, weather, language, 0; the time of day (seconds), the player's
// x y z, the way they face, the camera's way over the ground (x, z), then how many Pokemon there are near and for each its number (u16), 0 (u16) and x y z. In the game's units, 100 a block.
// Then who hides at a habitat (the grass shakes; the game has chosen who it is by then, main 3.0.0 0x670014): how many, and for each its number, the habitat, which of the area's
// habitats, an item's number or 0 (u16 x4), x y z. Nobody for a visitor (it is the host's to say) or a version whose place for it is not known
__attribute__((visibility("default"))) int nxhost_pkp_live(uint8_t *buf, size_t cap) {
    uint64_t b; const pkp_at *t = at(&b); if (!t) return 0;
    uint64_t pm = ptr(b + t->players), root = ptr(b + t->root), gs = ptr(b + t->state), me = pm ? ptr(pm + t->me) : 0; if (!pm || !root || !me) return 0;
    float p[3], face = 0, way[2] = {0, 0}, day = 0; uint8_t area = 0, sess = 0, sky = 0; uint32_t flags = 0, lang = 1;
    if (!rd(me + t->pos, p, sizeof p) || !real(p) || (p[0] == 0 && p[1] == 0 && p[2] == 0)) return 0;
    flags |= 1; rd(me + t->turn, &face, 4); if (!isfinite(face)) face = 0;
    if (gs) { rd(gs + t->gstage, &area, 1); rd(gs + t->session, &sess, 1); } if (sess & 1) flags |= 4; if (sess & 4) flags |= 8;
    rd(root + t->day, &day, 4); rd(root + t->weather, &sky, 1); if (!(day >= 0 && day < 86401)) day = -1;
    uint64_t l = ptr(b + t->lang); if (l) { rd(l, &lang, 4); if (lang > 8) lang = 1; }
    // the camera the game made its last picture with: its eye and the point it looks at. It must be about the player, or it is another scene's
    uint64_t v = ptr(b + t->views); float e[8];
    if (v && rd(v + 0x49b0 + 0x10, e, sizeof e) && real(e) && real(e + 4)) {
        float dx = e[4] - e[0], dz = e[6] - e[2], n = hypotf(dx, dz), far = hypotf(hypotf(e[4] - p[0], e[6] - p[2]), e[5] - p[1]);
        if (n > 1 && far < 3000) { way[0] = dx / n; way[1] = dz / n; flags |= 2;
            // which side is right is read, not assumed: the picture's x grows along the first column of the camera's world-to-picture matrix
            float m[12]; if (rd(v + 0x49b0 + 0x100, m, sizeof m)) { float side = -m[0] * way[1] + m[8] * way[0]; if (side < 0) flags |= 32; static _Atomic int told; if (side != 0 && !atomic_exchange(&told, 1)) LOG("pkp companion: the camera's right is %s (%.3f)", side < 0 ? "the other way round" : "as a right-handed one's", side); }
        }
    }
    out_t o = {buf, 0, cap};
    put(&o, "PKL1", 4); PUT(&o, uint32_t, flags); PUT(&o, uint8_t, area); PUT(&o, uint8_t, sky); PUT(&o, uint8_t, lang); PUT(&o, uint8_t, 0); PUT(&o, float, day); put(&o, p, 12); PUT(&o, float, face); put(&o, way, 8);
    size_t count = o.n; uint32_t n = 0; PUT(&o, uint32_t, 0);
    uint64_t who[128]; if (!rd(pm + t->res, who, 8 * t->nres)) return o.n <= cap ? (int)o.n : 0;
    for (uint32_t i = 0; i < t->nres; i++) {
        uint64_t a = who[i], vt; uint32_t c; float q[3]; if (!a || (a & 7) || !rd(a, &vt, 8) || vt != b + t->vt_res) continue;
        if (!rd(a + t->chara, &c, 4) || c >= NCHARA || !rd(a + t->pos, q, sizeof q) || !real(q)) continue;
        PUT(&o, uint16_t, c); PUT(&o, uint16_t, 0); put(&o, q, 12); n++;
    }
    size_t hid = o.n; uint32_t nh = 0; PUT(&o, uint32_t, 0); uint64_t ss = t->wild && !(flags & 8) ? ptr(ptr(b + t->stage)) : 0; uint8_t w[NWILD * 32];
    if (ss && rd(ss + t->wild + 8, w, sizeof w)) for (int i = 0; i < NWILD; i++) {
        const uint8_t *e = w + 32 * i; uint32_t id; uint16_t kind, c, item; float q[3], m[3]; memcpy(&id, e, 4); memcpy(&kind, e + 4, 2); memcpy(&c, e + 6, 2); c = c && c < 0x400 ? (uint16_t)(c + 4) : 0; memcpy(&item, e + 8, 2);   // (kept without the four people the list of characters begins with, main 3.0.0 0x2aa0f4)
        memcpy(q, e + 0x10, 12);
        uint8_t r[0x28]; spot_t s; if (!c || c >= NCHARA || !id || id >= NSPOT || !rd(ss + t->spots + id * 0x28ull, r, sizeof r) || !spot(r, &s)) continue;
        middle(&s, m); if (!real(q) || hypotf(q[0] - m[0], q[2] - m[2]) > 2000) memcpy(q, m, sizeof q);
        PUT(&o, uint16_t, c); PUT(&o, uint16_t, s.kind); PUT(&o, uint16_t, id); PUT(&o, uint16_t, item); put(&o, q, 12); nh++;
    }
    if (o.n > cap) return 0;
    memcpy(buf + count, &n, 4); memcpy(buf + hid, &nh, 4); return (int)o.n;
}

static int part(out_t *o, uint64_t a, size_t n) { if (o->n + n > o->cap) { o->n += n; return 0; } int ok = rd(a, o->p + o->n, n); if (!ok) memset(o->p + o->n, 0, n); o->n += n; return ok; }
static void slots(out_t *o, const uint8_t *s, uint32_t n) {   // 16 bytes each: the kind of thing it is, a word whose low 13 bits are the item, a count
    for (uint32_t i = 0; i < n; i++) { uint32_t w; memcpy(&w, s + 16 * i + 8, 4); PUT(o, uint16_t, w & 0x1fff); PUT(o, uint16_t, w & 0x1fff ? s[16 * i + 12] : 0); }
}
// What the save knows, as the game holds it now: "PKS1", flags (as above; 16: goals could be read), coins, the seconds played (f64), the area, 0 0 0, goals done and not yet claimed, how
// many items the history has; the bag's 130 slots (item u16, count u16); a byte for each of the 1,024 Pokedex places, 512 habitats, 1,500 recipes, 101 dishes and every item; for each of
// the 1,050 Pokemon 32 bytes (CHARA below); the boxes that stand in the area and hold something: type u8, 0, number u16, cell u16 x3, slots u16, how many are used u16, and those;
// the habitats that stand in the area: which one of the area's (u16), which habitat (u16), its middle x y z (f32), who lives there (u16, 0 nobody), 0 (u16)
__attribute__((visibility("default"))) int nxhost_pkp_save(uint8_t *buf, size_t cap) {
    uint64_t b; const pkp_at *t = at(&b); if (!t) return 0;
    uint64_t r = ptr(b + t->root), gs = ptr(b + t->state), pm = ptr(b + t->players); if (!r || !pm || !ptr(pm + t->me)) return 0;
    uint8_t area = 0, sess = 0, own = 0; if (gs) { rd(gs + t->gstage, &area, 1); rd(gs + t->session, &sess, 1); rd(gs + 0x11, &own, 1); }
    uint32_t flags = 1 | (sess & 1 ? 4 : 0) | (sess & 4 ? 8 : 0), coins = 0, done = 0; double played = 0;
    uint64_t bag = r + t->common + (area == TOWN || ((sess & 5) == 5 && !(own & 1)) ? 0x10 : 0x830), vt = 0;   // the online bag on the shared island and as a visitor
    if (!rd(bag, &vt, 8) || vt != b + t->vt_slot || !rd(r + t->time, &played, 8) || !(played >= 0 && played < 1e9)) return 0;   // not the save block (yet)
    rd(r + t->money, &coins, 4); if (coins > 999999) coins = 0;
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER; static uint8_t *w; enum { WORK = 0x90000 };   // (31,465 slots of 16 bytes)
    pthread_mutex_lock(&mu); if (!w && !(w = malloc(WORK))) { pthread_mutex_unlock(&mu); return 0; }
    uint64_t cm = ptr(b + t->goals); int16_t ng = 0; uint16_t ids[0x276];
    if (cm && rd(cm + t->goal_n, &ng, 2) && ng > 0 && ng <= 0x276 && rd(cm + t->goal_list, ids, 2u * (unsigned)ng)) { flags |= 16; for (int i = 0; i < ng; i++) { uint8_t s = 0; if (ids[i] && ids[i] <= NGOAL && rd(r + t->goal + ids[i] * 0xd8ull, &s, 1) && s == 3) done++; } }
    out_t o = {buf, 0, cap};
    put(&o, "PKS1", 4); PUT(&o, uint32_t, flags); PUT(&o, uint32_t, coins); PUT(&o, double, played); PUT(&o, uint8_t, area); PUT(&o, uint8_t, 0); PUT(&o, uint16_t, 0); PUT(&o, uint32_t, done); PUT(&o, uint32_t, t->nitem);
    if (rd(bag, w, NBAG * 16)) slots(&o, w, NBAG); else { memset(w, 0, NBAG * 16); slots(&o, w, NBAG); }
    part(&o, r + t->dex, NDEX);
    if (rd(r + t->hab, w, NHAB * 12)) for (int i = 0; i < NHAB; i++) PUT(&o, uint8_t, i <= 500 ? w[12 * i] : 0); else for (int i = 0; i < NHAB; i++) PUT(&o, uint8_t, 0);
    if (rd(r + t->recipe, w, NRECIPE * 6)) for (int i = 0; i < NRECIPE; i++) PUT(&o, uint8_t, w[6 * i + 4]); else for (int i = 0; i < NRECIPE; i++) PUT(&o, uint8_t, 0);
    part(&o, r + t->cook, NCOOK); part(&o, r + t->item, t->nitem);
    // CHARA: home's kind and area (u8 x2), friendship (u16), is it here and what drives it (u8 x2), which of its kind (u16), x y z; the job: recipe u16, wanted, made, taken, finished (u8 x4),
    // two bytes beside the friendship (u8 x2: for the log, what they say is not checked), seconds left (f32)
    uint64_t ss = ptr(ptr(b + t->stage)); int waits = 0, jobs = 0, here = 0;
    for (int c = 0; c < NCHARA; c++) {
        uint8_t home[0x10] = {0}, fr[8] = {0}, ai[0x10] = {0}, st[0x30] = {0}, cw[0x10] = {0};
        rd(r + 0x8b860 + c * 0x20ull, home, sizeof home); rd(r + 0x120 + c * 0x180ull + 0x2c, fr, sizeof fr);
        if (ss) { rd(ss + t->status + c * 0x30ull, st, sizeof st); rd(ss + t->ai + c * 0x1e0ull, ai, sizeof ai); }
        rd(r + t->craft + c * 0x40ull + 0x18, cw, sizeof cw);
        put(&o, home + 8, 1); put(&o, home + 0xc, 1); put(&o, fr, 2); put(&o, ai + 0xb, 1); put(&o, ai + 8, 1); put(&o, st + 0x24, 2); put(&o, st + 0x10, 12);
        put(&o, cw + 4, 2); put(&o, cw + 6, 1); put(&o, cw + 7, 1); put(&o, cw + 8, 1); put(&o, cw + 10, 1); put(&o, fr + 4, 2); put(&o, cw, 4);
        waits += fr[5] == 1; jobs += cw[4] || cw[5]; here += ai[0xb] && ai[8];
    }
    // The boxes: a cabinet record says where a container of a type stands; its slots are a run of the area's store or of the common one
    size_t nat = o.n; uint32_t nb = 0; PUT(&o, uint32_t, 0); uint16_t sn[31], sa[31], cn[31], ca[31]; uint8_t kinds[31 * 12], cab[NCAB * 16]; char types[256] = ""; size_t tl = 0; int stray = 0;
    if (rd(b + t->slot_n, sn, sizeof sn) && rd(b + t->slot_at, sa, sizeof sa) && rd(b + t->cab_n, cn, sizeof cn) && rd(b + t->cab_at, ca, sizeof ca) && rd(b + t->kinds, kinds, sizeof kinds) && rd(r + t->cabs, cab, sizeof cab)) {
        for (int common = 0; common < 2; common++) {
            uint32_t all = common ? NCOMMON : t->nboxes; if (!rd(common ? r + t->common + 0x1050 : r + t->boxes, w, all * 16ull)) continue;
            for (unsigned y = 1; y <= 30; y++) {
                uint32_t k; memcpy(&k, kinds + 12 * y, 4); if (y == 4 || y == 0x11 || k == 0xffffffffu || (k == 0) != common || !sn[y]) continue;
                int stand = 0, full = 0;
                for (unsigned i = 0; i < (cn[y] ? cn[y] : 1u); i++) {
                    uint32_t s = sa[y] + (y == 27 || y == 28 ? 0 : (uint32_t)sn[y] * i); if (s + sn[y] > all) break;
                    unsigned used = 0; for (unsigned q = 0; q < sn[y]; q++) { uint32_t x; memcpy(&x, w + 16 * (s + q) + 8, 4); used += (x & 0x1fff) != 0; }
                    const uint8_t *e = i < cn[y] && ca[y] + i < NCAB ? cab + 16 * (ca[y] + i) : NULL; int stands = e && (e[14] & 1) && e[15] == y; stand += stands; full += used != 0; stray += used && !stands;
                    if (!stands || !used) continue;
                    PUT(&o, uint8_t, y); PUT(&o, uint8_t, 0); PUT(&o, uint16_t, i); put(&o, e + 8, 6); PUT(&o, uint16_t, sn[y]); PUT(&o, uint16_t, used); nb++;
                    for (unsigned q = 0; q < sn[y]; q++) { uint32_t x; memcpy(&x, w + 16 * (s + q) + 8, 4); if (x & 0x1fff) slots(&o, w + 16 * (s + q), 1); }
                }
                if ((stand || full) && tl < sizeof types - 40) tl += (size_t)snprintf(types + tl, sizeof types - tl, " %u:%u slots x%d/%d", y, sn[y], stand, full);
            }
        }
    }
    if (o.n > cap) { pthread_mutex_unlock(&mu); return 0; }
    memcpy(buf + nat, &nb, 4);
    size_t sat = o.n; uint32_t ns = 0; PUT(&o, uint32_t, 0);
    if (ss && t->spots && !(flags & 8)) {
        static uint8_t *sp; if (!sp) sp = malloc(NSPOT * 0x28); uint16_t in[NSPOT] = {0};
        for (int c = 1; c < NCHARA; c++) { uint8_t h[8]; uint16_t id; if (!rd(r + 0x8b868 + c * 0x20ull, h, sizeof h)) continue; memcpy(&id, h + 2, 2); if ((h[0] == 1 || h[0] == 2) && h[4] == area && id && id < NSPOT) in[id] = (uint16_t)c; }
        if (sp && rd(ss + t->spots, sp, NSPOT * 0x28)) for (int i = 1; i < NSPOT; i++) { spot_t s; float q[3]; if (!spot(sp + i * 0x28, &s)) continue; middle(&s, q); PUT(&o, uint16_t, i); PUT(&o, uint16_t, s.kind); put(&o, q, 12); PUT(&o, uint16_t, in[i]); PUT(&o, uint16_t, 0); ns++; }
    }
    if (o.n > cap) { pthread_mutex_unlock(&mu); return 0; }
    memcpy(buf + sat, &ns, 4);
    pthread_mutex_unlock(&mu);
    static _Atomic int told; static _Atomic uint8_t last;   // once an area, so a log says whether these places are right
    if (area != atomic_load(&last) && atomic_fetch_add(&told, 1) < 40) { atomic_store(&last, area); LOG("pkp companion: area %u, %.0f s played, %u coins, %d Pokemon in the area, %d jobs, %u goals to claim, %d with byte 0x31 set, containers (type:slots x standing/used)%s, %d used ones stand nowhere; %u habitats", area, played, coins, here, jobs, done, waits, types, stray, ns); }
    return (int)o.n;
}
// A piece of one of the game's files, for the companion's names and pictures (hle_fs.c dm_romfs_read_at)
int64_t dm_romfs_read_at(const char *rel, uint64_t off, void *buf, size_t n);
__attribute__((visibility("default"))) int64_t nxhost_game_file(const char *rel, uint64_t off, void *buf, size_t n) { return dm_romfs_read_at(rel, off, buf, n); }
