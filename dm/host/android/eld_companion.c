// ELDEN RING's second screen: which picture belongs to which item, and where the graces, the great foes and the things to find are. The game keeps that in its tables (EquipParamGoods and the four beside it), which are packed on the
// cartridge and lie open in memory once it runs. They are found by the name of their kind, which every table carries at its end and points at from its head, and are taken only when
// their rows lie as the game's own definition of them says (paramdef.paramdefbnd in its files): the right size, in order, inside the table. Read only, no function of the game called;
// the pages Android has moved out of RAM are looked at only when the others did not do. Once a run at most: the companion keeps the answer (EldenItems)
#include "hle.h"
#include "dm.h"
#include "plat/plat.h"
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

enum { ELD_PG = 4096, ELD_CH = 1 << 20, ELD_HEAD = 32 << 20 };
typedef struct { const char *name; char kind; uint32_t size; uint16_t icon, sort, group, mat, type; int32_t from, to; } eld_kind;   // group: one byte; mat: which stones a weapon takes; type: what a good is (one byte)
static const eld_kind ELD_K[] = {
    {"EQUIP_PARAM_GOODS_ST", 'g', 0xb0, 0x30, 0x20, 0x72, 0, 0x3e}, {"EQUIP_PARAM_WEAPON_ST", 'w', 0x298, 0xbe, 0x08, 0x190, 0x5c, 0}, {"EQUIP_PARAM_ACCESSORY_ST", 't', 0x60, 0x26, 0x1c, 0x33, 0, 0},
    {"EQUIP_PARAM_PROTECTOR_ST", 'p', 0x1a0, 0xa6, 0x04, 0xd8, 0, 0}, {"EQUIP_PARAM_GEM_ST", 'a', 0x60, 0x04, 0x28, 0x07, 0, 0}};
// The world's tables, written as they lie (EldenWorld.java knows the places in a row). Two hold what can be found and share a name: the one of things lying about has a map's number for
// a row's, up to 2,054,390,000, the one of things foes leave stays below a thousand million (from, to: where a table's last row must be)
static const eld_kind ELD_W[] = {
    {"BONFIRE_WARP_PARAM_ST", 'B', 0xec}, {"BONFIRE_WARP_SUB_CATEGORY_PARAM_ST", 'S', 0x10}, {"GAME_AREA_PARAM_ST", 'G', 0x60}, {"WORLD_MAP_LEGACY_CONV_PARAM_ST", 'C', 0x30}, {"WORLD_MAP_POINT_PARAM_ST", 'P', 0x100},
    {"WORLD_MAP_PIECE_PARAM_ST", 'M', 0x40}, {"ITEMLOT_PARAM_ST", 'L', 0x98, .from = 1000000000}, {"ITEMLOT_PARAM_ST", 'E', 0x98, .to = 999999999}, {"SHOP_LINEUP_PARAM", 'H', 0x34}};
enum { ELD_N = sizeof ELD_K / sizeof *ELD_K, ELD_WN = sizeof ELD_W / sizeof *ELD_W };
static int eld_get(uint64_t a, void *out, size_t n) { return a > 0xffff && !plat_mem_read(a, out, n); }

// The table whose kind's name lies at `s`: its head is before it, says how far off the name is, and is followed by its rows. The number of rows written, 0 when it is not one
static int eld_table(const eld_kind *k, uint64_t s, uint64_t lo, FILE *f, int raw) {
    uint8_t *b = malloc(ELD_CH + 0x40); if (!b) return 0;
    uint64_t head = 0; uint32_t rows = 0;
    for (uint64_t e = s & ~7ull; !head && e > lo && s - e < ELD_HEAD;) {
        uint64_t a = e - lo > ELD_CH ? e - ELD_CH : lo; size_t n = (size_t)(e - a);
        if (!eld_get(a, b, n)) break;
        for (size_t o = n; o >= 0x48 && !head;) {   // (a head is looked for in the stretch it lies in whole; the stretches overlap by one)
            o -= 8; if (o + 0x40 > n) continue;
            uint64_t name, data; memcpy(&name, b + o + 0x10, 8); if (name != s - (a + o)) continue;
            uint16_t c; memcpy(&c, b + o + 0x0a, 2); memcpy(&data, b + o + 0x30, 8);
            if (c >= (raw ? 4 : 20) && data >= 0x40 + 24ull * c && data < 0x40 + 24ull * c + 64) { head = a + o; rows = c; }
        }
        if (a == lo) break;
        e = a + 0x40;
    }
    int out = 0; uint8_t *r = head ? malloc((size_t)rows * 24) : NULL, *d = r ? malloc(k->size) : NULL;
    if (d && eld_get(head + 0x40, r, (size_t)rows * 24)) {
        int64_t was = -1; uint64_t dwas = 0; int ok = 1;
        for (uint32_t i = 0; i < rows && ok; i++) {
            int32_t id; uint64_t at; memcpy(&id, r + 24 * i, 4); memcpy(&at, r + 24 * i + 8, 8);
            ok = id >= was && at + k->size <= s - head && (!i || at == dwas + k->size); was = id; dwas = at;
        }
        if (ok && (k->from && was < k->from || k->to && was > k->to)) { free(d); free(r); free(b); return 0; }   // (the other of the two)
        if (ok && raw) {   // kind, rows, the length of one, their numbers, then the rows
            uint32_t h[3] = {(uint32_t)k->kind, rows, k->size}; uint64_t at; memcpy(&at, r + 8, 8); uint8_t *all = malloc((size_t)rows * k->size);
            if (all && eld_get(head + at, all, (size_t)rows * k->size)) { fwrite(h, 4, 3, f); for (uint32_t i = 0; i < rows; i++) fwrite(r + 24 * i, 4, 1, f); fwrite(all, k->size, rows, f); out = (int)rows; }
            free(all); free(d); free(r); free(b); return out;
        }
        for (uint32_t i = 0; i < rows && ok; i++) {
            int32_t id, sort, mat = 0; uint64_t at; uint16_t icon; memcpy(&id, r + 24 * i, 4); memcpy(&at, r + 24 * i + 8, 8);
            if (!eld_get(head + at, d, k->size)) { ok = 0; break; }
            memcpy(&icon, d + k->icon, 2); memcpy(&sort, d + k->sort, 4); if (k->mat) memcpy(&mat, d + k->mat, 4);
            if (icon) { fprintf(f, "%c\t%d\t%u\t%d\t%u\t%d\n", k->kind, id, icon, sort, d[k->group], k->mat ? mat : k->type ? d[k->type] : 0); out++; }
        }
        if (!ok) { LOG("companion: ELDEN RING's %s is not laid out as known (%u rows)", k->name, rows); out = 0; }
    }
    free(d); free(r); free(b); return out;
}
// Look for a set of tables through the game's memory. The kinds found, 0: not in memory yet, -1: cannot look
static int eld_look(const char *path, const eld_kind *K, int N, int raw, const char *what) {
    void svc_guest_range(uint8_t **base, size_t *size); uint8_t *gb = NULL; size_t gs = 0; svc_guest_range(&gb, &gs);
    int pm = open("/proc/self/pagemap", O_RDONLY | O_CLOEXEC); if (pm < 0) return -1;
    static uint64_t v[ELD_CH / ELD_PG]; uint8_t *b = gb && gs ? malloc(ELD_CH + 64) : NULL; FILE *maps = b ? fopen("/proc/self/maps", "re") : NULL, *f = maps ? fopen(path, "we") : NULL;
    if (!f) { if (maps) fclose(maps); free(b); close(pm); return -1; }
    static uint64_t rg[4096][2]; int n = 0; char ln[512];
    while (n < 4096 && fgets(ln, sizeof ln, maps)) {   // the game's own memory: readable, in its range, not a device's
        unsigned long long a, e; char p[5]; if (sscanf(ln, "%llx-%llx %4s", &a, &e, p) != 3 || p[0] != 'r' || p[1] != 'w' || p[2] == 'x' || strstr(ln, "/dev/kgsl") || strstr(ln, "dmabuf")) continue;
        if (a < (uint64_t)gb) a = (uint64_t)gb;
        if (e > (uint64_t)gb + gs) e = (uint64_t)gb + gs;
        if (e <= a) continue;
        if (n && rg[n - 1][1] == a) rg[n - 1][1] = e; else { rg[n][0] = a; rg[n++][1] = e; }
    }
    fclose(maps);
    int got = 0, rows = 0; unsigned have = 0; uint64_t seen = 0;
    for (int turn = 0; turn < 2 && got < N; turn++) for (int i = 0; i < n && got < N; i++) for (uint64_t a = rg[i][0]; a < rg[i][1] && got < N; a += ELD_CH) {
        size_t len = rg[i][1] - a < ELD_CH ? (size_t)(rg[i][1] - a) : ELD_CH, pages = len / ELD_PG;
        if (!pages || pread(pm, v, pages * 8, (off_t)(a / ELD_PG * 8)) != (ssize_t)(pages * 8)) continue;
        for (size_t p = 0; p < pages && got < N;) {
            #define IN(x) (turn ? (v[x] >> 62 & 3) == 1 : (int)(v[x] >> 63))
            if (!IN(p)) { p++; continue; }
            size_t q = p; while (q < pages && IN(q)) q++;
            size_t c = (q - p) * ELD_PG, more = a + q * ELD_PG + 64 <= rg[i][1] ? 64 : 0; if (!eld_get(a + p * ELD_PG, b, c + more)) { p = q; continue; }
            seen += c;
            for (uint8_t *at = b, *end = b + c + more; got < N && (at = memmem(at, (size_t)(end - at), "_PARAM", 6)); at++) {
                for (int k = 0; k < N; k++) {
                    size_t l = strlen(K[k].name) + 1, o = (size_t)(strstr(K[k].name, "_PARAM") - K[k].name); if (have >> k & 1 || (size_t)(at - b) < o) continue;
                    uint8_t *w = at - o; if ((size_t)(end - w) < l || memcmp(w, K[k].name, l)) continue;
                    int m = eld_table(&K[k], a + p * ELD_PG + (uint64_t)(w - b), rg[i][0], f, raw); if (m > 0) { have |= 1u << k; got++; rows += m; }
                }
            }
            p = q;
        }
        if (!(a >> 20 & 15)) usleep(500);
    }
    if (fclose(f)) got = -1;
    free(b); close(pm); LOG("companion: ELDEN RING's %s: %d of %d tables, %d rows, %llu MiB looked at", what, got, N, rows, (unsigned long long)(seen >> 20)); return got;
}
// Every item's picture into `path`, a line each: kind (g goods, w weapons, t talismans, p armour, a ashes of war), id, picture, place in the list, group, stones or sort of good. 5: all of them
__attribute__((visibility("default"))) int nxhost_eld_items(const char *path) { return eld_look(path, ELD_K, ELD_N, 0, "item pictures"); }
// The world's tables into `path`, as eld_table writes them. 9: all of them
__attribute__((visibility("default"))) int nxhost_eld_world(const char *path) { return eld_look(path, ELD_W, ELD_WN, 1, "world"); }
