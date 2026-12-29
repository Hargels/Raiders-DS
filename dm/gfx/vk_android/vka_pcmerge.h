// The pipeline cache file kept as a least-recently-used cache (vka_pso.c pc_write_lru), free of Vulkan so the host's unit test (dm/host/tests/t_android_pcmerge.c)
// checks it. Mesa writes a cache's data as
//   header (32 bytes: header_size, header_version, vendor_id, device_id, uuid[16]), u32 count, then count entries:
//   u32 type, u32 key_size, u32 data_size (each 4-aligned), key, padding to 8 (from the start of the data), data
// (vk_pipeline_cache.c vk_common_GetPipelineCacheData and vk_pipeline_cache_load). A save is merged from two kinds of data: x, what the run's pipelines hold now (the Alpine
// Turnip patch's MESA_VK_PIPELINE_CACHE_USED_ONLY: written as Mesa wrote it), and the bases, the files the run's cache was read from (the cache file and its .add). A base's
// entry is carried when x does not have its key and it was in use within the last keep_runs runs or keep_days days (either: it is dropped only when both have passed); its
// age is in the age table (<file>.age), each entry's key hash with the last run and day it was in use. An entry the table does not know starts its age at this run.
// Leftovers no pipeline will ask for again (the shaders of earlier shader libraries, parts of linked pipelines the optimizer replaced) so leave the file after that long;
// a pipeline of an area not met for that long is made again when it is next met
#ifndef VKA_PCMERGE_H
#define VKA_PCMERGE_H
#include <stdint.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>

#define VKPC_HDR 32u
#define VKPC_AGE_MAGIC "VKPCAGE1"

typedef struct { uint64_t h; uint32_t run; uint32_t day; } vkpc_age;   // (16 bytes, the age file's entries, sorted by h)

static inline uint64_t vkpc_hash(const uint8_t *k, uint32_t n) {
    uint64_t h = 1469598103934665603ull; for (uint32_t i = 0; i < n; i++) { h ^= k[i]; h *= 1099511628211ull; }
    return h ? h : 1;
}
static inline uint32_t vkpc_u32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static inline size_t vkpc_al(size_t o, size_t a) { return (o + a - 1) & ~(a - 1); }

// The next entry of data d (n bytes) at *o: its key, data and their sizes; 0 at the end or at a malformed entry (what follows it is not read)
typedef struct { uint32_t type, ks, ds; const uint8_t *key, *data; } vkpc_ent;
static inline int vkpc_next(const uint8_t *d, size_t n, size_t *o, vkpc_ent *e) {
    size_t p = vkpc_al(*o, 4);
    if (p > n || n - p < 12) return 0;
    e->type = vkpc_u32(d + p); e->ks = vkpc_u32(d + p + 4); e->ds = vkpc_u32(d + p + 8); p += 12;
    if (e->ks > n - p) return 0;
    e->key = d + p; p = vkpc_al(p + e->ks, 8);
    if (p > n || e->ds > n - p) return 0;
    e->data = d + p; *o = p + e->ds;
    return 1;
}
// Data with a header and a count: the count, else -1
static inline long vkpc_count(const uint8_t *d, size_t n) {
    if (!d || n < VKPC_HDR + 4 || vkpc_u32(d) != VKPC_HDR) return -1;
    return (long)vkpc_u32(d + VKPC_HDR);
}

static inline int vkpc_cmp_h_(const void *a, const void *b) { uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b; return x < y ? -1 : x > y; }
static inline int vkpc_cmp_age_(const void *a, const void *b) { uint64_t x = ((const vkpc_age *)a)->h, y = ((const vkpc_age *)b)->h; return x < y ? -1 : x > y; }
static inline int vkpc_has_(const uint64_t *s, size_t n, uint64_t h) { return bsearch(&h, s, n, sizeof *s, vkpc_cmp_h_) != NULL; }
// An open-addressed set of hashes (never 0) of 2^bits slots
static inline int vkpc_set_add_(uint64_t *t, unsigned bits, uint64_t h) {   // 1 if added, 0 if there
    size_t m = ((size_t)1 << bits) - 1, i = (size_t)(h * 0x9E3779B97F4A7C15ull >> (64 - bits)) & m;
    while (t[i]) { if (t[i] == h) return 0; i = (i + 1) & m; }
    t[i] = h; return 1;
}
static inline const vkpc_age *vkpc_age_of(const vkpc_age *a, size_t n, uint64_t h) { vkpc_age k = {h, 0, 0}; return n ? (const vkpc_age *)bsearch(&k, a, n, sizeof *a, vkpc_cmp_age_) : NULL; }

// The age file: magic, u32 run (the run that wrote it), u32 n, n entries. 0 when it is not one (no ages: every entry is new)
static inline int vkpc_age_parse(const uint8_t *d, size_t n, uint32_t *run, vkpc_age **out, size_t *nout) {
    *out = NULL; *nout = 0; *run = 0;
    if (!d || n < 16 || memcmp(d, VKPC_AGE_MAGIC, 8)) return 0;
    uint32_t r = vkpc_u32(d + 8), c = vkpc_u32(d + 12);
    if ((n - 16) / sizeof(vkpc_age) < c) return 0;
    vkpc_age *a = malloc((c ? c : 1) * sizeof *a); if (!a) return 0;
    if (c) memcpy(a, d + 16, c * sizeof *a);
    qsort(a, c, sizeof *a, vkpc_cmp_age_);
    *run = r; *out = a; *nout = c;
    return 1;
}

typedef struct {
    size_t x_n, x_bytes;           // entries (and bytes of data) in use now
    size_t kept_n, kept_bytes;     // carried from the bases
    size_t old_n, old_bytes;       // left out: older than both limits
    size_t dup_n;                  // a base's entry x or an earlier base already has
    size_t out_bytes;              // the merged data
    int bases_used;                // bases with this driver's header
    // (2026-12-12) Ages by starts since the last use, buckets VKPC_AGE_BUCKETS: 1-3, 4-6, 7-12, 13-30, 31 or more. back: entries in use now whose last use before
    // this run was that many starts ago (what dropping them at that age would have cost: a compile on the frame path); kept: carried entries by their age now
    size_t back_n[5], back_bytes[5], kept_age_n[5], kept_age_bytes[5];
} vkpc_stats;
static inline int vkpc_age_bucket(uint32_t d) { return d <= 3 ? 0 : d <= 6 ? 1 : d <= 12 ? 2 : d <= 30 ? 3 : 4; }   // d >= 1

// Writes the merged data through w(ctx, bytes, n) (returns 0 on failure) and the new age table (*ages, *nages: malloc'd, sorted). x: what is in use now (Mesa's data: a
// header and its count), bases[nb] (sizes bn): data read into the cache this run (one with another header, or none, is not used); old ages (sorted by h, na of them);
// run, day: now; keep_runs, keep_days: 0 keeps every entry. 1 on success
typedef int (*vkpc_write_fn)(void *ctx, const void *p, size_t n);
static inline int vkpc_merge(const uint8_t *x, size_t xn, const uint8_t *const *bases, const size_t *bn, int nb, const vkpc_age *old, size_t na,
                             uint32_t run, uint32_t day, uint32_t keep_runs, uint32_t keep_days, vkpc_write_fn w, void *ctx,
                             vkpc_age **ages, size_t *nages, vkpc_stats *st) {
    memset(st, 0, sizeof *st); *ages = NULL; *nages = 0;
    long xc = vkpc_count(x, xn); if (xc < 0) return 0;
    // what x holds (its key hashes): every base entry with one of them is a duplicate
    size_t cap = (size_t)xc + 1, nh = 0; uint64_t *hs = malloc(cap * sizeof *hs); if (!hs) return 0;
    size_t o = VKPC_HDR + 4; vkpc_ent e;
    for (long i = 0; i < xc; i++) {
        if (!vkpc_next(x, xn, &o, &e)) { free(hs); return 0; }
        uint64_t h = vkpc_hash(e.key, e.ks); hs[nh++] = h; st->x_bytes += e.ds;
        const vkpc_age *a = vkpc_age_of(old, na, h);
        if (a && run > a->run) { int bk = vkpc_age_bucket(run - a->run); st->back_n[bk]++; st->back_bytes[bk] += e.ds; }
    }
    if (o != xn) { free(hs); return 0; }   // (x is the driver's data, whole: anything else is a write gone wrong)
    st->x_n = nh;
    qsort(hs, nh, sizeof *hs, vkpc_cmp_h_);
    // pass 1: which base entries are carried (a flag per entry, in base order), and the count
    size_t tot = 0; for (int b = 0; b < nb; b++) { long c = vkpc_count(bases[b], bn[b]); if (c > 0 && !memcmp(bases[b], x, VKPC_HDR)) tot += (size_t)c; }
    unsigned bits = 4; while (((size_t)1 << bits) < 2 * tot + 2) bits++;
    uint8_t *carry = malloc(tot ? tot : 1); uint64_t *ch = calloc((size_t)1 << bits, sizeof *ch);   // ch: the carried ones' hashes (a later base's duplicate)
    vkpc_age *na_ = malloc(((size_t)nh + tot ? (size_t)nh + tot : 1) * sizeof *na_);
    if (!carry || !ch || !na_) { free(hs); free(carry); free(ch); free(na_); return 0; }
    size_t k = 0, nc = 0, ng = 0;
    for (int b = 0; b < nb; b++) {
        long c = vkpc_count(bases[b], bn[b]);
        if (c <= 0 || memcmp(bases[b], x, VKPC_HDR)) continue;
        st->bases_used++;
        size_t bo = VKPC_HDR + 4;
        for (long i = 0; i < c; i++, k++) {
            carry[k] = 0;
            if (!vkpc_next(bases[b], bn[b], &bo, &e)) { for (; i < c; i++, k++) carry[k] = 0; break; }   // (the rest of a cut base: not carried)
            uint64_t h = vkpc_hash(e.key, e.ks);
            if (vkpc_has_(hs, nh, h)) { st->dup_n++; continue; }
            const vkpc_age *a = vkpc_age_of(old, na, h);
            uint32_t ar = a ? a->run : run, ad = a ? a->day : day;
            int stale = keep_runs && keep_days && run > ar && run - ar > keep_runs && day > ad && day - ad > keep_days;
            if (stale) { st->old_n++; st->old_bytes += e.ds; continue; }
            if (!vkpc_set_add_(ch, bits, h)) { st->dup_n++; continue; }   // (an earlier base's entry: the .add's against the file)
            carry[k] = 1; nc++; st->kept_n++; st->kept_bytes += e.ds;
            if (run > ar) { int bk = vkpc_age_bucket(run - ar); st->kept_age_n[bk]++; st->kept_age_bytes[bk] += e.ds; }
            na_[ng++] = (vkpc_age){h, ar, ad};
        }
    }
    // pass 2: x as the driver wrote it with the new count, then the carried entries
    uint8_t hdr[VKPC_HDR + 4]; memcpy(hdr, x, VKPC_HDR); uint32_t cnt = (uint32_t)(nh + nc); memcpy(hdr + VKPC_HDR, &cnt, 4);
    int ok = w(ctx, hdr, sizeof hdr) && (xn == sizeof hdr || w(ctx, x + sizeof hdr, xn - sizeof hdr));
    size_t out = xn; static const uint8_t zero[8] = {0};
    k = 0;
    for (int b = 0; b < nb && ok; b++) {
        long c = vkpc_count(bases[b], bn[b]);
        if (c <= 0 || memcmp(bases[b], x, VKPC_HDR)) continue;
        size_t bo = VKPC_HDR + 4;
        for (long i = 0; i < c && ok; i++, k++) {
            if (!vkpc_next(bases[b], bn[b], &bo, &e)) { k += (size_t)(c - i); break; }
            if (!carry[k]) continue;
            size_t p = vkpc_al(out, 4); if (p > out) ok = w(ctx, zero, p - out); out = p;
            uint32_t f[3] = {e.type, e.ks, e.ds};
            ok = ok && w(ctx, f, 12) && (!e.ks || w(ctx, e.key, e.ks)); out += 12 + e.ks;
            p = vkpc_al(out, 8); if (ok && p > out) ok = w(ctx, zero, p - out); out = p;
            ok = ok && (!e.ds || w(ctx, e.data, e.ds)); out += e.ds;
        }
    }
    for (size_t i = 0; i < nh; i++) na_[ng++] = (vkpc_age){hs[i], run, day};
    free(hs); free(carry); free(ch);
    if (!ok) { free(na_); return 0; }
    qsort(na_, ng, sizeof *na_, vkpc_cmp_age_);
    size_t u = 0; for (size_t i = 0; i < ng; i++) { if (u && na_[u - 1].h == na_[i].h) { if (na_[i].run > na_[u - 1].run) na_[u - 1] = na_[i]; } else na_[u++] = na_[i]; }
    st->out_bytes = out; *ages = na_; *nages = u;
    return 1;
}
#endif
