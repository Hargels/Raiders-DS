// SPDX-FileCopyrightText: Copyright 2026 Hokkaido contributors (the compute mesh emulation: pavelgajdo/Hokkaido #569 per-submission arena, #642 descriptor budget)
// SPDX-FileCopyrightText: Copyright 2026 Banana Native (this port)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// NVN2 task and mesh draws through compute (docs/reference/rendering.md "Mesh draws through compute"), the Vulkan side that is not a draw: each task / mesh shader's
// compute form and vertex shader (made from the library's own modules by vka_memu_spv.c, as derived shaders with keys of their own, so the pipeline cache and the
// prewarm list keep them), the arena the converted modules write into (device-local, one per submission in flight, grown when a submission asked for more), and the
// helper passes (memu/memu_setup.comp, memu/memu_dist.comp). The batches of a pass's draws are vka_draw.c's (vka_memu_draw.inc); the look-ahead that finds them is
// vka_exec.c's memu_scan. GPL-3.0-or-later: see vka_memu_abi.h.
#if defined(__ANDROID__)
#include "vka.h"
#include "vka_memu.h"
#include "vka_memu_abi.h"
#include "vka_memu_helpers_spv.h"
#include "vka_spvpatch.h"
#include "vka_arena.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

uint64_t vka_memu_n_batches, vka_memu_n_draws, vka_memu_n_splits, vka_memu_n_skip;
extern uint64_t vka_memu_n_cross, vka_memu_n_dropped, vka_memu_n_nbar;   // vka_memu_draw.inc
extern uint64_t vka_memu_n_output_bar;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
static const char *stage_name(int st) { return st == DMSH_VK_STAGE_TS ? "task" : "mesh"; }

// ---------- Shaders ----------
static VkShaderModule make_module(const uint32_t *w, size_t n) {
    VkShaderModuleCreateInfo ci = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO, .codeSize = n * 4, .pCode = w};
    VkShaderModule m = VK_NULL_HANDLE; if (vk.vkCreateShaderModule(V.dev, &ci, NULL, &m)) m = VK_NULL_HANDLE;
    return m;
}
vka_memu_sh *vka_memu_of(vka_shader *s) {
    if (!s || !s->e || (s->e->stage != DMSH_VK_STAGE_TS && s->e->stage != DMSH_VK_STAGE_MS)) return NULL;
    pthread_mutex_lock(&g_mu);
    vka_memu_sh *d = s->memu_d;
    if (d) { pthread_mutex_unlock(&g_mu); return d->state > 0 ? d : NULL; }
    d = calloc(1, sizeof *d); char err[256] = ""; size_t nb = 0;
    uint32_t *w = vka_shader_memu_words(s, &nb, err, sizeof err);
    if (w && vka_memu_layout_of(w, nb / 4, &d->L, err, sizeof err)) {
        d->state = 1;
        // The storage buffers its stage binds and the emulation's two, within the device's limit for one compute stage (Hokkaido #642). And its workgroup
        for (unsigned i = 0; i < s->e->bind_count; i++) if (s->b[i].desc == VK_DESCRIPTOR_TYPE_STORAGE_BUFFER) d->nsb += s->b[i].count ? s->b[i].count : 1;
        d->nsb += 2;
        if (d->nsb > V.props.limits.maxPerStageDescriptorStorageBuffers) { snprintf(err, sizeof err, "%u storage buffers with the arena and the records, the device's compute stage takes %u", d->nsb, V.props.limits.maxPerStageDescriptorStorageBuffers); d->state = -1; }
        if (d->L.threads > V.props.limits.maxComputeWorkGroupInvocations) { snprintf(err, sizeof err, "a workgroup of %u invocations", d->L.threads); d->state = -1; }
        d->ce = *s->e; d->ce.stage = DMSH_VK_STAGE_CS; d->ce.key = s->key ^ VKA_MEMU_KEY_CS;
        memset(&d->ve, 0, sizeof d->ve); d->ve.key = s->key ^ VKA_MEMU_KEY_VS; d->ve.stage = DMSH_VK_STAGE_VS;
    } else d->state = -1;
    free(w);
    if (d->state < 0) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16) VRED("%s shader %016llx is not drawn through compute: %s; its draws are skipped", stage_name(s->e->stage), (unsigned long long)s->key, err); }
    else { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 4) VLOG("%s shader %016llx through compute: %u x %u x %u invocations%s", stage_name(s->e->stage), (unsigned long long)s->key, d->L.local[0], d->L.local[1], d->L.local[2],
                                                                     d->L.task ? "" : d->L.indexed ? ", indexed triangles" : d->L.points ? ", points" : ", triangles with per-primitive values"); }
    s->memu_d = d;
    pthread_mutex_unlock(&g_mu);
    return d->state > 0 ? d : NULL;
}
// A derived shader: s's fields, its own entry, key and module (vka_shader_remap's form)
static vka_shader *derive(vka_shader *s, const dmsh_vk_entry *e, VkShaderModule mod, uint8_t kind) {
    vka_shader *v = calloc(1, sizeof *v);
    *v = *s; memset(v->mods, 0, sizeof v->mods); v->mods[DMSH_VK_MOD_BASE] = mod;
    v->vin = v->fout = NULL; v->img = NULL; v->tex = NULL; v->gslink = NULL; v->gs_claim = VK_NULL_HANDLE; v->inst_bind = 0; v->frz[0] = v->frz[1] = VK_NULL_HANDLE; v->frz_none = 1;
    v->memu_d = NULL; v->memu = kind; v->e = e; v->key = e->key; v->chash = 0;
    v->pins = 0; v->own_mod = 1; v->rel_once = 0;   // (its module is its own: never given back, DM_VK_MOD_RELEASE)
    if (kind == 2) { v->b = NULL; v->c1_len = 0; }
    return v;
}
vka_shader *vka_memu_cs_of(vka_shader *s, int gl) {
    vka_memu_sh *d = vka_memu_of(s); if (!d) return NULL;
    gl = gl && (s->e->flags & DMSH_VK_F_GL_DEPTH) ? 1 : 0;
    pthread_mutex_lock(&g_mu); vka_shader *have = d->cs[gl]; pthread_mutex_unlock(&g_mu);
    if (have) return have;
    char err[256] = ""; size_t nb = 0, fn = 0, on = 0;
    uint32_t *w = vka_shader_memu_words(s, &nb, err, sizeof err);
    uint32_t *fz = w ? vka_spv_spec_freeze(w, nb / 4, DMSH_VK_SPEC_GL_DEPTH, (uint32_t)gl, &fn) : NULL;   // (folded: Qualcomm's lanes read 0 in a compute module with a specialization constant)
    // Pairs (vka_memu_spv.c pair_ok): a mesh workgroup of 32 invocations runs two to a compute workgroup of 64 where the device's smallest subgroup is 64 or more (Adreno:
    // a workgroup of 32 filled half of each wave). DM_VK_MESH_PAIR (read once): 1 (default) where the subgroups are 64 or more, 0 never, 2 on any device. (Builds 395-396
    // crashed Turnip's spirv_to_nir: the pairs' rewrite had replaced an OpExtInst's instruction number equal to a Workgroup variable's id; fixed in 398)
    static int pair_env = -1; if (pair_env < 0) pair_env = VKA_ENV("DM_VK_MESH_PAIR", 1);
    // DM_VK_TASK_PAIR (read once; default 1): task modules paired too (vka_memu_spv.c pair_ok, half_aware: Ocarina of Time's task programs filled half of each wave,
    // about 9 ms of a 55 ms GPU frame in Zora's Domain, build 409's profile, 2026-11-26); 0 only mesh modules
    static int task_env = -1; if (task_env < 0) task_env = VKA_ENV("DM_VK_TASK_PAIR", 1);
    // DM_VK_MESH_PAIR_KB (read once): the most workgroup memory a paired module may hold, in KiB; default the device's maxComputeSharedMemorySize (32 on Turnip and
    // Qualcomm's driver; before build 473 always 16, Vulkan's least, which left Ocarina of Time's foliage mesh modules of 8-16 KiB each unpaired)
    static _Atomic int pkb_done; if (!atomic_load(&pkb_done)) { int kb = VKA_ENV("DM_VK_MESH_PAIR_KB", -1); uint32_t dev = V.props.limits.maxComputeSharedMemorySize;
        uint32_t want = kb > 0 ? (uint32_t)kb * 1024u : dev; if (want < 16384) want = 16384; if (dev >= 16384 && want > dev) want = dev; vka_memu_pair_shared = want;
        if (!atomic_exchange(&pkb_done, 1)) VLOG("mesh draws through compute: pairs hold up to %u KiB of workgroup memory (the device's %u; DM_VK_MESH_PAIR_KB=16: Vulkan's least)", want / 1024, dev / 1024); }
    // DM_VK_MESH_PAIR_SKIP_DUP (read once; default 1): pair barrier-free 32-wide modules whose atomics/returns
    // cannot be repeated in a trailing odd half by skipping the entry call when dupv != 0 (vka_memu_spv.c pair bit 4).
    static int skip_dup_env = -1; if (skip_dup_env < 0) skip_dup_env = VKA_ENV("DM_VK_MESH_PAIR_SKIP_DUP", 1);
    int pair = pair_env == 2 || (pair_env == 1 && (V.subgroup_min ? V.subgroup_min : V.subgroup_size) >= 64), paired = 0;
    if (pair && task_env) pair |= 2;
    if (pair && skip_dup_env) pair |= 4;
    uint32_t *o = w ? vka_memu_cs2(fz ? fz : w, fz ? fn : nb / 4, pair, &on, &paired, err, sizeof err) : NULL;
    if (o && pair) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 256) VLOG("%s shader %016llx through compute: %s%s%s", stage_name(s->e->stage), (unsigned long long)s->key,
                                                                              paired > 0 ? (paired == 2 ? "two workgroups to a compute workgroup of 64, its subgroup operations each half's (DM_VK_MESH_PAIR=0, DM_VK_TASK_PAIR=0: one)" : "two workgroups to a compute workgroup of 64 (DM_VK_MESH_PAIR=0: one)") : "one workgroup to a compute workgroup, not paired: ", paired > 0 ? "" : err, ""); err[0] = 0; }
    // The translator's shuffles of a lane of the invocation's own half as broadcasts (vka_spvpatch.c vka_spv_half_bcast): on Turnip each was a loop of 32 rotates, and
    // Ocarina of Time's foliage task shaders, 32 of them a pass, took about 0.98 ms a dispatch however few workgroups ran (build 468, 2026-12-01). After the conversion,
    // whose pairing reads the shuffles (vka_memu_spv.c half_aware). DM_VK_HALF_BCAST (read once; default 1): 0 leaves them; only where the compute stage runs 32 or 64 lanes
    static int hb_env = -1; if (hb_env < 0) hb_env = VKA_ENV("DM_VK_HALF_BCAST", 1);
    if (o && hb_env && vka_shader_sg_le64(DMSH_VK_STAGE_CS)) {
        size_t hn = 0; int hs = 0; char he[160] = ""; uint32_t *h = vka_spv_half_bcast(o, on, &hn, &hs, he, sizeof he);
        if (h) { free(o); o = h; on = hn; static _Atomic int n; if (atomic_fetch_add(&n, 1) < 32) VLOG("%s shader %016llx through compute: %d shuffles of a lane of its own half as broadcasts (DM_VK_HALF_BCAST=0: shuffles)", stage_name(s->e->stage), (unsigned long long)s->key, hs); }
        else if (he[0]) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VRED("%s shader %016llx: half-lane shuffles not rewritten: %s", stage_name(s->e->stage), (unsigned long long)s->key, he); }
    }
    // DM_VK_SHADER_DUMP: the mesh / task shader's words (v100) and its compute form (v101, v102 with GL depth); DM_VK_MESH_DUMP=1: every mesh and task shader's
    static int mdump = -1; if (mdump < 0) mdump = VKA_ENV("DM_VK_MESH_DUMP", 0);
    if (w) vka_shader_dump_words(s->key, 100, w, nb, mdump);
    if (o) vka_shader_dump_words(s->key, 101 + (unsigned)gl, o, on * 4, mdump);
    VkShaderModule mod = o ? make_module(o, on) : VK_NULL_HANDLE;
    vka_pstats_mod(mod, s->key);   // DM_VK_PSO_STATS_KEYS: under the mesh / task shader's own key
    free(w); free(fz); free(o);
    if (!mod) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16) VRED("%s shader %016llx: its compute form not made (%s); its draws are skipped", stage_name(s->e->stage), (unsigned long long)s->key, err[0] ? err : "vkCreateShaderModule failed"); return NULL; }
    dmsh_vk_entry *e = malloc(sizeof *e); *e = d->ce; e->key = s->key ^ VKA_MEMU_KEY_CS ^ (gl ? VKA_MEMU_KEY_GL : 0);
    e->flags &= (uint16_t)~DMSH_VK_F_GL_DEPTH;   // (the depth convention is in the module)
    vka_shader *v = derive(s, e, mod, 1);
    pthread_mutex_lock(&g_mu);
    if (d->cs[gl]) { vka_shader *h = d->cs[gl]; pthread_mutex_unlock(&g_mu); vk.vkDestroyShaderModule(V.dev, mod, NULL); free(v); free(e); return h; }
    d->cs[gl] = v; pthread_mutex_unlock(&g_mu);
    return v;
}
vka_shader *vka_memu_vs_of(vka_shader *s) {
    vka_memu_sh *d = vka_memu_of(s); if (!d || d->L.task) return NULL;
    pthread_mutex_lock(&g_mu); vka_shader *have = d->vs; pthread_mutex_unlock(&g_mu);
    if (have) return have;
    char err[256] = ""; size_t on = 0;
    uint32_t *o = vka_memu_vs(&d->L, &on, err, sizeof err);
    VkShaderModule mod = o ? make_module(o, on) : VK_NULL_HANDLE; free(o);
    if (!mod) { VRED_ONCE("mesh shader %016llx: the vertex shader of its output not made (%s); its draws are skipped", (unsigned long long)s->key, err[0] ? err : "vkCreateShaderModule failed"); return NULL; }
    vka_shader *v = derive(s, &d->ve, mod, 2);
    memset(v->fcomp, 0xf, sizeof v->fcomp);
    pthread_mutex_lock(&g_mu);
    if (d->vs) { vka_shader *h = d->vs; pthread_mutex_unlock(&g_mu); vk.vkDestroyShaderModule(V.dev, mod, NULL); free(v); return h; }
    d->vs = v; pthread_mutex_unlock(&g_mu);
    return v;
}
vka_shader *vka_memu_by_key(uint64_t key) {
    static const uint64_t tag[3] = {VKA_MEMU_KEY_CS, VKA_MEMU_KEY_CS ^ VKA_MEMU_KEY_GL, VKA_MEMU_KEY_VS};
    for (int i = 0; i < 3; i++) {
        uint64_t k = key ^ tag[i];
        if (!vka_shader_lib_has(k)) continue;
        vka_shader *s = vka_shader_by_key(k); if (!s || !s->e || s->e->stage < DMSH_VK_STAGE_TS) continue;
        return i < 2 ? vka_memu_cs_of(s, i == 1) : vka_memu_vs_of(s);
    }
    return NULL;
}

int vka_memu_vs_feeds(vka_shader *vs, vka_shader *fs) {
    if (!vs || vs->memu != 2 || !fs || !fs->e || fs->e->stage != DMSH_VK_STAGE_FS) return 1;
    vka_shader *ms = vka_shader_by_key(vs->key ^ VKA_MEMU_KEY_VS); vka_memu_sh *d = ms ? vka_memu_of(ms) : NULL;
    if (!d) return 1;
    char err[128]; size_t nb = 0; uint64_t in = 0;
    uint32_t *w = vka_shader_memu_words(fs, &nb, err, sizeof err);   // (the pixel shader's base words; their inputs are every module's)
    int known = w && vka_memu_fs_input_locs(w, nb / 4, &in);
    free(w);
    return !known || !(in & ~vka_memu_vs_locs(&d->L));
}

// ---------- The arena ----------
// One per submission in flight: taken at the submission's first emulated batch (its counter cleared in the command buffer), given the submission's fence at its commit
// (vka_memu_retire), free again once that fence is done. Each batch hands it out from its start (vka_memu_draw.inc memu_restart, DM_VK_MESH_EMU_RESET), so it holds the
// largest batch, not the whole submission. Its control words are host-visible: before reuse, the most a batch of the last submission asked for is read, and an arena
// that was too small is made again larger (to DM_VK_MESH_EMU_MB, default 256 MiB, and the device's maxStorageBufferRange, 128 MiB on Turnip; it starts at 16 MiB)
enum { NARENA = 6 };
// The most mesh draws a batch takes (vka_exec.c memu_walk; at most VKA_MEMU_ORDER_MAX, 128). One batch's output can still pass the arena's limit (a Hyrule Field
// batch of Ocarina of Time asked 128.5 MiB on Turnip, whose maxStorageBufferRange is 128 MiB): when a batch of the last submission asked for more than the arena
// at its limit, the next batches take half as many draws (down to 8), and after 64 submissions whose largest batch used at most a third of the limit they may
// take twice as many again, but never again as many as the size that outgrew it, for the rest of the run (the phone: back at 128 after a few seconds, the same
// Hyrule Field batches outgrew it again). DM_VK_MESH_EMU_BATCH=<n> (live) fixes it instead
static _Atomic int g_bcap = 128; static int g_bcap_calm, g_bceil = 128;
int vka_memu_batch_cap(void) {
    int f = VKA_ENV("DM_VK_MESH_EMU_BATCH", 0);
    if (f > 0) return f < 128 ? f : 128;
    return atomic_load_explicit(&g_bcap, memory_order_relaxed);
}
static void bcap_after(uint64_t asked, uint32_t maxw, int used) {   // the largest batch of a submission that ended (made with batches of at most used draws), against the arena's limit (words)
    int c = atomic_load_explicit(&g_bcap, memory_order_relaxed);
    if (asked > maxw) {
        // Halved from the size that submission was made with, not from the current one: the submissions still in flight when the first overflow is read
        // were made with the old size and report the same overflow (the phone: four in two seconds took 128 down to 8)
        int n = used / 2 > 8 ? used / 2 : 8;
        g_bcap_calm = 0;
        if (n < c) { atomic_store(&g_bcap, n); if (g_bceil > n) g_bceil = n;
            VLOG("mesh draws through compute: a batch of at most %d draws asked for %.1f MiB, more than the arena's %u MiB: batches take at most %d draws now, for the rest of the run (DM_VK_MESH_EMU_BATCH)", used, asked / 262144.0, maxw >> 18, n); }
    } else if (c < g_bceil && asked * 3 <= maxw && ++g_bcap_calm >= 64) {
        g_bcap_calm = 0; atomic_store(&g_bcap, c * 2);
        VLOG("mesh draws through compute: 64 submissions with every batch within a third of the arena's %u MiB: batches take at most %d draws again", maxw >> 18, c * 2);
    } else if (asked * 3 > maxw) g_bcap_calm = 0;
}
typedef struct { VkBuffer buf, ctl; VkDeviceMemory mem, cmem; volatile uint32_t *cp; uint32_t words, last_words, shrink_peak; VkDeviceSize bytes; uint64_t fence, last_ns, shrink_ns; int used, bcap; } arena;   // bcap: the batch size its submission was made with
static arena g_ar[NARENA]; static int g_cur = -1;
// The most arena any batch asked for this run, in words (DM_VK_MESH_ARENA_HW, live, default 1, 2.0.691): a new or idle-freed arena starts at it instead of 16 MiB. Each of
// the NARENA arenas learned its size alone, and DM_VK_MESH_ARENA_IDLE_MS frees an idle one back to 16 MiB, so the first heavy frame after an area change overflowed one
// arena after another: a batch past its arena leaves mesh workgroups undrawn for that frame (Ocarina of Time, Lake Hylia into Hyrule Field: 16 -> 32/40/48 MiB in a few
// frames, where the player sees a cyan frame that turns the picture white)
static uint32_t g_arena_hw;
static void ms_take(void);
// DM_VK_MESH_ARENA_ROOM (live, default 1 with DM_VK_MESH_ARENA_COMPACT=1; 2.0.731): all arenas sized by the most any batch asked for in the last 30-60 s and half as much again (vka_arena.h),
// in place of each one's own last size, which was shrunk to its peak of 10 s and 4 MiB and grown only after a batch had not fit. A camera cut or a turn to more plants then
// overflowed them one after another (17.0 of 16, 25.9 of 24, 34.0 of 32 MiB in three frames): every flash of 10-32 % of the picture in a run of 2.0.730 came with such a line
// (Ocarina of Time, AYN Thor Max, 2026-12-22, 7 of 7), and the two of 46 and 51 % outside the last fights in one of 2.0.727
static vkar_need g_need;
// DM_VK_MESH_ARENA_SHARE=1 (live; default 0; 1 in Alpine's Ocarina of Time bundle on phones of 12 GiB and less): one arena for every submission in flight instead of one each. One
// each held three times the largest batch: 384 MiB on a 12 GB AYN Odin 2 in Hyrule Field, until Android closed the game for memory (two players' reports, 2026-12-26). The GPU never
// used two at once. Only draws read an arena, always inside a render pass, and the barrier at the pass's end (vka_rp_end: all graphics stages to all commands) orders them before every
// later command of the one queue, later submissions included; a batch's last barrier does the same for its compute writes. So the next submission's compute waits for the last one's
// draws whichever buffer it writes. The control words stay one buffer a submission: the host reads them once its fence is reached. An arena of another size is made beside the one in
// use, which goes when the last submission that used it is done (vka_arena.h vkar_share)
static vkar_share g_sh = {.cur = -1};
static struct { VkBuffer buf; VkDeviceMemory mem; VkDeviceSize bytes; } g_shb[VKAR_NBUF];
static int g_cur_sh; static uint64_t g_sh_last_ns;   // the submission being recorded uses the shared arena; when one last did
static _Atomic uint64_t g_arena_bytes;
uint64_t vka_memu_bytes(void) { return atomic_load(&g_arena_bytes); }
static void arena_free(arena *a) {
    if (a->buf) {
        vk.vkDestroyBuffer(V.dev, a->buf, NULL); vk.vkFreeMemory(V.dev, a->mem, NULL);
        atomic_fetch_sub(&g_arena_bytes, a->bytes);
    }
    a->buf = VK_NULL_HANDLE; a->mem = VK_NULL_HANDLE; a->words = 0; a->bytes = 0;
}
static int arena_buf(uint32_t words, VkBuffer *buf, VkDeviceMemory *mem, VkDeviceSize *bytes) {
    *buf = VK_NULL_HANDLE; *mem = VK_NULL_HANDLE;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = (VkDeviceSize)words * 4, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    if (vk.vkCreateBuffer(V.dev, &bi, NULL, buf)) { *buf = VK_NULL_HANDLE; return 0; }
    VkMemoryRequirements mr; vk.vkGetBufferMemoryRequirements(V.dev, *buf, &mr);
    uint32_t t = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0); if (t == UINT32_MAX) t = vka_mem_type(mr.memoryTypeBits, 0, 0);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = t};
    if (t == UINT32_MAX || vk.vkAllocateMemory(V.dev, &ai, NULL, mem) || vk.vkBindBufferMemory(V.dev, *buf, *mem, 0)) {
        if (*mem) vk.vkFreeMemory(V.dev, *mem, NULL);
        vk.vkDestroyBuffer(V.dev, *buf, NULL); *buf = VK_NULL_HANDLE; *mem = VK_NULL_HANDLE; return 0; }
    *bytes = mr.size; atomic_fetch_add(&g_arena_bytes, mr.size); vka_mem_grew(mr.size);
    return 1;
}
static int arena_ctl(arena *a) {   // the control words, host-visible, kept for the run
    if (!a->ctl) {
        VkMemoryRequirements mr; uint32_t t;
        VkBufferCreateInfo ci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 64, .usage = VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT};
        if (vk.vkCreateBuffer(V.dev, &ci, NULL, &a->ctl)) { a->ctl = VK_NULL_HANDLE; return 0; }
        vk.vkGetBufferMemoryRequirements(V.dev, a->ctl, &mr);
        t = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
        VkMemoryAllocateInfo ci2 = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = t}; void *p = NULL;
        if (t == UINT32_MAX || vk.vkAllocateMemory(V.dev, &ci2, NULL, &a->cmem) || vk.vkBindBufferMemory(V.dev, a->ctl, a->cmem, 0) || vk.vkMapMemory(V.dev, a->cmem, 0, VK_WHOLE_SIZE, 0, &p)) {
            if (a->cmem) vk.vkFreeMemory(V.dev, a->cmem, NULL); vk.vkDestroyBuffer(V.dev, a->ctl, NULL); a->ctl = VK_NULL_HANDLE; a->cmem = VK_NULL_HANDLE; return 0; }
        a->cp = p; a->cp[VKA_MEMU_CTL_COUNTER] = a->cp[VKA_MEMU_CTL_ASKED] = 0;
    }
    return 1;
}
static int arena_make(arena *a, uint32_t words) {
    if (!arena_buf(words, &a->buf, &a->mem, &a->bytes)) return 0;
    a->words = words; a->last_words = words; a->shrink_ns = 0; a->shrink_peak = 0;
    if (!arena_ctl(a)) { arena_free(a); return 0; }
    return 1;
}
static void share_free(int i) {
    vk.vkDestroyBuffer(V.dev, g_shb[i].buf, NULL); vk.vkFreeMemory(V.dev, g_shb[i].mem, NULL); atomic_fetch_sub(&g_arena_bytes, g_shb[i].bytes);
    memset(&g_shb[i], 0, sizeof g_shb[i]); g_sh.b[i].words = 0; g_sh.b[i].fence = 0;
    if (g_sh.cur == i) g_sh.cur = -1;
}
static void share_reap(uint64_t done) { for (int i; (i = vkar_share_dead(&g_sh, done)) >= 0; ) share_free(i); }
// A submission takes the shared arena with the control words of slot k (its last submission is done): 0 no memory for one
static int share_take(int k, uint64_t done) {
    arena *a = &g_ar[k];
    if (a->buf) arena_free(a);   // (the switch turned on in play: the slot's own)
    share_reap(done);
    uint32_t maxw = (uint32_t)((uint64_t)VKA_ENV("DM_VK_MESH_EMU_MB", 256) << 18), rng = V.props.limits.maxStorageBufferRange / 4, start = (uint32_t)VKA_ENV("DM_VK_MESH_ARENA_START_MB", 16) << 18, want;
    int byrng = rng && maxw > rng; if (byrng) maxw = rng;
    const char *lim = byrng ? "the device's maxStorageBufferRange" : "DM_VK_MESH_EMU_MB";
    if (!arena_ctl(a)) return 0;
    uint32_t asked = a->cp[VKA_MEMU_CTL_ASKED], had = a->words;   // (what the slot's last submission asked for, and had)
    bcap_after(asked, maxw, a->bcap ? a->bcap : 128);
    uint32_t need = vkar_ask(&g_need, asked, now_ns());
    int i = vkar_share_need(&g_sh, need, start, maxw, &want);
    if (had && asked > had) {
        if (had >= maxw) VRED_ONCE("mesh draws through compute: a batch asked for %.1f MiB of arena, more than %u MiB (%s): some mesh workgroups were not drawn", asked / 262144.0, maxw >> 18, lim);
        else VLOG("mesh draws through compute: a batch asked for %.1f MiB of arena, it had %.1f: now %.1f MiB (at most %u MiB: %s)", asked / 262144.0, had / 262144.0, want / 262144.0, maxw >> 18, lim);
    }
    if (i >= 0) {
        uint32_t was = g_sh.cur >= 0 ? g_sh.b[g_sh.cur].words : 0;
        if (arena_buf(want, &g_shb[i].buf, &g_shb[i].mem, &g_shb[i].bytes)) {
            g_sh.b[i].words = want; g_sh.b[i].fence = 0; g_sh.cur = i;   // (the one before goes once its last submission is done: share_reap)
            static _Atomic int n; if (atomic_fetch_add(&n, 1) < 24)
                VLOG("mesh draws through compute: one arena for all submissions, %.0f -> %.0f MiB (the most asked for lately %.1f MiB, DM_VK_MESH_ARENA_SHARE)", was / 262144.0, want / 262144.0, need / 262144.0);
        } else if (g_sh.cur < 0) return 0;   // (else the arena as it is)
    }
    a->words = g_sh.b[g_sh.cur].words;
    return 1;
}
int vka_memu_arena(VkCommandBuffer cb, VkBuffer *buf, VkBuffer *ctl, uint32_t *cap) {
    int fresh = 0;
    if (g_cur < 0) {
        ms_take();
        uint64_t done = vka_done(); int k = -1, share = VKA_ENV("DM_VK_MESH_ARENA_SHARE", 0);
        for (int i = 0; i < NARENA && k < 0; i++) if ((share ? g_ar[i].ctl : g_ar[i].buf) && !g_ar[i].used && g_ar[i].fence <= done) k = i;
        for (int i = 0; i < NARENA && k < 0; i++) if (!g_ar[i].buf && !g_ar[i].used && g_ar[i].fence <= done) k = i;   // (without a buffer the slot can still be in flight: the shared arena's)
        if (k < 0) { VRED_ONCE("mesh draws through compute: more than %d submissions in flight with them; the draws of this one are skipped", NARENA); return 0; }
        arena *a = &g_ar[k];
        if (share) {
            if (!share_take(k, done)) { VRED_ONCE("mesh draws through compute: no memory for the shared arena; the mesh draws are skipped"); return 0; }
            a->used = 1; g_cur = k; g_cur_sh = 1; a->bcap = vka_memu_batch_cap();
            vk.vkCmdFillBuffer(cb, a->ctl, 0, 64, 0);   // (as below)
            *buf = g_shb[g_sh.cur].buf; *ctl = a->ctl; *cap = a->words;
            return 2;
        }
        uint32_t maxw = (uint32_t)((uint64_t)VKA_ENV("DM_VK_MESH_EMU_MB", 256) << 18), want = 4u << 20;   // (words: 16 MiB to start)
        if (a->last_words > want) want = a->last_words;
        { uint32_t st = (uint32_t)VKA_ENV("DM_VK_MESH_ARENA_START_MB", 16) << 18; if (st > want) want = st; }   // (live: the size an arena starts at, before any batch asked for more)
        if (VKA_ENV("DM_VK_MESH_ARENA_HW", 1) && g_arena_hw > want) want = g_arena_hw;
        uint32_t rng = V.props.limits.maxStorageBufferRange / 4, byrng = rng && maxw > rng; if (byrng) maxw = rng;   // (bound whole as a storage buffer)
        if (maxw < want) want = maxw;
        if (a->buf && a->cp) bcap_after(a->cp[VKA_MEMU_CTL_ASKED], maxw, a->bcap ? a->bcap : 128);   // (the submission that used this arena last is done: its fence was reached)
        if (VKA_ENV("DM_VK_MESH_ARENA_COMPACT", 0) && VKA_ENV("DM_VK_MESH_ARENA_ROOM", 1)) {
            uint32_t asked = a->buf && a->cp ? a->cp[VKA_MEMU_CTL_ASKED] : 0, start = (uint32_t)VKA_ENV("DM_VK_MESH_ARENA_START_MB", 16) << 18, need = vkar_ask(&g_need, asked, now_ns());
            want = a->buf ? vkar_size(a->words, need, start, maxw) : vkar_target(need, start, maxw);
            if (a->buf && asked > a->words) {
                if (a->words >= maxw) VRED_ONCE("mesh draws through compute: a batch asked for %.1f MiB of arena, more than %u MiB (%s): some mesh workgroups were not drawn",
                                                asked / 262144.0, maxw >> 18, byrng ? "the device's maxStorageBufferRange" : "DM_VK_MESH_EMU_MB");
                else VLOG("mesh draws through compute: a batch asked for %.1f MiB of arena, it had %.1f: now %.1f MiB (at most %u MiB: %s)", asked / 262144.0, a->words / 262144.0, want / 262144.0, maxw >> 18,
                          byrng ? "the device's maxStorageBufferRange" : "DM_VK_MESH_EMU_MB");
            } else if (a->buf && want != a->words) { static _Atomic int nr; if (atomic_fetch_add(&nr, 1) < 24) VLOG("mesh draws through compute: arena %.0f -> %.0f MiB (the most asked for lately %.1f MiB, DM_VK_MESH_ARENA_ROOM)", a->words / 262144.0, want / 262144.0, need / 262144.0); }
            if (a->buf && want != a->words) arena_free(a);
            if (want > g_arena_hw) g_arena_hw = want;
        } else if (a->buf && a->cp && a->cp[VKA_MEMU_CTL_ASKED] > a->words && a->words < maxw) {   // the last submission asked for more: larger, up to the limit
            uint64_t asked = a->cp[VKA_MEMU_CTL_ASKED], w = a->words;
            if (VKA_ENV("DM_VK_MESH_ARENA_COMPACT", 0)) {
                uint64_t step = 2u << 20;
                w = (asked + step - 1) / step * step;
            } else {
                while (w < asked && w < maxw) w *= 2;
            }
            if (w > maxw) w = maxw;
            VLOG("mesh draws through compute: a batch asked for %.1f MiB of arena, it had %.1f: now %.1f MiB (at most %u MiB: %s)", asked / 262144.0, a->words / 262144.0, w / 262144.0, maxw >> 18,
                 byrng ? "the device's maxStorageBufferRange" : "DM_VK_MESH_EMU_MB");
            arena_free(a); want = (uint32_t)w; a->shrink_ns = 0; a->shrink_peak = 0;
            if ((uint32_t)w > g_arena_hw) g_arena_hw = (uint32_t)w;
        } else if (a->buf && a->cp && a->cp[VKA_MEMU_CTL_ASKED] > a->words) {
            a->shrink_ns = 0; a->shrink_peak = 0;
            VRED_ONCE("mesh draws through compute: a batch asked for %.1f MiB of arena, more than %u MiB (%s): some mesh workgroups were not drawn",
                      a->cp[VKA_MEMU_CTL_ASKED] / 262144.0, maxw >> 18, byrng ? "the device's maxStorageBufferRange" : "DM_VK_MESH_EMU_MB");
        } else if (a->buf) {
            want = a->words;
            // Shrink an oversized active arena back down in 8 MiB steps (with 4 MiB headroom) after a transient spike once peak demand stays <= half its size for DM_VK_MESH_ARENA_SHRINK_MS.
            int shrink_ms = VKA_ENV("DM_VK_MESH_ARENA_COMPACT", 0) ? VKA_ENV("DM_VK_MESH_ARENA_SHRINK_MS", 10000) : 0;
            uint32_t base = 4u << 20, step = 2u << 20, headroom = 1u << 20;
            if (shrink_ms > 0 && a->cp && a->words > base) {
                uint32_t asked = a->cp[VKA_MEMU_CTL_ASKED];
                if (asked > a->shrink_peak) a->shrink_peak = asked;
                uint64_t want_w = a->shrink_peak ? (uint64_t)a->shrink_peak + headroom : (uint64_t)base;
                uint32_t target = (uint32_t)(((want_w + step - 1) / step) * step);
                if (target < base) target = base;
                if (target > maxw) target = maxw;
                if ((uint64_t)a->shrink_peak * 2 <= a->words && target < a->words) {
                    uint64_t now = now_ns();
                    if (!a->shrink_ns) a->shrink_ns = now;
                    else if (now - a->shrink_ns >= (uint64_t)shrink_ms * 1000000ull) {
                        static _Atomic int nsh;
                        if (atomic_fetch_add(&nsh, 1) < 16)
                            VLOG("mesh draws through compute: arena shrunk %.1f -> %.1f MiB (peak %.1f MiB over %d ms)",
                                 a->words / 262144.0, target / 262144.0, a->shrink_peak / 262144.0, shrink_ms);
                        arena_free(a); want = target; a->last_words = target; a->shrink_ns = 0; a->shrink_peak = 0;
                    }
                } else { a->shrink_ns = 0; a->shrink_peak = 0; }
            }
        }
        if (!a->buf && !arena_make(a, want)) { VRED_ONCE("mesh draws through compute: no arena of %.0f MiB; the mesh draws are skipped", want / 262144.0); return 0; }
        a->used = 1; g_cur = k; g_cur_sh = 0; fresh = 1; a->bcap = vka_memu_batch_cap();
        vk.vkCmdFillBuffer(cb, a->ctl, 0, 64, 0);   // (outside a pass; the batch's barrier after it)
    }
    arena *a = &g_ar[g_cur]; *buf = g_cur_sh ? g_shb[g_sh.cur].buf : a->buf; *ctl = a->ctl; *cap = a->words;
    return fresh ? 2 : 1;
}
void vka_memu_retire(uint64_t fence) {
    uint64_t now = now_ns();
    if (g_cur >= 0) {
        arena *a = &g_ar[g_cur];
        a->fence = fence; a->used = 0; a->last_ns = now;
        if (g_cur_sh) { g_sh.b[g_sh.cur].fence = fence; g_sh_last_ns = now; }
        g_cur = -1;
    }
    if (g_sh.cur >= 0 && !vka_hung()) {   // the shared arena: outgrown ones, and the current one after its idle time or with the switch off again
        uint64_t done = vka_done(); int ims = VKA_ENV("DM_VK_MESH_ARENA_IDLE_MS", 0);
        share_reap(done);
        if (g_sh.b[g_sh.cur].fence <= done && (!VKA_ENV("DM_VK_MESH_ARENA_SHARE", 0) || (ims > 0 && now - g_sh_last_ns >= (uint64_t)ims * 1000000ull))) share_free(g_sh.cur);
    }
    int ms = VKA_ENV("DM_VK_MESH_ARENA_IDLE_MS", 0);
    if (ms <= 0 || vka_hung()) return;
    uint64_t done = vka_done();
    for (int i = 0; i < NARENA; i++) {
        arena *a = &g_ar[i];
        if (a->buf && !a->used && a->fence <= done && now - a->last_ns >= (uint64_t)ms * 1000000ull) {
            arena_free(a);
            a->last_words = 0; a->shrink_ns = 0; a->shrink_peak = 0;   // restart idle-freed arenas at 16 MiB instead of memorizing a transient spike
        }
    }
}

// ---------- The helper passes ----------
int vka_memu_helpers(VkPipeline *setup, VkPipeline *dist, VkPipelineLayout *layout) {
    static int state; static VkPipeline ps, pd; static VkPipelineLayout pl;
    if (!state) {
        state = -1;
        VkDescriptorSetLayoutBinding b[3]; for (uint32_t i = 0; i < 3; i++) b[i] = (VkDescriptorSetLayoutBinding){i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL};
        VkDescriptorSetLayoutCreateInfo li = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR, .bindingCount = 3, .pBindings = b};
        VkDescriptorSetLayout sl; VkPushConstantRange pr = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 16};
        if (!V.push_desc || vk.vkCreateDescriptorSetLayout(V.dev, &li, NULL, &sl)) { VRED("mesh draws through compute: no push descriptors for the helper passes; the mesh draws are skipped"); return 0; }
        VkPipelineLayoutCreateInfo pi = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = 1, .pSetLayouts = &sl, .pushConstantRangeCount = 1, .pPushConstantRanges = &pr};
        if (vk.vkCreatePipelineLayout(V.dev, &pi, NULL, &pl)) return 0;
        const uint32_t *code[2] = {SPV_MEMU_SETUP, SPV_MEMU_DIST}; size_t len[2] = {sizeof SPV_MEMU_SETUP, sizeof SPV_MEMU_DIST}; VkPipeline *out[2] = {&ps, &pd};
        for (int i = 0; i < 2; i++) {
            VkShaderModule m = make_module(code[i], len[i] / 4); if (!m) return 0;
            VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .layout = pl, .stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = m, .pName = "main"}};
            VkResult r = vk.vkCreateComputePipelines(V.dev, VK_NULL_HANDLE, 1, &ci, NULL, out[i]); vk.vkDestroyShaderModule(V.dev, m, NULL);
            if (r) { VRED("mesh draws through compute: helper pipeline %d: %d", i, r); return 0; }
        }
        state = 1;
    }
    if (state < 0) return 0;
    *setup = ps; *dist = pd; *layout = pl; return 1;
}
// DM_VK_MESH_STATS (read once; default 1): each batch's records' NTASK .. TOTAL (task workgroups, payload and counts words, mesh workgroups) copied on the GPU, after
// the batch, into a host-visible ring (vka_memu_stats_copy); the periodic line sums the slots of frames 8 or more back (done by then) as workgroups a frame and a
// task / mesh draw. With DM_VK_GPUPROF's step times it says whether a step is bound by a few long workgroups or by many (build 411, 2026-11-26)
// A draw whose mesh workgroups were cut to the arena's room (WANT over TOTAL: memu_common.glsl place) is named: reports show batches asking for a hair over whatever the arena
// holds, or ten times it (320.1 MiB at 32: ten draws cut to all of it), which is one draw with a count out of all proportion, not many draws (2.0.803)
enum { MS_SLOTS = 8192, MS_WORDS = VKA_MEMU_R_WANT - VKA_MEMU_R_NTASK + 1, MS_BYTES = MS_WORDS * 4 };
static struct { int on; VkBuffer buf; VkDeviceMemory mem; volatile uint32_t *p; uint32_t head, tail; uint64_t frame[MS_SLOTS], ts[MS_SLOTS], ms[MS_SLOTS]; uint32_t per[MS_SLOTS]; uint8_t task[MS_SLOTS];
                uint64_t twg, mwg, tdraw, mdraw, frames0, f0; uint32_t tmax, mmax; } MS = {-1};
static int ms_make(void) {
    VkBufferCreateInfo ci = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = (VkDeviceSize)MS_SLOTS * MS_BYTES, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    if (vk.vkCreateBuffer(V.dev, &ci, NULL, &MS.buf)) { MS.buf = VK_NULL_HANDLE; return 0; }
    VkMemoryRequirements mr; vk.vkGetBufferMemoryRequirements(V.dev, MS.buf, &mr);
    uint32_t t = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = t}; void *p = NULL;
    if (t == UINT32_MAX || vk.vkAllocateMemory(V.dev, &ai, NULL, &MS.mem) || vk.vkBindBufferMemory(V.dev, MS.buf, MS.mem, 0) || vk.vkMapMemory(V.dev, MS.mem, 0, VK_WHOLE_SIZE, 0, &p)) {
        if (MS.mem) vk.vkFreeMemory(V.dev, MS.mem, NULL); vk.vkDestroyBuffer(V.dev, MS.buf, NULL); MS.buf = VK_NULL_HANDLE; MS.mem = VK_NULL_HANDLE; return 0; }
    MS.p = p; return 1;
}
void vka_memu_stats_copy(VkCommandBuffer cb, VkBuffer rec, VkDeviceSize off, int n, const uint8_t *task, const uint64_t (*key)[2], const uint32_t *per) {   // after the batch's last barrier, outside a pass
    if (MS.on < 0) MS.on = VKA_ENV("DM_VK_MESH_STATS", 1) && ms_make();
    if (!MS.on || !cb) return;
    uint64_t f = vka_frame();
    for (int i = 0; i < n; i++) {
        if (MS.head - MS.tail >= MS_SLOTS) return;   // (full: the reader is behind; these go uncounted)
        uint32_t k = MS.head % MS_SLOTS;
        VkBufferCopy c = {off + ((VkDeviceSize)i * VKA_MEMU_REC_WORDS + VKA_MEMU_R_NTASK) * 4, (VkDeviceSize)k * MS_BYTES, MS_BYTES};
        vk.vkCmdCopyBuffer(cb, rec, MS.buf, 1, &c);
        MS.frame[k] = f; MS.task[k] = task[i]; MS.ts[k] = key[i][0]; MS.ms[k] = key[i][1]; MS.per[k] = per[i]; MS.head++;
    }
}
static void ms_take(void) {   // the slots of frames 8 or more back
    uint64_t f = vka_frame();
    while (MS.tail != MS.head && MS.frame[MS.tail % MS_SLOTS] + 8 <= f) {
        uint32_t k = MS.tail % MS_SLOTS; const volatile uint32_t *w = MS.p + (size_t)k * MS_WORDS;
        uint32_t nt = w[0], tot = w[3], want = w[VKA_MEMU_R_WANT - VKA_MEMU_R_NTASK];
        if (want > tot && MS.ms[k]) { static int ncut; if (ncut < 24) { ncut++;
            VLOG("mesh draws through compute: frame %llu, a draw's mesh workgroups cut to the arena: %u asked for (%.1f MiB), %u drawn, from %u task workgroups; task %016llx mesh %016llx",
                 (unsigned long long)MS.frame[k], want, (double)want * MS.per[k] / 262144.0, tot, nt, (unsigned long long)MS.ts[k], (unsigned long long)MS.ms[k]); } }
        if (MS.task[k]) { MS.twg += nt; MS.tdraw++; if (nt > MS.tmax) MS.tmax = nt; }
        MS.mwg += tot; MS.mdraw++; if (tot > MS.mmax) MS.mmax = tot;
        MS.tail++;
    }
}
void vka_memu_stats(char *b, size_t n) {
    static uint64_t b0, d0, s0, k0, c0, x0, r0, o0;
    uint64_t nb = vka_memu_n_batches - b0, nd = vka_memu_n_draws - d0, ns = vka_memu_n_splits - s0, nk = vka_memu_n_skip - k0, nc = vka_memu_n_cross - c0, nx = vka_memu_n_dropped - x0;
    uint64_t nr = vka_memu_n_nbar - r0, no = vka_memu_n_output_bar - o0;
    b0 = vka_memu_n_batches; d0 = vka_memu_n_draws; s0 = vka_memu_n_splits; k0 = vka_memu_n_skip; c0 = vka_memu_n_cross; x0 = vka_memu_n_dropped; r0 = vka_memu_n_nbar;
    o0 = vka_memu_n_output_bar;
    if (!nb && !nd) { if (n) b[0] = 0; return; }
    snprintf(b, n, "mesh draws through compute: %llu draws in %llu batches (%.1f a batch), %llu render passes split for one, %llu not prepared; %llu draws prepared past a game barrier "
             "(DM_VK_MESH_EMU_BAR), %llu of them dropped at a barrier that ended the pass; %llu compute barriers besides one full barrier a batch; %llu batches with output-buffer barriers",
             (unsigned long long)nd, (unsigned long long)nb, nb ? (double)nd / (double)nb : 0.0, (unsigned long long)ns, (unsigned long long)nk,
             (unsigned long long)nc, (unsigned long long)nx, (unsigned long long)nr, (unsigned long long)no);
    if (MS.on > 0) {
        ms_take();
        uint64_t f = vka_frame(), fr = f > MS.f0 ? f - MS.f0 : 1;
        size_t l = strlen(b);
        if (MS.mdraw && l + 1 < n)
            snprintf(b + l, n - l, "; their workgroups (DM_VK_MESH_STATS): task %.0f a frame in %.1f task draws (%.1f a draw, at most %u), mesh %.0f a frame in %.1f draws (%.1f a draw, at most %u)",
                     (double)MS.twg / fr, (double)MS.tdraw / fr, MS.tdraw ? (double)MS.twg / MS.tdraw : 0.0, MS.tmax, (double)MS.mwg / fr, (double)MS.mdraw / fr,
                     (double)MS.mwg / MS.mdraw, MS.mmax);
        MS.twg = MS.mwg = MS.tdraw = MS.mdraw = 0; MS.tmax = MS.mmax = 0; MS.f0 = f;
    }
}
#endif
