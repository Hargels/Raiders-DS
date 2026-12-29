// DM_VK_UE_CULL (live, 0): draws of Unreal's static mesh shaders whose part of the mesh lies wholly outside the view (vka_uecull.h) are 1: counted, 2: left out. DM_VK_UE_CULL_VS names those
// vertex shaders, the input the instance ID list's place comes in at, and where their buffer of addresses (c3) keeps that list, the primitives and the instances: <key>:<location>:<word>:<word>:<word>,... (their view is c4, the instance data's
// shape c5). Read as the CPU sees it at the replay. The scene's records are written on the GPU, so one of them may be of the last frame: a record counts only when it stood unchanged for
// UEC_STILL frames, so what moves, and what just came into the scene, is always drawn. A part's box comes from its vertices once, within a time a frame, and a sample of its indices and vertices is looked
// at again at each use (a streamed buffer's memory gets another mesh)
#include "vka_uecull.h"
#define UEC_VS 24
#define UEC_BOX 16384
#define UEC_REC 65536
#define UEC_STILL 4
static struct { int n; struct { uint64_t key; int loc, ids, prim, inst; } vs[UEC_VS]; } UECV;
typedef struct { uint64_t key, sum; uec_box b; uint8_t ok; } uec_ent;
static uec_ent *g_uec_box; static struct uec_rec { uint64_t sum; uint32_t since, id; } *g_uec_rec;
static struct { uint64_t seen, out, tris, tout, moving, nobox, odd, made, ns, f0; } UEC;
static void uec_shaders(void) {
    static uint32_t gen; uint32_t g = atomic_load_explicit(&vka_env_gen, memory_order_relaxed); if (g == gen) return; gen = g;
    char s[1536]; UECV.n = 0; if (!vka_env_str("DM_VK_UE_CULL_VS", s, sizeof s)) return;
    for (char *p = s; *p && UECV.n < UEC_VS; ) { unsigned long long k; int l, a, b, c, n = 0; if (sscanf(p, "%16llx:%d:%d:%d:%d%n", &k, &l, &a, &b, &c, &n) < 5) break; if (l > 0 && l < 32 && a >= 0 && b >= 0 && c >= 0 && a < 64 && b < 64 && c < 64) { UECV.vs[UECV.n].key = k; UECV.vs[UECV.n].loc = l; UECV.vs[UECV.n].ids = a; UECV.vs[UECV.n].prim = b; UECV.vs[UECV.n++].inst = c; } p += n; while (*p == ',' || *p == ' ') p++; }
}
// The box of the vertices a draw's indices name, NULL while there is none (no time left this frame, or memory that cannot be read)
static const uec_box *uec_part(const vka_dstate *d, const p_draw_idx *di, uint64_t frame) {
    uint64_t vb = d->vbuf[0].address, k = uec_hash(uec_hash(uec_hash(0x51ull, &di->ibuf, 8), &vb, 8), (int32_t[4]){di->count, di->base_vertex, di->itype, 0}, 16), sum = 7; int is = di->itype == 1 ? 2 : 4, n = di->count;
    uec_ent *e = &g_uec_box[k & (UEC_BOX - 1)]; if (e->key != k) e = &g_uec_box[(k >> 20) & (UEC_BOX - 1)];
    for (int i = 0; i < 6; i++) { uint32_t x = 0; float v[3]; if (!cpu_read(di->ibuf + (uint64_t)((int64_t)(n - 1) * i / 5) * (unsigned)is, &x, (size_t)is) || !cpu_read(vb + ((int64_t)x + di->base_vertex) * 12, v, 12)) return NULL; sum = uec_hash(uec_hash(sum, &x, 4), v, 12); }
    if (e->key == k && e->sum == sum) return e->ok ? &e->b : NULL;
    static uint64_t at, spent; if (at != frame) { at = frame; spent = 0; } if (spent > 700000) return NULL; uint64_t t = ss_now();   // 0.7 ms a frame
    static uint8_t ib[65536]; uec_ent w = {.key = k, .sum = sum, .ok = 1}; for (int i = 0; i < 3; i++) { w.b.lo[i] = 3e38f; w.b.hi[i] = -3e38f; }
    for (int done = 0; done < n && w.ok; ) {
        int m = n - done; if (m > (int)sizeof ib / is) m = (int)sizeof ib / is; if (!cpu_read(di->ibuf + (uint64_t)done * (unsigned)is, ib, (size_t)m * (size_t)is)) { w.ok = 0; break; }
        uint32_t lo = UINT32_MAX, hi = 0; for (int i = 0; i < m; i++) { uint32_t x = is == 2 ? ((uint16_t *)ib)[i] : ((uint32_t *)ib)[i]; if (x < lo) lo = x; if (x > hi) hi = x; }
        // every vertex between the lowest and the highest index: a part's vertices stand together, and one more only makes the box larger
        for (uint64_t x = lo; x <= hi && w.ok; ) { static float v[1024][3]; uint64_t c = hi - x + 1; if (c > 1024) c = 1024; if (hi - lo > 200000 || !cpu_read(vb + ((int64_t)x + di->base_vertex) * 12, v, (size_t)c * 12)) { w.ok = 0; break; }
            for (uint64_t j = 0; j < c; j++) for (int i = 0; i < 3; i++) { if (v[j][i] < w.b.lo[i]) w.b.lo[i] = v[j][i]; if (v[j][i] > w.b.hi[i]) w.b.hi[i] = v[j][i]; } x += c; }
        done += m;
    }
    for (int i = 0; i < 3; i++) if (!(w.b.hi[i] - w.b.lo[i] < 1e6f)) w.ok = 0;
    spent += ss_now() - t; UEC.made++; if (e->key == k) *e = w; else g_uec_box[g_uec_box[k & (UEC_BOX - 1)].key ? (k >> 20) & (UEC_BOX - 1) : k & (UEC_BOX - 1)] = w; e = &g_uec_box[k & (UEC_BOX - 1)]; if (e->key != k) e = &g_uec_box[(k >> 20) & (UEC_BOX - 1)]; return e->ok ? &e->b : NULL;
}
static int uec_look(const vka_dstate *d, const p_draw_idx *di, int v) {
    if (!d->nattr || d->attr[0].offset || d->attr[0].stream || d->stream[0].stride != 12 || !d->vbuf[0].address || d->nattr < 2) { UEC.odd++; return 0; }
    uint64_t c3 = d->b.ubo[0][0].addr, c4 = d->b.ubo[0][1].addr, c5 = d->b.ubo[0][2].addr; uint32_t w[64] = {0}, info[4]; int need = UECV.vs[v].ids; if (UECV.vs[v].prim > need) need = UECV.vs[v].prim; if (UECV.vs[v].inst > need) need = UECV.vs[v].inst; need += 2;
    if (!c3 || !c4 || !c5 || need > 64 || !cpu_read(c3, w, (size_t)need * 4) || !cpu_read(c5, info, 16)) { UEC.odd++; return 0; }
    uint64_t A[3]; int at[3] = {UECV.vs[v].ids, UECV.vs[v].prim, UECV.vs[v].inst}; for (int i = 0; i < 3; i++) A[i] = (uint64_t)w[at[i] + 1] << 32 | w[at[i]];
    // the instance ID list's place: the per-instance input of location 13, one integer an instance
    if (UECV.vs[v].loc >= d->nattr) { UEC.odd++; return 0; }
    const va_st *va = &d->attr[UECV.vs[v].loc]; const vs_st *vs = &d->stream[va->stream]; uint64_t list = d->vbuf[va->stream].address + va->offset; if (!d->vbuf[va->stream].address || !va->stream || !A[0] || !A[1] || !A[2] || (info[0] & 31) > 20) { UEC.odd++; return 0; }
    uint64_t f = vka_frame(); const uec_box *b = uec_part(d, di, f); if (!b) { UEC.nobox++; return 0; }
    float view[2][4], vp[4][4]; if (!cpu_read(c4, vp, 64) || !cpu_read(c4 + 84 * 16, view, 32)) { UEC.odd++; return 0; }
    int n = di->instances > 0 ? di->instances : 1; if (n > 32) { UEC.odd++; return 0; }
    for (int i = 0; i < n; i++) {
        int32_t first; if (!cpu_read(list + (uint64_t)((uint32_t)di->base_instance + (vs->divisor ? (unsigned)i / vs->divisor : 0)) * vs->stride, &first, 4) || first < 0) { UEC.odd++; return 0; }
        uint32_t id; if (!cpu_read(A[0] + 4 * ((uint64_t)(uint32_t)first + (uint32_t)di->base_instance + (unsigned)i), &id, 4)) { UEC.odd++; return 0; } id &= 0xffffff;
        uint32_t flags; float rows[3][4], tile[3]; if (!cpu_read(A[2] + uec_inst_off(info, id, 0), &flags, 4)) { UEC.odd++; return 0; } for (int k = 0; k < 3; k++) if (!cpu_read(A[2] + uec_inst_off(info, id, k + 1), rows[k], 16)) { UEC.odd++; return 0; }
        if ((flags & 0xfffff) == 0xfffff || !cpu_read(A[1] + (uint64_t)(flags & 0xfffff) * 704 + 16, tile, 12)) { UEC.odd++; return 0; }
        struct uec_rec *r = &g_uec_rec[id & (UEC_REC - 1)]; uint64_t h = uec_hash(uec_hash(uec_hash(id, &flags, 4), rows, 48), tile, 12);
        if (r->id != id || r->sum != h) { r->id = id; r->sum = h; r->since = (uint32_t)f; } if ((uint32_t)f - r->since < UEC_STILL) { UEC.moving++; return 0; }
        float off[3]; for (int k = 0; k < 3; k++) off[k] = tile[k] + view[0][k] + view[1][k]; if (!uec_outside(b, rows, off, vp, .03f)) return 0;
    }
    return 1;
}
static int ue_cull(const vka_dstate *d, const p_draw_idx *di, uint64_t key) {   // 1 = leave the draw out
    int on = (int)VKA_ENV("DM_VK_UE_CULL", 0); if (!on || !di || di->ind || di->count < 3) return 0; uec_shaders(); int v = 0; while (v < UECV.n && UECV.vs[v].key != key) v++; if (v == UECV.n) return 0;
    if (!g_uec_box) { g_uec_box = calloc(UEC_BOX, sizeof *g_uec_box); g_uec_rec = calloc(UEC_REC, sizeof *g_uec_rec); if (!g_uec_box || !g_uec_rec) { free(g_uec_box); g_uec_box = NULL; return 0; } }
    uint64_t t = ss_now(), tr = (uint64_t)(di->count / 3) * (uint64_t)(di->instances > 0 ? di->instances : 1); int o = uec_look(d, di, v); UEC.seen++; UEC.tris += tr; if (o) { UEC.out++; UEC.tout += tr; } UEC.ns += ss_now() - t;
    uint64_t f = vka_frame(); if (!UEC.f0) UEC.f0 = f; if (f - UEC.f0 >= 150) { double n = (double)(f - UEC.f0);
        VLOG("Unreal's parts outside the view up to frame %llu (DM_VK_UE_CULL=%d), a frame: %.0f of %.0f draws, %.0f k of %.0f k triangles; not judged: %.0f moved lately, %.0f without a box, %.0f not understood; %.1f boxes made; %.2f ms", (unsigned long long)f, on, UEC.out / n, UEC.seen / n, UEC.tout / n / 1e3, UEC.tris / n / 1e3, UEC.moving / n, UEC.nobox / n, UEC.odd / n, UEC.made / n, UEC.ns / n / 1e6); memset(&UEC, 0, sizeof UEC); UEC.f0 = f; }
    return o && on > 1;
}
