// The pipeline cache file as a least-recently-used cache (dm/gfx/vk_android/vka_pcmerge.h; vka_pso.c pc_write_lru): data laid out as Mesa writes it, merged from what is in
// use now and the files the cache was read from, with the age table
#include "../../gfx/vk_android/vka_pcmerge.h"
#include <stdio.h>

static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

typedef struct { uint8_t *d; size_t n, cap; } buf;
static int put(void *ctx, const void *p, size_t n) {
    buf *b = ctx; if (b->n + n > b->cap) { size_t c = (b->n + n) * 2 + 64; uint8_t *d = realloc(b->d, c); if (!d) return 0; b->d = d; b->cap = c; }
    memcpy(b->d + b->n, p, n); b->n += n; return 1;
}
static void pad(buf *b, size_t a) { static const uint8_t z[8]; size_t p = vkpc_al(b->n, a); put(b, z, p - b->n); }
// Data as Mesa writes it: header (uuid byte u), the count, entries whose key is "k<id>" and data <len> bytes of id
static buf mesa(uint8_t u, const int *ids, const int *lens, int n) {
    buf b = {0}; uint32_t h[8] = {VKPC_HDR, 1, 0x5143, 0x43050a01, 0, 0, 0, 0}; memset((uint8_t *)h + 16, u, 16);
    put(&b, h, sizeof h); uint32_t c = (uint32_t)n; put(&b, &c, 4);
    for (int i = 0; i < n; i++) {
        char key[16]; int ks = snprintf(key, sizeof key, "k%d", ids[i]);
        pad(&b, 4); uint32_t f[3] = {1, (uint32_t)ks, (uint32_t)lens[i]}; put(&b, f, 12); put(&b, key, (size_t)ks);
        pad(&b, 8); for (int j = 0; j < lens[i]; j++) { uint8_t v = (uint8_t)ids[i]; put(&b, &v, 1); }
    }
    return b;
}
static uint64_t hk(int id) { char key[16]; int ks = snprintf(key, sizeof key, "k%d", id); return vkpc_hash((const uint8_t *)key, (uint32_t)ks); }
// The ids in data d, in order (data checked against the id, offsets 8-aligned); -1 when malformed
static int ids_of(const buf *d, int *out, int max) {
    long c = vkpc_count(d->d, d->n); if (c < 0) return -1;
    size_t o = VKPC_HDR + 4; vkpc_ent e; int k = 0;
    for (long i = 0; i < c; i++) {
        if (!vkpc_next(d->d, d->n, &o, &e) || k >= max) return -1;
        if ((size_t)(e.data - d->d) % 8) return -1;
        int id = atoi((const char *)e.key + 1);
        for (uint32_t j = 0; j < e.ds; j++) if (e.data[j] != (uint8_t)id) return -1;
        out[k++] = id;
    }
    return o == d->n ? k : -1;
}
static int has(const int *a, int n, int v) { for (int i = 0; i < n; i++) if (a[i] == v) return 1; return 0; }

static void test_merge(void) {
    int xi[] = {1, 2}, xl[] = {5, 9};
    int bi[] = {2, 3, 4, 5}, bl[] = {7, 1, 16, 3};
    int ai[] = {5, 6}, al[] = {3, 2};   // the .add: 5 also in the file
    buf x = mesa(7, xi, xl, 2), b = mesa(7, bi, bl, 4), a = mesa(7, ai, al, 2);
    // ages: 3 last used 40 runs and 40 days ago (dropped), 4 40 runs ago but yesterday (kept: either limit keeps it), 5 unknown (kept, starts now)
    vkpc_age old[] = {{hk(3), 60, 960}, {hk(4), 60, 999}, {hk(2), 99, 999}};
    qsort(old, 3, sizeof old[0], vkpc_cmp_age_);
    const uint8_t *bases[] = {b.d, a.d}; size_t bn[] = {b.n, a.n};
    buf out = {0}; vkpc_age *ag = NULL; size_t nag = 0; vkpc_stats st;
    int ok = vkpc_merge(x.d, x.n, bases, bn, 2, old, 3, 100, 1000, 30, 30, put, &out, &ag, &nag, &st);
    CHECK(ok, "merge failed");
    int ids[16]; int n = ids_of(&out, ids, 16);
    CHECK(n == 5 && ids[0] == 1 && ids[1] == 2 && has(ids, n, 4) && has(ids, n, 5) && has(ids, n, 6) && !has(ids, n, 3), "merged ids: n %d", n);
    CHECK(st.x_n == 2 && st.kept_n == 3 && st.old_n == 1 && st.dup_n == 2 && st.bases_used == 2 && st.out_bytes == out.n, "stats: x %zu kept %zu old %zu dup %zu bases %d",
          st.x_n, st.kept_n, st.old_n, st.dup_n, st.bases_used);
    CHECK(nag == 5, "ages: %zu", nag);
    // the age buckets: 2 in use again after 1 start (bucket 1-3, its 9 bytes); 4 carried at 40 starts (31+, 16 bytes); 1, 5 and 6 have no age before this run
    CHECK(st.back_n[0] == 1 && st.back_bytes[0] == 9 && st.back_n[4] == 0 && st.kept_age_n[4] == 1 && st.kept_age_bytes[4] == 16 && st.kept_age_n[0] == 0,
          "age buckets: back %zu (%zu bytes), kept 31+ %zu (%zu bytes)", st.back_n[0], st.back_bytes[0], st.kept_age_n[4], st.kept_age_bytes[4]);
    const vkpc_age *g1 = vkpc_age_of(ag, nag, hk(1)), *g2 = vkpc_age_of(ag, nag, hk(2)), *g4 = vkpc_age_of(ag, nag, hk(4)), *g5 = vkpc_age_of(ag, nag, hk(5)), *g3 = vkpc_age_of(ag, nag, hk(3));
    CHECK(g1 && g1->run == 100 && g1->day == 1000, "in use: its age is now");
    CHECK(g2 && g2->run == 100, "in use, known before: now");
    CHECK(g4 && g4->run == 60 && g4->day == 999, "carried: its age kept");
    CHECK(g5 && g5->run == 100 && g5->day == 1000, "unknown: starts now");
    CHECK(!g3, "dropped: no age");
    free(ag); free(out.d);
    // keep 0: nothing dropped
    out = (buf){0};
    ok = vkpc_merge(x.d, x.n, bases, bn, 2, old, 3, 100, 1000, 0, 0, put, &out, &ag, &nag, &st);
    n = ids_of(&out, ids, 16);
    CHECK(ok && n == 6 && has(ids, n, 3), "keep 0: n %d", n);
    free(ag); free(out.d);
    // a base of another driver (its header): not used
    buf o2 = mesa(8, bi, bl, 4); const uint8_t *b2[] = {o2.d}; size_t bn2[] = {o2.n};
    out = (buf){0};
    ok = vkpc_merge(x.d, x.n, b2, bn2, 1, NULL, 0, 1, 1, 30, 30, put, &out, &ag, &nag, &st);
    n = ids_of(&out, ids, 16);
    CHECK(ok && n == 2 && st.bases_used == 0 && out.n == x.n, "another driver's base: n %d", n);
    free(ag); free(out.d);
    // a cut base: the entries before the cut carried
    const uint8_t *b3[] = {b.d}; size_t bn3[] = {b.n - 2};
    out = (buf){0};
    ok = vkpc_merge(x.d, x.n, b3, bn3, 1, NULL, 0, 1, 1, 30, 30, put, &out, &ag, &nag, &st);
    n = ids_of(&out, ids, 16);
    CHECK(ok && n == 4 && has(ids, n, 3) && has(ids, n, 4) && !has(ids, n, 5), "cut base: n %d", n);
    free(ag); free(out.d);
    // x not whole (cut): refused, the caller writes as before
    out = (buf){0};
    ok = vkpc_merge(x.d, x.n - 1, bases, bn, 2, NULL, 0, 1, 1, 30, 30, put, &out, &ag, &nag, &st);
    CHECK(!ok, "a cut x merged");
    free(out.d);
    // nothing in use: the bases only
    buf e = mesa(7, NULL, NULL, 0); out = (buf){0};
    ok = vkpc_merge(e.d, e.n, bases, bn, 2, NULL, 0, 1, 1, 30, 30, put, &out, &ag, &nag, &st);
    n = ids_of(&out, ids, 16);
    CHECK(ok && n == 5, "empty x: n %d", n);
    free(ag); free(out.d); free(e.d);
    free(x.d); free(b.d); free(a.d); free(o2.d);
}

static void test_ages(void) {
    vkpc_age a[] = {{5, 3, 4}, {2, 1, 1}};
    buf f = {0}; uint32_t hd[2] = {7, 2}; put(&f, VKPC_AGE_MAGIC, 8); put(&f, hd, 8); put(&f, a, sizeof a);
    uint32_t run; vkpc_age *o; size_t n;
    CHECK(vkpc_age_parse(f.d, f.n, &run, &o, &n) && run == 7 && n == 2 && o[0].h == 2 && vkpc_age_of(o, n, 5)->day == 4, "age file read");
    free(o);
    CHECK(!vkpc_age_parse(f.d, f.n - 1, &run, &o, &n) && !n, "a cut age file read");
    CHECK(!vkpc_age_parse((const uint8_t *)"nonsense nonsense", 17, &run, &o, &n), "not an age file read");
    free(f.d);
}

int main(void) {
    test_merge(); test_ages();
    if (g_fail) { printf("t_android_pcmerge: %d failed\n", g_fail); return 1; }
    printf("t_android_pcmerge: ok\n");
    return 0;
}
