// NVN2 task and mesh draws through compute (dm/gfx/vk_android/vka_memu_spv.c), on the Mac: the hand-written fixtures in memu/ (the translator's task and mesh forms:
// triangles with a payload and the workgroup ID, points with a point size, a per-primitive location and the cull array, a task module, a pixel shader of a
// per-primitive input) converted (the task / mesh module to GLCompute, the vertex shader of each mesh layout, the pixel shader made flat), checked by structure and,
// when spirv-val is on the PATH, by validation (--target-env vulkan1.3). DM_VK_MEMU_LIB=<dmsh_vk.lib> converts and validates every task and mesh module of a real
// library and every pixel shader of per-primitive inputs, as the replay makes them (the specialization constants folded first, GL depth 0 and 1); with DM_VK_MEMU_OUT=<folder>
// each module (GL depth 0) is written there as <key>.in.spv (folded) and <key>.cs.spv / .vs.spv / .flat.spv, for a look with spirv-dis or an interpreter
#include "../../gfx/vk_android/vka_memu_spv.h"
#include "../../gfx/vk_android/vka_memu_sink.h"
#include "../../gfx/vk_android/vka_memu_abi.h"
#include "../../gfx/vk_android/vka_memu_cond.h"
#include "../../gfx/vk_android/vka_memu_order.h"
#include "../../gfx/vk_android/vka_memu_sync.h"
#include "../../gfx/vk_android/vka_spvpatch.h"
#include "../../gfx/vk_android/vka_shlib.h"
#include "memu/memu_fixtures.h"
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
static int g_val;
static int validate(const uint32_t *w, size_t n, const char *tag) {
    if (!g_val) return 1;
    char path[256]; snprintf(path, sizeof path, "/tmp/t_memu_%d.spv", (int)getpid());
    FILE *f = fopen(path, "wb"); if (!f) return 0; fwrite(w, 4, n, f); fclose(f);
    char cmd[400]; snprintf(cmd, sizeof cmd, "spirv-val --target-env vulkan1.3 %s", path);
    int r = system(cmd);
    if (r) { char keep[300]; snprintf(keep, sizeof keep, "/tmp/t_memu_fail_%s.spv", tag); rename(path, keep); printf("  spirv-val failed on %s (kept as %s)\n", tag, keep); }
    else remove(path);
    return r == 0;
}
static int count_op(const uint32_t *w, size_t n, uint32_t op) { int k = 0; for (size_t i = 5; i < n; i += w[i] >> 16) { if (!(w[i] >> 16)) break; k += (w[i] & 0xffff) == op; } return k; }
static int count_dec(const uint32_t *w, size_t n, uint32_t dec) { int k = 0; for (size_t i = 5; i < n; i += w[i] >> 16) { if (!(w[i] >> 16)) break; k += (w[i] & 0xffff) == 71 && (w[i] >> 16) >= 3 && w[i + 2] == dec; } return k; }
static int count_var(const uint32_t *w, size_t n, uint32_t sc) { int k = 0; for (size_t i = 5; i < n; i += w[i] >> 16) { if (!(w[i] >> 16)) break; k += (w[i] & 0xffff) == 59 && (w[i] >> 16) >= 4 && w[i + 3] == sc; } return k; }
static uint32_t model_of(const uint32_t *w, size_t n) { for (size_t i = 5; i < n; i += w[i] >> 16) { if (!(w[i] >> 16)) break; if ((w[i] & 0xffff) == 15) return w[i + 1]; } return ~0u; }

// A task or mesh module as the replay makes it (vka_shader.c memu_cs_words): its specialization constants folded (GL depth gl), then converted
static const char *g_out;
static void dump(const char *tag, const char *kind, const uint32_t *w, size_t n) {
    if (!g_out) return;
    char p[1024]; snprintf(p, sizeof p, "%s/%s.%s.spv", g_out, tag, kind);
    FILE *f = fopen(p, "wb"); if (f) { fwrite(w, 4, n, f); fclose(f); }
}
static int convert(const uint32_t *w, size_t nw, int gl, const char *tag, vka_memu_layout *L) {
    char err[256]; size_t fn = 0; uint32_t *fz = vka_spv_spec_freeze(w, nw, 0, (uint32_t)gl, &fn);
    const uint32_t *src = fz ? fz : w; size_t sn = fz ? fn : nw;
    if (!vka_memu_layout_of(src, sn, L, err, sizeof err)) { printf("  %s: layout refused: %s\n", tag, err); free(fz); return 0; }
    size_t on = 0; uint32_t *o = vka_memu_cs(src, sn, &on, err, sizeof err);
    int ok = o != NULL, out = g_out && !gl;
    if (out) dump(tag, "in", src, sn);
    if (o && out) dump(tag, "cs", o, on);
    CHECK(o, "%s: converted (%s)", tag, err);
    if (o) {
        CHECK(model_of(o, on) == 5, "%s: GLCompute", tag);
        CHECK(count_var(o, on, 3) == 0, "%s: no Output variable", tag);
        CHECK(count_var(o, on, 5402) == 0, "%s: no task payload variable", tag);
        CHECK(count_op(o, on, 5294) == 0 && count_op(o, on, 5295) == 0, "%s: no OpEmitMeshTasksEXT / OpSetMeshOutputsEXT", tag);
        CHECK(count_dec(o, on, 5271) == 0, "%s: no PerPrimitiveEXT", tag);
        ok = validate(o, on, tag); CHECK(ok, "%s: converted module valid", tag);
        free(o);
    }
    // Paired (vka_memu_cs2): a mesh or task module of 32 invocations as workgroups of 64, valid, LocalSize 64 (task modules: pair bit 2, since build 410; a module
    // whose subgroup operations are the translator's half-aware ones, half_aware, paired with them as they are: paired 2)
    if (ok) {
        int paired = 0; size_t pn = 0; char e2[256] = "";
        uint32_t *pq = vka_memu_cs2(src, sn, 3, &pn, &paired, e2, sizeof e2);
        CHECK(pq, "%s: converted with pairs asked (%s)", tag, e2);
        if (pq) {
            char t2[200]; snprintf(t2, sizeof t2, "%s_pair", tag);
            CHECK(validate(pq, pn, t2), "%s: paired module valid", tag);
            uint32_t ls = 0; for (size_t i = 5; i < pn; i += pq[i] >> 16) if ((pq[i] & 0xffff) == 16 && pq[i + 2] == 17) ls = pq[i + 3];
            if (L->local[0] == 32 && L->local[1] == 1 && L->local[2] == 1) CHECK(paired <= 0 || ls == 64, "%s: paired %d, LocalSize %u", tag, paired, ls);
            if (L->task) {   // pair bit 2 off: a task module is not paired
                int p1 = 0; size_t n1 = 0; char e1[256] = ""; uint32_t *q1 = vka_memu_cs2(src, sn, 1, &n1, &p1, e1, sizeof e1);
                CHECK(q1 && p1 == -1, "%s: a task module is not paired without bit 2 (%d)", tag, p1); free(q1);
            }
            if (paired > 0) printf("  %s: paired%s\n", tag, paired == 2 ? " (half-aware subgroup operations)" : "");
            if (paired == -1) printf("  %s: not paired: %s\n", tag, e2);
            if (g_out && !gl) dump(tag, "pair", pq, pn);
            free(pq);
        }
        // A module refused after its Workgroup variables were listed (a built-in pairs would change, read by the body): converted as without pairs, no crash
        // (build 395 wrote through the unpaired module's absent variable table: SIGSEGV at address 0x23 in Ocarina of Time's first mesh shader with SubgroupLtMask)
        if (!L->task) {
            uint32_t *cp = malloc(sn * 4); memcpy(cp, src, sn * 4); int hit = 0;
            for (size_t i = 5; i < sn; i += cp[i] >> 16) if ((cp[i] & 0xffff) == 71 && (cp[i] >> 16) >= 4 && cp[i + 2] == 11 && cp[i + 3] == 29) { cp[i + 3] = 4420; hit = 1; }
            if (hit) {
                int pd = 0; size_t rn = 0; char e3[256] = ""; uint32_t *r = vka_memu_cs2(cp, sn, 3, &rn, &pd, e3, sizeof e3);
                CHECK(pd == -1, "%s: a read SubgroupLtMask refuses pairs (%d: %s)", tag, pd, e3);
                free(r);
            }
            free(cp);
        }
    }
    if (ok && !L->task) {
        uint32_t *v = vka_memu_vs(L, &on, err, sizeof err);
        CHECK(v, "%s: vertex shader made (%s)", tag, err);
        if (v) { char t2[200]; snprintf(t2, sizeof t2, "%s_vs", tag); ok = validate(v, on, t2); CHECK(ok, "%s: vertex shader valid", tag); if (out) dump(tag, "vs", v, on); free(v); }
    }
    free(fz);
    return ok;
}

// A batch's entries matched to the draws replayed (vka_memu_order.h): a record met twice in one look-ahead (one command list called for the depth prepass, then for
// the colour pass, another program bound between) has an entry per meeting, taken in order; the old lookup (the record's first entry) gave the second meeting the first's
static void t_order(void) {
    static const char rec[4] = {0};   // three draw records: a, b, c
    const void *a = &rec[0], *b = &rec[1], *c = &rec[2];
    vka_memu_order o; vka_memu_order_reset(&o);
    // the look-ahead met a, b (the prepass), then a, b again (the colour pass), then c
    CHECK(vka_memu_order_add(&o, a) == 0 && vka_memu_order_add(&o, b) == 1 && vka_memu_order_add(&o, a) == 2 && vka_memu_order_add(&o, b) == 3 && vka_memu_order_add(&o, c) == 4, "entries in walk order");
    CHECK(vka_memu_order_find(&o, a) == 0 && vka_memu_order_find(&o, a) == 0, "find does not take");
    CHECK(vka_memu_order_take(&o, a) == 0 && vka_memu_order_take(&o, b) == 1, "prepass meetings: entries 0, 1");
    CHECK(vka_memu_order_find(&o, a) == 2, "after the prepass, record a still has an entry (the colour pass's)");
    CHECK(vka_memu_order_take(&o, a) == 2 && vka_memu_order_take(&o, b) == 3, "colour pass meetings: entries 2, 3, not the prepass's 0, 1");
    CHECK(vka_memu_order_take(&o, a) == -1 && o.next == 4 && vka_memu_order_find(&o, b) == -1, "a third meeting of a has no entry (the replay looks ahead again), the cursor unchanged");
    CHECK(vka_memu_order_take(&o, c) == 4 && o.next == 5, "c");
    // a draw the replay does not meet (a render condition skipped it) is passed over
    vka_memu_order_reset(&o); vka_memu_order_add(&o, a); vka_memu_order_add(&o, b); vka_memu_order_add(&o, c);
    CHECK(vka_memu_order_take(&o, b) == 1 && vka_memu_order_find(&o, a) == -1 && vka_memu_order_take(&o, c) == 2, "an entry not met is passed over");
    // past game barriers: entries 0, 1 before any, 2 after one, 3 and 4 after two. The replay took entry 0 and the first barrier inside the pass, then met the second
    // one and did not take it (it ended the pass): entries 3 and 4 go, 1 and 2 stay; a cut at no barrier taken leaves only those before the first
    {
        uint16_t bar[5] = {0, 0, 1, 2, 2};
        vka_memu_order_reset(&o); for (int i = 0; i < 5; i++) vka_memu_order_add(&o, i == 4 ? c : i & 1 ? b : a);
        CHECK(vka_memu_order_take(&o, a) == 0, "entry 0 taken");
        CHECK(vka_memu_order_cut(&o, bar, 1) == 2 && o.n == 3 && o.next == 1, "a barrier not taken after one taken: 2 entries dropped (n %d next %d)", o.n, o.next);
        CHECK(vka_memu_order_find(&o, c) == -1 && vka_memu_order_take(&o, b) == 1 && vka_memu_order_take(&o, a) == 2, "c's entry is gone, b and a's later meeting stay");
        CHECK(vka_memu_order_cut(&o, bar, 1) == 0 && o.n == 3, "nothing past it: no entry dropped");
        vka_memu_order_reset(&o); for (int i = 0; i < 5; i++) vka_memu_order_add(&o, a);
        CHECK(vka_memu_order_take(&o, a) == 0 && vka_memu_order_take(&o, a) == 1 && vka_memu_order_cut(&o, bar, 0) == 3 && o.n == 2 && o.next == 2, "the first barrier not taken: the entries before it stay");
    }
    // full
    vka_memu_order_reset(&o); for (int i = 0; i < VKA_MEMU_ORDER_MAX; i++) vka_memu_order_add(&o, a);
    CHECK(vka_memu_order_add(&o, b) == -1 && o.n == VKA_MEMU_ORDER_MAX, "a full batch takes no more");
}

// A generated vertex shader against a pixel shader (vka_memu_vs_feeds' parts): the locations each writes and reads. Every pixel shader input must be a vertex output
// (Vulkan; Qualcomm refuses the pipeline with -13), so the prewarm list drops a record of a pair that leaves one unwritten
static void t_feeds(void) {
    char err[256]; vka_memu_layout L; uint64_t in = 1;
    CHECK(vka_memu_fs_input_locs(MEMU_FS_PRIM, sizeof MEMU_FS_PRIM / 4, &in) && in == 0x3, "pixel shader inputs at locations 0 and 1 (%#llx)", (unsigned long long)in);
    CHECK(vka_memu_layout_of(MEMU_MESH_TRI, sizeof MEMU_MESH_TRI / 4, &L, err, sizeof err) && vka_memu_vs_locs(&L) == 0x5, "triangle mesh writes 0 and 2");
    CHECK(in & ~vka_memu_vs_locs(&L), "triangle mesh leaves location 1 unwritten");
    CHECK(vka_memu_layout_of(MEMU_MESH_PTS, sizeof MEMU_MESH_PTS / 4, &L, err, sizeof err) && vka_memu_vs_locs(&L) == 0x2, "points mesh writes location 1 (per primitive)");
    CHECK(!vka_memu_fs_input_locs(MEMU_MESH_TRI, 3, &in), "not SPIR-V: cannot tell");
    CHECK(vka_memu_fs_input_locs(MEMU_MESH_TRI, sizeof MEMU_MESH_TRI / 4, &in) && in == 0, "a mesh module has no user inputs");
}

// Render-condition walk state (vka_memu_cond.h): evaluating OP_RENDER_COND and tracking in-walk OP_REPORT_COUNTER updates
static void t_cond(void) {
    // mode 2 (always draw -> skip 0) and mode 3 (never draw -> skip 1)
    CHECK(vka_mrc_eval(2, 0, 0, 0, 0) == 0 && vka_mrc_eval(2, 1, 7, 1, 9) == 0, "mode 2 always draws");
    CHECK(vka_mrc_eval(3, 0, 0, 0, 0) == 1 && vka_mrc_eval(3, 1, 7, 1, 7) == 1, "mode 3 always skips");
    // mode 0 (RENDER_IF_EQUAL): equal -> 0, unequal -> 1, either unknown -> 0
    CHECK(vka_mrc_eval(0, 1, 42, 1, 42) == 0, "mode 0 equal draws");
    CHECK(vka_mrc_eval(0, 1, 42, 1, 99) == 1, "mode 0 unequal skips");
    CHECK(vka_mrc_eval(0, 0, 42, 1, 99) == 0 && vka_mrc_eval(0, 1, 42, 0, 99) == 0, "mode 0 unknown draws");
    // mode 1 (RENDER_IF_NOT_EQUAL): unequal -> 0, equal -> 1, either unknown -> 0
    CHECK(vka_mrc_eval(1, 1, 10, 1, 20) == 0, "mode 1 unequal draws");
    CHECK(vka_mrc_eval(1, 1, 10, 1, 10) == 1, "mode 1 equal skips");
    CHECK(vka_mrc_eval(1, 0, 10, 1, 10) == 0 && vka_mrc_eval(1, 1, 10, 0, 10) == 0, "mode 1 unknown draws");

    vka_mrc_walk w;
    vka_mrc_init(&w, 1, 0);
    CHECK(w.rc_skip == 1 && w.oq_count == 0 && w.nrep == 0, "init state");
    uint64_t val = 12345;
    CHECK(vka_mrc_walk_known(&w, 0, 0x1000, &val) == -1 && val == 12345, "unseen address delegates to rc_known");
    CHECK(vka_mrc_walk_known(&w, 0, 0, &val) == -1, "zero address delegates");
    CHECK(vka_mrc_note_report(&w, 0, VKA_MRC_TS) == 1 && w.nrep == 0, "zero address report is no-op");

    // Timestamp report in flight reads 0 even if qmem is set
    CHECK(vka_mrc_note_report(&w, 0x1000, VKA_MRC_TS) == 1 && w.nrep == 1, "note TS");
    val = 999;
    CHECK(vka_mrc_walk_known(&w, 0, 0x1000, &val) == 1 && val == 0, "TS in walk reads 0 (qmem=0)");
    val = 999;
    CHECK(vka_mrc_walk_known(&w, 1, 0x1000, &val) == 1 && val == 0, "TS in walk reads 0 (qmem=1)");

    // Non-TS reports return 0 when qmem=0, -2 when qmem=1
    CHECK(vka_mrc_note_report(&w, 0x2000, VKA_MRC_OQ) == 1 && w.nrep == 2, "note OQ");
    CHECK(vka_mrc_walk_known(&w, 0, 0x2000, &val) == 0 && vka_mrc_walk_known(&w, 1, 0x2000, &val) == -2, "OQ lookup");
    CHECK(vka_mrc_note_report(&w, 0x3000, VKA_MRC_CONST) == 1 && w.nrep == 3, "note CONST");
    CHECK(vka_mrc_walk_known(&w, 0, 0x3000, &val) == 0 && vka_mrc_walk_known(&w, 1, 0x3000, &val) == -2, "CONST lookup");

    // Overwriting existing address updates kind in place without growing nrep
    CHECK(vka_mrc_note_report(&w, 0x1000, VKA_MRC_OQ) == 1 && w.nrep == 3, "overwrite in place");
    CHECK(vka_mrc_walk_known(&w, 0, 0x1000, &val) == 0, "overwritten kind takes effect");

    // Capacity bound VKA_MRC_MAX_REP
    for (int i = 3; i < VKA_MRC_MAX_REP; i++) {
        CHECK(vka_mrc_note_report(&w, 0x10000ull + (uint64_t)i * 16, VKA_MRC_TS) == 1, "fill up to VKA_MRC_MAX_REP");
    }
    CHECK(w.nrep == VKA_MRC_MAX_REP, "nrep at VKA_MRC_MAX_REP");
    CHECK(vka_mrc_walk_known(&w, 0, 0x10000ull + (uint64_t)(VKA_MRC_MAX_REP - 1) * 16, &val) == 1 && val == 0, "last inserted report found");
    CHECK(vka_mrc_note_report(&w, 0x10000ull + 3 * 16, VKA_MRC_OQ) == 1 && w.nrep == VKA_MRC_MAX_REP, "overwrite at capacity succeeds");
    CHECK(vka_mrc_walk_known(&w, 0, 0x10000ull + 3 * 16, &val) == 0, "overwritten entry at capacity updated");
    CHECK(vka_mrc_note_report(&w, 0x90000ull, VKA_MRC_TS) == 0 && w.nrep == VKA_MRC_MAX_REP, "report past VKA_MRC_MAX_REP rejected");
}

static void t_sync(void) {
    dmsh_vk_entry e = {.bind_count = 0};
    CHECK(vka_memu_private_output(&e, NULL), "a shader with no guest bindings permits output-buffer barriers");
    CHECK(!vka_memu_private_output(NULL, NULL), "missing shader metadata requires the global barrier");

    dmsh_vk_bind b[] = {{.kind = DMSH_VK_KIND_DRVCB}, {.kind = DMSH_VK_KIND_SBUF}};
    e.bind_count = sizeof b / sizeof b[0];
    CHECK(vka_memu_private_output(&e, b), "a shader with only read-only buffers permits output-buffer barriers");
    CHECK(!vka_memu_private_output(&e, NULL), "missing bindings require the global barrier");
    b[1].flags = DMSH_VK_BF_RW;
    CHECK(!vka_memu_private_output(&e, b), "a guest buffer write requires the global barrier");
    b[1].flags = DMSH_VK_BF_ATOMIC;
    CHECK(!vka_memu_private_output(&e, b), "a guest atomic requires the global barrier");
    b[1].flags = 0;
    const uint8_t ro_tex[] = {DMSH_VK_KIND_TEX, DMSH_VK_KIND_TBUF, DMSH_VK_KIND_SAMP, DMSH_VK_KIND_SAMP_TEX,
                              DMSH_VK_KIND_SAMP_ID, DMSH_VK_KIND_TEX_UBO, DMSH_VK_KIND_SAMP_UBO,
                              DMSH_VK_KIND_TEX_C2A, DMSH_VK_KIND_SAMP_C2A, DMSH_VK_KIND_TBUF_UBO};
    for (unsigned i = 0; i < sizeof ro_tex; i++) {
        b[1].kind = ro_tex[i];
        CHECK(vka_memu_private_output(&e, b), "read-only direct texture/sampler kind %u permits output-buffer barriers", b[1].kind);
    }
    const uint8_t unproven[] = {DMSH_VK_KIND_IMG, DMSH_VK_KIND_TEX_POOL, DMSH_VK_KIND_SAMP_POOL, DMSH_VK_KIND_IMG_UBO,
                                DMSH_VK_KIND_GMEM_MAP, DMSH_VK_KIND_GMEM_LOG, DMSH_VK_KIND_SHARED_SPILL, DMSH_VK_KIND_UNKNOWN};
    for (unsigned i = 0; i < sizeof unproven; i++) {
        b[1].kind = unproven[i];
        CHECK(!vka_memu_private_output(&e, b), "binding kind %u requires the global barrier", b[1].kind);
    }
}

// The sink tests below are Asterwake's (Link-248/asterwake 29d9fa39, GPL), adapted to this vka_memu_cs
// b is a within-block reordering of a (vka_memu_sink): the words before the first function the same, every OpFunction, parameter, OpLabel and OpFunctionEnd at the
// same place, and between two of them the same instructions (as a multiset) ending with the same one
static int ins_cmp(const void *x, const void *y) {
    const uint32_t *a = *(const uint32_t *const *)x, *b = *(const uint32_t *const *)y;
    return (a[0] >> 16) != (b[0] >> 16) ? (a[0] >> 16) < (b[0] >> 16) ? -1 : 1 : memcmp(a, b, (a[0] >> 16) * 4);
}
static int edge_op(uint32_t op) { return op == 54 || op == 55 || op == 56 || op == 248; }
static size_t segment(const uint32_t *w, size_t n, size_t i, const uint32_t **p, size_t *np) {   // the instructions from i to the next edge: → where it is
    for (*np = 0; i < n && (w[i] >> 16) && !edge_op(w[i] & 0xffff); i += w[i] >> 16) p[(*np)++] = w + i;
    return i;
}
static int reorder_only(const uint32_t *a, const uint32_t *b, size_t n) {
    size_t i = 5, na, nb; int ok = 1;
    while (i < n && (a[i] >> 16) && (a[i] & 0xffff) != 54) i += a[i] >> 16;
    const uint32_t **pa = malloc(n * sizeof *pa), **pb = malloc(n * sizeof *pb);
    if (!pa || !pb || memcmp(a, b, i * 4)) ok = 0;
    while (ok && i < n) {
        if (!(a[i] >> 16) || !edge_op(a[i] & 0xffff) || memcmp(a + i, b + i, (a[i] >> 16) * 4)) { ok = 0; break; }
        i += a[i] >> 16;
        size_t ea = segment(a, n, i, pa, &na), eb = segment(b, n, i, pb, &nb);
        if (ea != eb || na != nb || (na && ins_cmp(&pa[na - 1], &pb[nb - 1]))) { ok = 0; break; }
        qsort(pa, na, sizeof *pa, ins_cmp); qsort(pb, nb, sizeof *pb, ins_cmp);
        for (size_t k = 0; k < na && ok; k++) ok = !ins_cmp(&pa[k], &pb[k]);
        i = ea;
    }
    free(pa); free(pb);
    return ok;
}
// The offsets of the instructions of the first block of function fn (0 the first), up to the next label
static int first_block(const uint32_t *w, size_t n, int fn, size_t *at, int max) {
    int f = -1, k = 0;
    for (size_t i = 5; i < n && (w[i] >> 16); i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff;
        f += op == 54;
        if (f == fn && op == 248 && k) break;
        if (f == fn && (op == 248 || k) && k < max) at[k++] = i;
    }
    return k;
}

// Guest loads moved down to their first use (vka_memu_sink.h), on the hand-written sink.spvasm: its body's first block calls the lookup helper four times (units A to D)
static void t_sink(void) {
    const uint32_t *w = MEMU_SINK; size_t n = sizeof MEMU_SINK / 4; vka_memu_sink_stats st;
    uint32_t *o = vka_memu_sink(w, n, &st);
    CHECK(o && st.helpers == 1 && st.units == 4 && st.moved == 4, "sink fixture: 1 helper, 4 units, all 4 moved (%d, %d, %d; %s)", st.helpers, st.units, st.moved, st.refused ? st.refused : "-");
    if (!o) return;
    CHECK(reorder_only(w, o, n), "sink fixture: reordered inside blocks only, the same words");
    // the body's first block, as the input's instruction indexes (sink.spvasm: 5 ra, 8 rb, 14 ub, 15 ua, 16 rc, 19 t2, 20 the barrier, 22 rd, 25 t3, 26 the branch):
    // B goes past the workgroup store to just before ub, A past B to just before ua, C stops at the barrier, D at the block's end
    static const int want[27] = {0, 1, 2, 3, 4, 11, 12, 13, 8, 9, 10, 14, 5, 6, 7, 15, 19, 16, 17, 18, 20, 21, 25, 22, 23, 24, 26};
    size_t ia[32], io[32]; int got[27] = {0}, na = first_block(w, n, 1, ia, 32), no = first_block(o, n, 1, io, 32), same = na == 27 && no == 27;
    for (int k = 0; same && k < 27; k++) { got[k] = -1; for (int j = 0; j < 27; j++) if ((w[ia[j]] >> 16) == (o[io[k]] >> 16) && !memcmp(w + ia[j], o + io[k], (w[ia[j]] >> 16) * 4)) got[k] = j; }
    char s[200] = ""; for (int k = 0; k < no && k < 27; k++) snprintf(s + strlen(s), sizeof s - strlen(s), " %d", got[k]);
    CHECK(same && !memcmp(got, want, sizeof want), "sink fixture: each unit just before its first use, none past the barrier or the block's end (order%s)", s);
    free(o);
    // the read of A's return slot no longer right after its call (t, the instruction after B, put between them): a helper's Private word read outside a unit, so
    // nothing moves
    uint32_t *m = malloc(n * 4); if (!m || na != 27) { free(m); return; }
    memcpy(m, w, n * 4);
    size_t p = ia[5], lt = w[ia[11]] >> 16, la = w[ia[5]] >> 16;
    memcpy(m + p, w + ia[5], la * 4); memcpy(m + p + la, w + ia[11], lt * 4); memcpy(m + p + la + lt, w + ia[6], (ia[11] - ia[6]) * 4);
    o = vka_memu_sink(m, n, &st);
    CHECK(!o && st.refused && !st.moved, "sink fixture with a slot read apart from its call: refused (%s)", st.refused ? st.refused : "not refused");
    free(o); free(m);
}

// DM_VK_MEMU_MODS=<folder>: every ms_ / ts_ <key>.in.spv there (DM_VK_MEMU_OUT's folded modules, what vka_memu_cs receives): the pass only reorders inside blocks,
// the module converts with it on and off (DM_VK_MEMU_SINK), the same words when no unit moved, and where one did the converted module is valid whenever the one without
// the pass is. With DM_VK_MEMU_OUT each moved module is written there as <key>.sunk.spv
static uint32_t *read_spv(const char *path, size_t *n) {
    FILE *f = fopen(path, "rb"); if (!f) return NULL;
    fseek(f, 0, SEEK_END); long sz = ftell(f); fseek(f, 0, SEEK_SET);
    uint32_t *w = sz > 20 && !(sz & 3) ? malloc((size_t)sz) : NULL;
    if (w && fread(w, 1, (size_t)sz, f) != (size_t)sz) { free(w); w = NULL; }
    fclose(f); *n = (size_t)sz / 4;
    return w;
}
static void t_sink_mods(const char *dir) {
    DIR *d = opendir(dir); CHECK(d, "%s: no such folder", dir); if (!d) return;
    int nmod = 0, nhelp = 0, nunits = 0, nmovmod = 0, nmoved = 0, nrefused = 0, nval = 0, bad = 0; char err[256];
    for (struct dirent *e; (e = readdir(d));) {
        size_t len = strlen(e->d_name), n, on, offn;
        if (len < 8 || (strncmp(e->d_name, "ms_", 3) && strncmp(e->d_name, "ts_", 3)) || strcmp(e->d_name + len - 7, ".in.spv")) continue;
        char path[1024], tag[256]; snprintf(path, sizeof path, "%s/%s", dir, e->d_name); snprintf(tag, sizeof tag, "%.*s", (int)(len - 7), e->d_name);
        uint32_t *w = read_spv(path, &n); if (!w) { bad++; printf("  %s: unreadable\n", tag); continue; }
        vka_memu_sink_stats st; uint32_t *s = vka_memu_sink(w, n, &st);
        nmod++; nhelp += st.helpers > 0; nunits += st.units; nmovmod += st.moved > 0; nmoved += st.moved;
        if (st.refused && st.units) { nrefused++; printf("  %s: %d units, refused: %s\n", tag, st.units, st.refused); }
        if (s && !reorder_only(w, s, n)) { bad++; printf("  %s: not a reordering inside blocks\n", tag); }
        setenv("DM_VK_MEMU_SINK", "0", 1); uint32_t *off = vka_memu_cs(w, n, &offn, err, sizeof err);
        setenv("DM_VK_MEMU_SINK", "1", 1); uint32_t *cs = vka_memu_cs(w, n, &on, err, sizeof err);
        if (!off || !cs) { bad++; printf("  %s: converted %s / %s (%s)\n", tag, off ? "off" : "-", cs ? "on" : "-", err); }
        else if (!s && (on != offn || memcmp(cs, off, on * 4))) { bad++; printf("  %s: nothing moved, yet the converted words differ\n", tag); }
        else if (s) {
            char t2[300]; snprintf(t2, sizeof t2, "%s_off", tag);
            int vo = validate(off, offn, t2), vn = validate(cs, on, tag); nval += vo && vn;
            if (vo && !vn) { bad++; printf("  %s: valid without the pass, not with it\n", tag); }
            if (!vo) printf("  %s: not valid without the pass either\n", tag);
            dump(tag, "sunk", s, n);
        }
        free(off); free(cs); free(s); free(w);
    }
    closedir(d); unsetenv("DM_VK_MEMU_SINK");
    printf("t_android_memu: %s: %d task and mesh modules, %d with lookup helpers, %d helper calls; %d units moved in %d modules (%d validated with and without), %d refused, %d failed\n",
           dir, nmod, nhelp, nunits, nmoved, nmovmod, nval, nrefused, bad);
    CHECK(nmod && !bad, "every module of %s reordered inside blocks, converted with and without the pass, and valid with it where valid without", dir);
}

int main(void) {
    g_val = system("spirv-val --version >/dev/null 2>&1") == 0;
    t_order();
    t_feeds();
    t_cond();
    t_sync();
    t_sink();
    { const char *md = getenv("DM_VK_MEMU_MODS"); if (md) t_sink_mods(md); }
    char err[256]; vka_memu_layout L; size_t on;
    // The layouts
    CHECK(vka_memu_layout_of(MEMU_MESH_TRI, sizeof MEMU_MESH_TRI / 4, &L, err, sizeof err), "triangle mesh layout (%s)", err);
    CHECK(!L.task && L.max_v == 64 && L.max_p == 126 && !L.points && L.nvloc == 2 && L.vloc[0] == 0 && L.vloc[1] == 2 && !L.nploc && L.vw == 12 && L.indexed && L.payload_words == 8 && L.threads == 32,
          "triangle mesh: 64 / 126, locations 0 and 2, 12 words a vertex, indexed, 8 payload words (v %u p %u n %d vw %u idx %d pl %u)", L.max_v, L.max_p, L.nvloc, L.vw, L.indexed, L.payload_words);
    uint32_t rec[32] = {0}; vka_memu_rec_mesh(&L, rec);
    CHECK(rec[VKA_MEMU_R_VSTRIDE] == 64 * 12 && rec[VKA_MEMU_R_PSTRIDE] == 126 * 3 && rec[VKA_MEMU_R_DRAWV] == 378 && (rec[VKA_MEMU_R_FLAGS] & VKA_MEMU_F_INDEXED), "indexed record words");
    CHECK(vka_memu_layout_of(MEMU_MESH_PTS, sizeof MEMU_MESH_PTS / 4, &L, err, sizeof err), "points mesh layout (%s)", err);
    CHECK(L.points && L.point_size && L.cull && L.nploc == 1 && L.ploc[0] == 1 && !L.nvloc && L.vw == 5 && L.pw == 6 && !L.indexed && !L.payload_words,
          "points mesh: point size, cull, per-primitive location 1, 5 words a vertex, 6 a point, expanded (vw %u pw %u)", L.vw, L.pw);
    memset(rec, 0, sizeof rec); vka_memu_rec_mesh(&L, rec);
    CHECK(rec[VKA_MEMU_R_VSTRIDE] == 32 * 5 + 32 * 6 && rec[VKA_MEMU_R_VSTRIDE] == rec[VKA_MEMU_R_PSTRIDE] && rec[VKA_MEMU_R_DRAWV] == 32 && (rec[VKA_MEMU_R_FLAGS] & VKA_MEMU_F_INTERLEAVED), "interleaved record words");
    CHECK(vka_memu_layout_of(MEMU_TASK, sizeof MEMU_TASK / 4, &L, err, sizeof err) && L.task && L.payload_words == 8, "task layout (%s)", err);
    CHECK(!vka_memu_layout_of(MEMU_FS_PRIM, sizeof MEMU_FS_PRIM / 4, &L, err, sizeof err), "a pixel shader is no task or mesh module");
    // The conversions
    convert(MEMU_MESH_TRI, sizeof MEMU_MESH_TRI / 4, 0, "mesh_tri", &L);
    convert(MEMU_MESH_PTS, sizeof MEMU_MESH_PTS / 4, 0, "mesh_pts", &L);
    convert(MEMU_TASK, sizeof MEMU_TASK / 4, 0, "task", &L);
    convert(MEMU_MESH_RAW, sizeof MEMU_MESH_RAW / 4, 0, "mesh_raw", &L);
    {   // the translator's indexed shuffle helper (memu/mesh_shfl.spvasm: source lane (lane & 96) | j, its result used only where j is its own half's lane): paired with
        // its subgroup operations as they are (build 473; build 472 left 16 of Ocarina of Time's foliage mesh modules unpaired on it)
        CHECK(convert(MEMU_MESH_SHFL, sizeof MEMU_MESH_SHFL / 4, 0, "mesh_shfl", &L), "mesh_shfl converts");
        int pd = 0; size_t pn = 0; char e[256] = ""; uint32_t *pq = vka_memu_cs2(MEMU_MESH_SHFL, sizeof MEMU_MESH_SHFL / 4, 3, &pn, &pd, e, sizeof e);
        CHECK(pq && pd == 2, "mesh_shfl: paired with half-aware subgroup operations (%d: %s)", pd, e);
        CHECK(pq && count_op(pq, pn, 345) == 1, "mesh_shfl: its shuffle kept");
        // its storage-buffer atomic (result unused) kept in pairs: its value an OpSelect, the identity in a half past the count (vka_memu_spv.c pair_atomic_ok)
        uint32_t av = 0, selv = 0;
        for (size_t i = 5; pq && i < pn && (pq[i] >> 16); i += pq[i] >> 16) if ((pq[i] & 0xffff) == 234) av = pq[i + 6];
        for (size_t i = 5; pq && av && i < pn && (pq[i] >> 16); i += pq[i] >> 16) if ((pq[i] & 0xffff) == 169 && pq[i + 2] == av) selv = av;
        CHECK(av && selv, "mesh_shfl: the atomic's value chosen by the half (%u)", av);
        free(pq);
        // the atomic's result used (the fixture's OpCopyObject pointed at it): not paired
        uint32_t cp[sizeof MEMU_MESH_SHFL / 4]; memcpy(cp, MEMU_MESH_SHFL, sizeof cp); uint32_t ar = 0; uint32_t *cpo = NULL;
        for (size_t i = 5; i < sizeof cp / 4 && (cp[i] >> 16); i += cp[i] >> 16) { if ((cp[i] & 0xffff) == 234) ar = cp[i + 2]; if ((cp[i] & 0xffff) == 83) cpo = cp + i; }
        CHECK(ar && cpo, "mesh_shfl: the atomic and the copy found");
        if (ar && cpo) {
            cpo[3] = ar; pd = 0; e[0] = 0; pq = vka_memu_cs2(cp, sizeof cp / 4, 3, &pn, &pd, e, sizeof e);
            CHECK(pq && pd == -1 && strstr(e, "an atomic (op 234)"), "mesh_shfl: an atomic whose result is used is not paired without bit 4 (%d: %s)", pd, e); free(pq);
            // With pair bit 4 (DM_VK_MESH_PAIR_SKIP_DUP): no OpControlBarrier, so the trailing odd half skips m.entry() and the module pairs cleanly
            pd = 0; e[0] = 0; pq = vka_memu_cs2(cp, sizeof cp / 4, 7, &pn, &pd, e, sizeof e);
            CHECK(pq && pd == 2, "mesh_shfl: result-used atomic paired when barrier-free with bit 4 (%d: %s)", pd, e);
            CHECK(pq && validate(pq, pn, "mesh_shfl_skip_dup"), "mesh_shfl_skip_dup: valid SPIR-V");
            CHECK(pq && count_op(pq, pn, 170) >= 1, "mesh_shfl_skip_dup: emu_main guards entry call with OpIEqual");
            // With an OpControlBarrier injected at top level of main + a StorageBuffer OpStore, bit 4 pairs via guard_sb:
            // the result-used OpAtomicIAdd takes the identity in dupv != 0 and the StorageBuffer OpStore is wrapped in if (dupv == 0).
            uint32_t cb[sizeof cp / 4 + 7]; size_t ret_at = 0; uint32_t sb_ptr = 0, c0id = 0, c1id = 0;
            for (size_t i = 5; i < sizeof cp / 4 && (cp[i] >> 16); i += cp[i] >> 16) {
                uint32_t op = cp[i] & 0xffff, len = cp[i] >> 16;
                if (op == 253) ret_at = i;
                if (op == 234) sb_ptr = cp[i + 3];
                if (op == 43 && len == 4) { if (cp[i + 3] == 0 && !c0id) c0id = cp[i + 2]; if (cp[i + 3] == 1 && !c1id) c1id = cp[i + 2]; }
            }
            CHECK(ret_at > 0 && sb_ptr && c0id && c1id, "mesh_shfl: OpReturn, sb ptr, and constants found");
            if (ret_at > 0 && sb_ptr && c0id && c1id) {
                memcpy(cb, cp, ret_at * 4);
                // OpStore %sb_ptr %ar (op 62, len 3) followed by OpControlBarrier %uint_1 %uint_1 %uint_0 (op 224, len 4)
                cb[ret_at] = (3u << 16) | 62u; cb[ret_at + 1] = sb_ptr; cb[ret_at + 2] = ar;
                cb[ret_at + 3] = (4u << 16) | 224u; cb[ret_at + 4] = c1id; cb[ret_at + 5] = c1id; cb[ret_at + 6] = c0id;
                memcpy(cb + ret_at + 7, cp + ret_at, (sizeof cp / 4 - ret_at) * 4);
                pd = 0; e[0] = 0; uint32_t *pqb = vka_memu_cs2(cb, sizeof cb / 4, 7, &pn, &pd, e, sizeof e);
                CHECK(pqb && pd == 2, "mesh_shfl: result-used atomic + OpControlBarrier + sb OpStore paired with bit 4 (%d: %s)", pd, e);
                CHECK(pqb && validate(pqb, pn, "mesh_shfl_guard_sb"), "mesh_shfl_guard_sb: valid SPIR-V");
                // Verify the atomic's operand is selected by dupv AND the StorageBuffer OpStore is guarded by OpIEqual
                uint32_t av2 = 0, selv2 = 0;
                for (size_t i = 5; pqb && i < pn && (pqb[i] >> 16); i += pqb[i] >> 16) if ((pqb[i] & 0xffff) == 234) av2 = pqb[i + 6];
                for (size_t i = 5; pqb && av2 && i < pn && (pqb[i] >> 16); i += pqb[i] >> 16) if ((pqb[i] & 0xffff) == 169 && pqb[i + 2] == av2) selv2 = av2;
                CHECK(av2 && selv2, "mesh_shfl_guard_sb: result-used atomic value chosen by dupv (%u)", av2);
                CHECK(pqb && count_op(pqb, pn, 170) >= 1, "mesh_shfl_guard_sb: StorageBuffer OpStore guarded by OpIEqual");
                // Without bit 4, the same module stays unpaired
                int pd3 = 0; size_t pn3 = 0; char e3[256] = ""; uint32_t *pq3 = vka_memu_cs2(cb, sizeof cb / 4, 3, &pn3, &pd3, e3, sizeof e3);
                CHECK(pq3 && pd3 == -1 && strstr(e3, "an atomic (op 234)"), "mesh_shfl_guard_sb: refused without bit 4 (%d: %s)", pd3, e3);
                free(pq3);
                // With an OpAtomicStore (no identity, op 228) + OpControlBarrier, even bit 4 refuses
                uint32_t cb2[sizeof cb / 4]; memcpy(cb2, cb, sizeof cb);
                for (size_t i = 5; i < sizeof cb2 / 4 && (cb2[i] >> 16); i += cb2[i] >> 16) if ((cb2[i] & 0xffff) == 234) { cb2[i] = (7u << 16) | 228u; break; }
                int pd4 = 0; size_t pn4 = 0; char e4[256] = ""; uint32_t *pq4 = vka_memu_cs2(cb2, sizeof cb2 / 4, 7, &pn4, &pd4, e4, sizeof e4);
                CHECK(pq4 && pd4 == -1 && strstr(e4, "an atomic (op 228)"), "mesh_shfl_guard_sb: non-identity atomic with barrier refused (%d: %s)", pd4, e4);
                free(pq4);
                free(pqb);
            }
            free(pq);
        }
    }
    {   // the paired workgroup memory limit (vka_memu_pair_shared; the replay sets the device's, DM_VK_MESH_PAIR_KB): the task fixture's 8-word payload, 64 bytes paired,
        // refused under a 32-byte limit with the sizes in the reason, paired again at the default
        uint32_t keep = vka_memu_pair_shared; vka_memu_pair_shared = 32;
        int pd = 0; size_t pn = 0; char e[256] = ""; uint32_t *pq = vka_memu_cs2(MEMU_TASK, sizeof MEMU_TASK / 4, 3, &pn, &pd, e, sizeof e);
        CHECK(pq && pd == -1 && strstr(e, "64 paired (the limit 32)"), "task: not paired over the limit (%d: %s)", pd, e); free(pq);
        vka_memu_pair_shared = keep; pd = 0; pq = vka_memu_cs2(MEMU_TASK, sizeof MEMU_TASK / 4, 3, &pn, &pd, e, sizeof e);
        CHECK(pq && pd > 0, "task: paired within the default limit (%d)", pd); free(pq);
    }
    {   // a mesh module's raw helper calls sunk and its pool entry cache applied before the conversion, as vka_shader_memu_words does (build 445): the two calls move to
        // their first use, the module stays valid, and it converts (and pairs) as the module the library holds does
        size_t sn = 0, gn = 0; int mv = 0, ld = 0; char e[256] = "";
        uint32_t *s = vka_spv_sink_helpers(MEMU_MESH_RAW, sizeof MEMU_MESH_RAW / 4, &sn, &mv, e, sizeof e);
        CHECK(s && mv > 0, "mesh_raw: helper calls sunk (%d moved; %s)", mv, e);
        if (s) {
            CHECK(validate(s, sn, "mesh_raw_sunk"), "mesh_raw: sunk module valid");
            e[0] = 0; uint32_t *g = vka_spv_gmem_cache(s, sn, &gn, &ld, e, sizeof e);   // (no pool table in the fixture: refused or unchanged, either way it converts)
            const uint32_t *in = g ? g : s; size_t inn = g ? gn : sn;
            CHECK(convert(in, inn, 0, "mesh_raw_prep", &L), "mesh_raw: converted after the rewrites");
            free(g); free(s);
        }
    }
    {   // the converted triangle mesh stores every word of its outputs into the arena: 4 (position) + 1 (z again) + 4 (location 0) + 1 (location 2's component) + 3 (indices)
        size_t n; uint32_t *o = vka_memu_cs(MEMU_MESH_TRI, sizeof MEMU_MESH_TRI / 4, &n, err, sizeof err);
        CHECK(o && count_op(o, n, 62) >= 13, "13 word stores into the arena at least (%d stores)", o ? count_op(o, n, 62) : -1);
        int bind = 0; for (size_t i = 5; o && i < n; i += o[i] >> 16) if ((o[i] & 0xffff) == 71 && o[i + 2] == 33 && (o[i + 3] == VKA_MEMU_ARENA_BINDING || o[i + 3] == VKA_MEMU_REC_BINDING)) bind++;
        CHECK(bind == 2, "the arena and the records bound at VKA_MEMU_ARENA_BINDING / _REC_BINDING");
        // position invariance: each floating-point result NoContraction, once (the fixture's OpFMul, and its OpFAdd that already was)
        CHECK(o && count_dec(o, n, 42) == 2, "the OpFMul and the OpFAdd NoContraction, each once (%d)", o ? count_dec(o, n, 42) : -1);
        free(o);
    }
    {   // the pixel shader made flat
        uint32_t *o = vka_memu_fs_flat(MEMU_FS_PRIM, sizeof MEMU_FS_PRIM / 4, &on, err, sizeof err);
        CHECK(o && count_dec(o, on, 5271) == 0 && count_dec(o, on, 14) == 1 && count_op(o, on, 10) == 0, "per-primitive input made flat, the extension dropped (%s)", err);
        if (o) CHECK(validate(o, on, "fs_flat"), "flat pixel shader valid");
        free(o);
        o = vka_memu_fs_flat(MEMU_MESH_TRI, sizeof MEMU_MESH_TRI / 4, &on, err, sizeof err);
        CHECK(!o && !err[0], "a module without per-primitive inputs: nothing to do");
    }
    // A real library (DM_VK_MEMU_LIB)
    const char *lp = getenv("DM_VK_MEMU_LIB"); g_out = getenv("DM_VK_MEMU_OUT");
    if (lp) {
        vka_shlib S; CHECK(vka_shlib_open(&S, lp, NULL, NULL, NULL, NULL, err, sizeof err), "%s: %s", lp, err);
        int nt = 0, nm = 0, nf = 0, bad = 0, refused = 0, nidx = 0, npts = 0, nprim = 0;
        for (uint32_t i = 0; S.h && i < S.h->entry_count; i++) {
            const dmsh_vk_entry *e = &S.ent[i];
            int ts = e->stage == DMSH_VK_STAGE_TS, ms = e->stage == DMSH_VK_STAGE_MS, fs = e->stage == DMSH_VK_STAGE_FS && (e->flags & DMSH_VK_F_MESH_PRIM);
            if (!ts && !ms && !fs) continue;
            const dmsh_vk_module *m = vka_shlib_module(&S, e, DMSH_VK_MOD_BASE); if (!m) continue;
            size_t nb; uint32_t *w = vka_shlib_spirv(&S, m, &nb, err, sizeof err); if (!w) { bad++; continue; }
            if ((ts || ms) && !getenv("DM_VK_MEMU_NOPREP")) {   // the helper rewrites the replay runs first (vka_shader_memu_words; DM_VK_MEMU_NOPREP=1: the library's words)
                size_t pn = 0; int pk = 0; char pe[256]; uint32_t *p2 = vka_spv_sink_helpers(w, nb / 4, &pn, &pk, pe, sizeof pe); if (p2) { free(w); w = p2; nb = pn * 4; }
                if (getenv("DM_VK_GMEM_ONE")) { p2 = vka_spv_gmem_one(w, nb / 4, &pn, &pk, pe, sizeof pe); if (p2) { free(w); w = p2; nb = pn * 4; } }   // (as the replay with the flat window as one buffer)
                p2 = vka_spv_gmem_cache(w, nb / 4, &pn, &pk, pe, sizeof pe); if (p2) { free(w); w = p2; nb = pn * 4; }
            }
            char tag[64]; snprintf(tag, sizeof tag, "%s_%016llx", ts ? "ts" : ms ? "ms" : "fs", (unsigned long long)e->key);
            if (fs) { nf++; uint32_t *o = vka_memu_fs_flat(w, nb / 4, &on, err, sizeof err); if (!o || !validate(o, on, tag)) { bad++; if (!o) printf("  %s: %s\n", tag, err); } if (o) { dump(tag, "in", w, nb / 4); dump(tag, "flat", o, on); } free(o); }
            else {
                for (int gl = 0; gl < 2; gl++) {
                    if (gl && !(e->flags & DMSH_VK_F_GL_DEPTH)) break;
                    char t2[80]; snprintf(t2, sizeof t2, "%s_gl%d", tag, gl);
                    vka_memu_layout L2; char e2[256];
                    if (!vka_memu_layout_of(w, nb / 4, &L2, e2, sizeof e2)) { refused++; if (refused <= 8) printf("  %s refused: %s\n", tag, e2); break; }
                    if (!gl) { if (ts) nt++; else { nm++; nidx += L2.indexed; npts += L2.points; nprim += L2.nploc > 0; } }
                    if (!convert(w, nb / 4, gl, gl ? t2 : tag, &L2)) bad++;
                }
            }
            free(w);
        }
        printf("t_android_memu: %s: %d task and %d mesh modules converted (%d indexed, %d points, %d with per-primitive values), %d pixel shaders made flat; %d refused, %d failed\n",
               lp, nt, nm, nidx, npts, nprim, nf, refused, bad);
        CHECK(!bad, "every module of the library converts and validates");
        vka_shlib_close(&S);
    }
    // A folder of task / mesh modules (DM_VK_MEMU_SPV: the -v100.spv files DM_VK_MESH_DUMP writes): each converted, with and without pairs, and validated. The pairs'
    // rewrite once replaced an OpExtInst's instruction number (43, FClamp) that equalled a Workgroup variable's id: valid modules only from here caught it
    const char *sd = getenv("DM_VK_MEMU_SPV");
    if (sd) {
        const char *kb = getenv("DM_VK_MESH_PAIR_KB"); if (kb && atoi(kb) > 0) vka_memu_pair_shared = (uint32_t)atoi(kb) * 1024u;   // as the replay takes it (default here 16)
        DIR *dir = opendir(sd); int n = 0, bad = 0;
        for (struct dirent *de; dir && (de = readdir(dir));) {
            size_t ln = strlen(de->d_name); if (ln < 9 || strcmp(de->d_name + ln - 9, "-v100.spv")) continue;
            char path[1024]; snprintf(path, sizeof path, "%s/%s", sd, de->d_name);
            FILE *f = fopen(path, "rb"); if (!f) continue;
            fseek(f, 0, SEEK_END); long sz = ftell(f); rewind(f);
            uint32_t *w = sz > 20 ? malloc(sz) : NULL; size_t got = w ? fread(w, 1, sz, f) : 0; fclose(f);
            if (!w || got != (size_t)sz) { free(w); continue; }
            vka_memu_layout L2; char e2[256];
            if (vka_memu_layout_of(w, sz / 4, &L2, e2, sizeof e2)) { n++; if (!convert(w, sz / 4, 0, de->d_name, &L2)) bad++; }
            free(w);
        }
        if (dir) closedir(dir);
        printf("t_android_memu: %s: %d modules converted, %d failed\n", sd, n, bad);
    }
    printf("t_android_memu: %s%s\n", g_fail ? "FAILED" : "ok", g_val ? "" : " (no spirv-val: structure only)");
    return g_fail ? 1 : 0;
}
