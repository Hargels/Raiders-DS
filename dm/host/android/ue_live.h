// SPDX-License-Identifier: GPL-3.0-or-later
// Reading a running Unreal Engine 5.6 game: its name table, its object table, texts and maps, from outside the game's code. Read only, through the caller's reader (a page that went away fails
// instead of faulting). The two tables are found by their shape in main's writable data, so no address of a build is needed; the layouts are the engine's own (UObjectBase, FNamePool,
// FUObjectArray, TArray, TMap, FText). Free of the host for its test (dm/host/tests/t_orb_live.c)
#ifndef UE_LIVE_H
#define UE_LIVE_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef int (*ue_rd)(uint64_t a, void *out, size_t n);   // 1: read whole
typedef struct {
    ue_rd rd; uint64_t names, objs;   // the first block pointer of the name table; the object table's chunk list
    uint32_t stride, off; int32_t num;   // an object table entry: its size and where the object's pointer is
} ue_t;

static uint64_t ue_ptr(const ue_t *u, uint64_t a) { uint64_t v = 0; return a && u->rd(a, &v, 8) && !(v & 7) && v > 0xffff ? v : 0; }
static int32_t ue_i32(const ue_t *u, uint64_t a) { int32_t v = 0; return a && u->rd(a, &v, 4) ? v : 0; }
static float ue_f32(const ue_t *u, uint64_t a) { float v = 0; if (!a || !u->rd(a, &v, 4) || v != v || v > 1e9f || v < -1e9f) return 0; return v; }

/** A name by its index: block in the high half, half the offset in the low one; an entry is a u16 (1 wide, then 5 bits of a hash, then the length) and its letters. 0 when it is none */
static int ue_name(const ue_t *u, uint32_t id, char *out, size_t cap) {
    uint8_t b[2 + 128]; uint16_t h; uint64_t blk = ue_ptr(u, u->names + 8ull * (id >> 16)), a = blk + 2ull * (id & 0xffff); out[0] = 0;
    if (!blk || !u->rd(a, &h, 2)) return 0;
    int n = h >> 6, wide = h & 1; if (n < 1 || wide) return 0;
    if (n > 127) n = 127;
    if ((size_t)n >= cap) n = (int)cap - 1;
    if (!u->rd(a + 2, b, (size_t)n)) return 0;
    for (int i = 0; i < n; i++) if (b[i] < 0x20 || b[i] > 0x7e) return 0;
    memcpy(out, b, (size_t)n); out[n] = 0; return n;
}
/** The name of the object at o, and of its class */
static int ue_oname(const ue_t *u, uint64_t o, char *out, size_t cap) { uint32_t id; out[0] = 0; return o && u->rd(o + 0x18, &id, 4) ? ue_name(u, id, out, cap) : 0; }
static uint64_t ue_class(const ue_t *u, uint64_t o) { return ue_ptr(u, o + 0x10); }
/** Whether o is of the class called name, or of one made from it (the blueprints' are) */
static int ue_isa(const ue_t *u, uint64_t o, const char *name) {
    char s[96]; uint64_t c = o ? ue_class(u, o) : 0;
    for (int i = 0; c && i < 24; i++, c = ue_ptr(u, c + 0x40)) if (ue_oname(u, c, s, sizeof s) && !strcmp(s, name)) return 1;
    return 0;
}
static uint64_t ue_obj(const ue_t *u, int32_t i) {
    if (i < 0 || i >= u->num) return 0;
    uint64_t c = ue_ptr(u, u->objs + 8ull * (uint32_t)(i >> 16)); return c ? ue_ptr(u, c + (uint64_t)(i & 0xffff) * u->stride + u->off) : 0;
}
/** Still the object it was: its place in the table names it */
static int ue_alive(const ue_t *u, uint64_t o) { int32_t i = -1; return o && u->rd(o + 0xc, &i, 4) && ue_obj(u, i) == o; }
/** What a weak pointer {index, serial} points at, 0 when that object went */
static uint64_t ue_weak(const ue_t *u, uint64_t a) {
    int32_t w[2], serial = 0; if (!u->rd(a, w, 8) || w[1] <= 0) return 0;
    uint64_t o = ue_obj(u, w[0]), c = o ? ue_ptr(u, u->objs + 8ull * (uint32_t)(w[0] >> 16)) : 0; if (!o) return 0;
    // the serial number is the entry's last word but for padding: it has to be there somewhere behind the pointer
    for (uint32_t k = 8; k + 4 <= u->stride; k += 4) if (u->rd(c + (uint64_t)(w[0] & 0xffff) * u->stride + k, &serial, 4) && serial == w[1]) return o;
    return 0;
}
/** A list {what holds it, how many i32, room i32}: how many (each to most), below 0 when it is none */
static int ue_list(const ue_t *u, uint64_t a, int most, uint64_t *at) {
    struct { uint64_t p; int32_t n, max; } l; *at = 0; if (!a || !u->rd(a, &l, sizeof l) || l.n < 0 || l.max < l.n || l.n > most || (l.n && (l.p <= 0xffff))) return -1;
    *at = l.p; return l.n;
}
static size_t ue_utf8(const uint16_t *w, int n, char *out, size_t cap) {
    size_t k = 0;
    for (int i = 0; i < n && w[i]; i++) {
        uint32_t c = w[i]; if (c >= 0xd800 && c < 0xdc00 && i + 1 < n && (w[i + 1] & 0xfc00) == 0xdc00) c = 0x10000 + ((c - 0xd800) << 10) + (w[++i] - 0xdc00u);
        size_t need = c < 0x80 ? 1 : c < 0x800 ? 2 : c < 0x10000 ? 3 : 4; if (k + need >= cap) break;
        if (need == 1) out[k++] = (char)c;
        else if (need == 2) { out[k++] = (char)(0xc0 | c >> 6); out[k++] = (char)(0x80 | (c & 63)); }
        else if (need == 3) { out[k++] = (char)(0xe0 | c >> 12); out[k++] = (char)(0x80 | (c >> 6 & 63)); out[k++] = (char)(0x80 | (c & 63)); }
        else { out[k++] = (char)(0xf0 | c >> 18); out[k++] = (char)(0x80 | (c >> 12 & 63)); out[k++] = (char)(0x80 | (c >> 6 & 63)); out[k++] = (char)(0x80 | (c & 63)); }
    }
    out[k] = 0; return k;
}
/** A string {letters u16, how many with the ending 0, room}: 0 when it is none */
static size_t ue_str(const ue_t *u, uint64_t a, char *out, size_t cap) {
    uint64_t p; uint16_t w[600]; int n = ue_list(u, a, 4000, &p); out[0] = 0; if (n < 2 || (p & 1)) return 0;
    uint16_t end = 1; if (!u->rd(p + 2ull * (unsigned)(n - 1), &end, 2) || end) return 0;
    if (n > 600) n = 600;
    if (!u->rd(p, w, 2 * (size_t)n)) return 0;
    for (int i = 0; i < n - 1; i++) if ((w[i] < 0x20 && w[i] != '\n' && w[i] != '\r' && w[i] != '\t') || w[i] == 0xffff) return 0;
    return ue_utf8(w, n, out, cap);
}
/** A text: a pointer to its data, whose kinds differ. The string shown is reached through a pointer in it (the translated one), the source string lies in it: the first is taken, else the second */
static size_t ue_text(const ue_t *u, uint64_t a, char *out, size_t cap) {
    uint64_t d = ue_ptr(u, a), q[16]; out[0] = 0; if (!d || !u->rd(d, q, sizeof q)) return 0;
    for (int i = 1; i < 16; i++) if (q[i] > 0xffff && !(q[i] & 7)) { size_t n = ue_str(u, q[i], out, cap); if (n) return n; }
    for (int i = 1; i < 15; i++) if (q[i] > 0xffff) { size_t n = ue_str(u, d + 8ull * (unsigned)i, out, cap); if (n) return n; }
    // a text out of a table of strings (the objectives' are): its data points at a reference, that at the table's entry, which points at the string shown or has the source string in it
    for (int i = 1; i < 16; i++) if (q[i] > 0xffff && !(q[i] & 7)) {
        uint64_t e[12], f[12]; if (!u->rd(q[i], e, sizeof e)) continue;
        for (int k = 0; k < 12; k++) if (e[k] > 0xffff && !(e[k] & 7)) { size_t n = ue_str(u, e[k], out, cap); if (n) return n; }
        for (int k = 0; k < 12; k++) if (e[k] > 0xffff && !(e[k] & 7) && u->rd(e[k], f, sizeof f)) {
            for (int m = 0; m < 12; m++) if (f[m] > 0xffff && !(f[m] & 7)) { size_t n = ue_str(u, f[m], out, cap); if (n) return n; }
            for (int m = 0; m < 11; m++) if (f[m] > 0xffff) { size_t n = ue_str(u, e[k] + 8ull * (unsigned)m, out, cap); if (n) return n; }
        }
    }
    return 0;
}

/** The name table: a pointer to a block that begins with the entries None and ByteProperty */
static int ue_is_names(ue_rd rd, uint64_t v) {
    uint8_t b[20]; return v > 0xffff && !(v & 7) && rd(v, b, sizeof b) && (b[0] >> 6 | b[1] << 2) == 4 && !(b[0] & 1) && !memcmp(b + 2, "None", 4) && (b[6] >> 6 | b[7] << 2) == 12 && !memcmp(b + 8, "ByteProperty", 12);
}
/** The object table {chunks, -, most, how many, most chunks, chunks used}: checked by objects that know their own place in it */
static int ue_is_objs(ue_t *u, const uint64_t *w) {
    int32_t n[4]; memcpy(n, w + 2, 16);
    if (w[0] <= 0xffff || (w[0] & 7) || n[1] < 1000 || n[1] > n[0] || n[0] > 16 << 20 || n[2] != (n[0] + 0xffff) >> 16 || n[3] != (n[1] + 0xffff) >> 16) return 0;
    uint64_t c = ue_ptr(u, w[0]); if (!c) return 0;
    static const uint8_t S[4] = {24, 32, 16, 20};
    for (int s = 0; s < 4; s++) for (uint32_t off = 0; off <= 8; off += 8) {
        int ok = 0, bad = 0; if (S[s] == 20 && off) continue;
        for (int i = 1; i < 400; i++) { uint64_t o = 0; int32_t k = -1; if (!u->rd(c + (uint64_t)i * S[s] + off, &o, 8)) { bad++; break; } if (!o) continue; if ((o & 7) || !u->rd(o + 0xc, &k, 4) || k != i) { if (++bad > 4) break; } else ok++; }
        if (ok > 100 && bad <= 4) { u->objs = w[0]; u->num = n[1]; u->stride = S[s]; u->off = off; return 1; }
    }
    return 0;
}
/** Looks for both between from and to (main's writable data); *table: where the object table's head is, for its count later. 1: both found */
static int ue_find(ue_t *u, uint64_t from, uint64_t to, uint64_t *table) {
    enum { N = 8192 }; uint64_t *w = malloc((N + 8) * 8); if (!w) return 0;
    for (uint64_t a = from & ~7ull; a < to && !(u->names && u->objs); a += N * 8) {
        size_t n = to - a < (N + 8) * 8 ? (size_t)(to - a) : (N + 8) * 8; if (n < 64 || !u->rd(a, w, n)) continue;
        size_t k = n / 8, most = k > N ? N : k;
        for (size_t i = 0; i < most; i++) {
            if (w[i] <= 0xffff || (w[i] & 7)) continue;
            if (!u->names && ue_is_names(u->rd, w[i]))   // (the host's heap gives the block out, so it need not begin a page)
                u->names = a + 8 * i;
            if (!u->objs && i + 4 <= k && ue_is_objs(u, w + i)) *table = a + 8 * i;
        }
    }
    free(w); return u->names && u->objs;
}
#endif
