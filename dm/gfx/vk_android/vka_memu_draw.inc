// SPDX-FileCopyrightText: Copyright 2026 Hokkaido contributors (the compute mesh emulation: pavelgajdo/Hokkaido #569)
// SPDX-FileCopyrightText: Copyright 2026 Banana Native (this port)
// SPDX-License-Identifier: GPL-3.0-or-later
//
// Included by vka_draw.c (its bindings and descriptor writes): the compute work of NVN2 task and mesh draws drawn through compute (docs/reference/rendering.md "Mesh draws
// through compute"; vka_memu.c, vka_memu_spv.c). vka_exec.c's look-ahead (memu_scan) finds, when a render pass is about to open, every mesh draw from there to the next
// record that could change what they read or the pass's targets (a dispatch, copy, fill, inline update, barrier, render target change, wait, render condition), and walks
// those records three times with the replay state as it will be at each draw (vka_state_op on a copy):
//   1 (MEMU_ADD) each draw's shaders, compute pipelines and record (its count and first workgroup: the direct draw's, or its indirect record copied on the GPU);
//     then the setup pass: payload and count space for task draws, the mesh output and the dispatch / draw arguments of draws without a task;
//   2 (MEMU_TASK) each task draw's task workgroups (vkCmdDispatchIndirect); then the distribution pass: each task draw's offsets and mesh output;
//   3 (MEMU_MESH) each draw's mesh workgroups;
// with one barrier between the steps (memu_bar), so the pass's whole mesh work costs five barriers (three without a task draw) and no render pass break; Hokkaido ended the pass for each draw. The draws
// then find their record (vka_memu_cur) and draw the arena with the mesh shader's vertex shader: vkCmdDrawIndexedIndirect (indexed triangles) or vkCmdDrawIndirect.
// A mesh draw met inside an open pass that the look-ahead did not reach ends the pass and has the look-ahead run from it (counted: "render passes split"). GPL-3.0-or-later.
// A draw's entry is the next one of its record in walk order, not the first one of its record (vka_memu_order.h: one look-ahead can meet a record more than once)
// The look-ahead also crosses game barriers (DM_VK_MESH_EMU_BAR, vka_exec.c memu_walk): each entry keeps how many it crossed before its draw (bar); the replay counts
// the barriers it meets (vka_memu_bar_met) and drops the entries past one it did not take inside the pass, which a new look-ahead from there then makes again
#include "vka_memu_order.h"
#include "vka_memu_sync.h"
#include "vka_memu_record.h"
enum { MEMU_MAX = VKA_MEMU_ORDER_MAX };
typedef struct { int ok, rec, indexed, points, task, mesh; vka_shader *vs, *ts, *ms, *tcs, *mcs; vka_layout tl, ml; VkPipeline tp, mp; } memu_ent;
// writes: an entry before any game barrier whose task or mesh shader writes memory (no draw past a barrier joins the batch then: its indirect count is copied before
// that writer runs). guard (DM_VK_MEMU_PRODUCERS), setup, dist: the helper passes recorded; missing / pending: task records whose dispatch was not recorded
static struct { int live, nok, ntask, bars, private_output, writes, guard, setup, dist, pending; uint8_t missing[MEMU_MAX]; vka_memu_order o; memu_ent e[MEMU_MAX]; uint16_t bar[MEMU_MAX]; vka_span rec; VkBuffer arena, ctl; uint32_t cap; int fresh; p_set_rt rt; int has_rt; } MB;
static memu_ent *g_memu_cur;
uint64_t vka_memu_n_cross, vka_memu_n_dropped, vka_memu_n_nbar;   // entries made past a game barrier, entries dropped at a barrier not taken in the pass, the batches' own barriers
uint64_t vka_memu_n_output_bar;   // batches with an output-buffer exit barrier
void vka_memu_set_rt(const p_set_rt *rt, int has_rt) { MB.has_rt = has_rt && rt; if (MB.has_rt) MB.rt = *rt; }
// A task or mesh shader whose compute may run before draws that came before a game barrier in the pass:
//   2: writes no memory and samples no texture/image (fast path; 378 of OoT's 495 mesh shaders)
//   1: writes no memory and binds only read-only direct textures (safe to hoist if none alias the pass's targets: DM_VK_MESH_EMU_HOIST_TEX)
//   0: writes memory or reads the texture pool / storage images / unknown bindings (cannot hoist past a barrier)
static int memu_hoist_cls(const vka_shader *s, int *why_kind, unsigned *why_flags) {
    if (!s || !s->e || !s->b) return 2;
    int cls = 2;
    for (unsigned i = 0; i < s->e->bind_count; i++) switch (s->b[i].kind) {
        case DMSH_VK_KIND_SBUF: case DMSH_VK_KIND_SBUF_UBO: if (s->b[i].flags & DMSH_VK_BF_RW) { if (why_kind) *why_kind = s->b[i].kind; if (why_flags) *why_flags = s->b[i].flags; return 0; } break;
        case DMSH_VK_KIND_TEX: case DMSH_VK_KIND_TBUF: case DMSH_VK_KIND_TEX_UBO: case DMSH_VK_KIND_TEX_C2A: cls = 1; break;
        case DMSH_VK_KIND_IMG: case DMSH_VK_KIND_TEX_POOL: case DMSH_VK_KIND_GMEM_LOG: case DMSH_VK_KIND_UNKNOWN:
            if (why_kind) *why_kind = s->b[i].kind; if (why_flags) *why_flags = s->b[i].flags;
            return 0;
        default: break;
    }
    return cls;
}
static int memu_hoist_tex_ok(const vka_dstate *d, int st, const vka_shader *s) {
    if (!s || !s->e || !s->b) return 1;
    vka_res *r = g_wk.r[5]; int pool = 0; char why[8];
    int n = vka_walk(&d->b, st, s->e, s->b, s->lib->h->ssbo_align, V.sb_align, rd_cb, NULL, r, 512, &pool, why, sizeof why);
    if (n < 0 || pool) return 0;
    for (int i = 0; i < n; i++)
        if ((r[i].what == VKA_R_TEX || r[i].what == VKA_R_TBUF) && r[i].tid && vka_tex_id_overlaps_rt(r[i].tid, &MB.rt, MB.has_rt)) return 0;
    return 1;
}
// A game barrier the replay met (vka_exec.c); kept: taken inside the open pass (vka_rp_game_barrier). One not taken there ended the pass with a full barrier, or came
// with no pass open: the entries the look-ahead made past it would have run before the work it orders, so they go (the next mesh draw looks ahead again from there)
// The entries past the barriers met so far go (each record's earlier entries stay): a barrier not taken in the pass, or a graphics draw that writes memory before the
// next one (vka_draw.c), whose barrier then ends the pass but a texture upload can reopen it without the writer (Asterwake c5e676e5)
static void memu_drop_after_barrier(void) {
    vka_memu_n_dropped += (uint64_t)vka_memu_order_cut(&MB.o, MB.bar, MB.bars);
}
void vka_memu_bar_met(int kept) {
    if (kept) { if (MB.bars < 65535) MB.bars++; return; }
    memu_drop_after_barrier();
}
// A task or mesh shader that writes memory: a storage buffer bound read-write, an image, the guest memory log, a binding of unknown kind
static int memu_writeless(const vka_shader *s) {
    if (!s || !s->e || !s->b) return 1;
    for (unsigned i = 0; i < s->e->bind_count; i++) switch (s->b[i].kind) {
        case DMSH_VK_KIND_SBUF: case DMSH_VK_KIND_SBUF_UBO: if (s->b[i].flags & DMSH_VK_BF_RW) return 0; break;
        case DMSH_VK_KIND_IMG: case DMSH_VK_KIND_IMG_UBO: case DMSH_VK_KIND_GMEM_LOG: case DMSH_VK_KIND_UNKNOWN: return 0;
        default: break;
    }
    return 1;
}
// The record being replayed: its entry (the next of its record from the batch's cursor, taken), NULL when the batch has none left for it
void vka_memu_cur(const uint8_t *p) { int i = vka_memu_order_take(&MB.o, p); g_memu_cur = i < 0 ? NULL : &MB.e[i]; }
int vka_memu_on(void) { return V.memu; }
int vka_memu_has(const uint8_t *p) { return vka_memu_order_find(&MB.o, p) >= 0; }   // the batch still has an entry for a meeting of record p
static memu_ent *memu_find(void) { return g_memu_cur; }   // the entry of the draw being replayed (vka_memu_cur), NULL none
static void memu_write(uint32_t binding, VkBuffer b, VkDeviceSize off, VkDeviceSize range) {
    if (g_w.n == 512) return;
    uint32_t k = g_w.n++;
    g_w.bi[k] = (VkDescriptorBufferInfo){b, off, range};
    g_w.w[k] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = binding, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &g_w.bi[k]};
}
static void memu_bind_arena(void) { memu_write(VKA_MEMU_ARENA_BINDING, MB.arena, 0, VK_WHOLE_SIZE); }
// A compute form's dispatch: its stage's bindings walked with the replay state of its draw, the arena and the records, its record's index, its indirect arguments
static int memu_dispatch(const vka_dstate *d, int st, vka_shader *cs, const vka_layout *lay, VkPipeline p, int idx, uint32_t argw) {
    vka_res *r = g_wk.r[5]; int pool = 0; char why[200];
    int n = vka_walk(&d->b, st, cs->e, cs->b, cs->lib->h->ssbo_align, V.sb_align, rd_cb, NULL, r, 512, &pool, why, sizeof why);
    if (n < 0) { static _Atomic int k; if (atomic_fetch_add(&k, 1) < 8) VRED("%s shader through compute %016llx: %s; skipped", st == 6 ? "task" : "mesh", (unsigned long long)cs->key, why); return MEMU_WALK_FAILED; }
    for (int i = 0; i < n; i++) if ((r[i].what == VKA_R_TEX || r[i].what == VKA_R_IMG) && r[i].tid && (vka_tex_id_pending_rec(r[i].tid, r[i].dim) || (r[i].what == VKA_R_IMG && vka_tex_id_storage_pending(r[i].tid)))) {
        vka_tex_id_view(r[i].tid, g_cb, r[i].dim, wbf_view_of_binding(r[i].what == VKA_R_IMG, r[i].flags, DMSH_VK_BF_RW), NULL);   // (images first used: made now, outside the pass)
        MB.private_output = 0;   // a texture upload or storage upgrade ran in this batch: keep full exit visibility
    }
    g_w.n = 0;
    if (!stage_writes(d, st, cs, r, n, pool, NULL)) return MEMU_BIND_FAILED;
    memu_write(VKA_MEMU_ARENA_BINDING, MB.arena, 0, VK_WHOLE_SIZE);
    memu_write(VKA_MEMU_REC_BINDING, MB.rec.buf, MB.rec.off, (VkDeviceSize)MEMU_MAX * VKA_MEMU_REC_WORDS * 4);
    if (!sets_push(lay, VK_PIPELINE_BIND_POINT_COMPUTE, pool)) return MEMU_SETS_FAILED;
    uint32_t pc[4] = {(uint32_t)idx, 0, 0, 0};
    vk.vkCmdPushConstants(g_cb, lay->layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, VKA_MEMU_PUSH_BYTES, pc);
    vk.vkCmdBindPipeline(g_cb, VK_PIPELINE_BIND_POINT_COMPUTE, p);
    vk.vkCmdDispatchIndirect(g_cb, MB.rec.buf, MB.rec.off + ((VkDeviceSize)idx * VKA_MEMU_REC_WORDS + argw) * 4);
    return MEMU_RECORDED;
}
// DM_VK_GPUPROF_SPLIT (Alpine, build 417): each task and mesh dispatch of a profiled frame its own step, after a compute-to-compute barrier, noted by its task or mesh
// shader's key, so the "by compute shader" line says which draws a batch's task and mesh steps spend their time on (OoT in Zora's Domain: 7-16 ms of task steps a
// frame in about 9 batches, 1-2 task draws each). Only profiled frames: the barrier serializes the batch's dispatches
static void memu_split_step(const vka_shader *s, const vka_shader *cs, int site) {
    if (!vka_gp_active || !vka_gp_split() || !s) return;
    vka_gp_note('c', s->key, cs ? cs->key : 0, 0);
    VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT};
    vk.vkCmdPipelineBarrier(g_cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    vka_gp_mark(g_cb, __FILE_NAME__, site);
}
// A helper pass over the batch's records (setup: one invocation each; distribution: one workgroup each)
static int memu_helper(int dist) {
    VkPipeline ps, pd; VkPipelineLayout pl; if (!vka_memu_helpers(&ps, &pd, &pl)) return 0;
    VkDescriptorBufferInfo bi[3] = {{MB.rec.buf, MB.rec.off, (VkDeviceSize)MEMU_MAX * VKA_MEMU_REC_WORDS * 4}, {MB.ctl, 0, 64}, {MB.arena, 0, VK_WHOLE_SIZE}};
    VkWriteDescriptorSet w[3];
    for (uint32_t i = 0; i < 3; i++) w[i] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = i, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi[i]};
    vk.vkCmdBindPipeline(g_cb, VK_PIPELINE_BIND_POINT_COMPUTE, dist ? pd : ps);
    vk.vkCmdPushDescriptorSetKHR(g_cb, VK_PIPELINE_BIND_POINT_COMPUTE, pl, 0, 3, w);
    g_pd[1].n = 0;   // (another layout's push: the replay's last compute push is forgotten)
    // memu_dist.comp reads record pc.first + its workgroup: a task record whose dispatch was not recorded is left out of the distribution (its counts are stale)
    for (int first = 0; first < MB.o.n;) {
        int n = dist && MB.guard && MB.pending ? memu_dist_range(MB.missing, MB.o.n, &first) : MB.o.n;
        if (!n) break;
        uint32_t pc[4] = {(uint32_t)first, (uint32_t)n, MB.cap, 0};
        vk.vkCmdPushConstants(g_cb, pl, VK_SHADER_STAGE_COMPUTE_BIT, 0, 16, pc);
        vk.vkCmdDispatch(g_cb, dist ? (uint32_t)n : ((uint32_t)n + 63) / 64, 1, 1);
        first += n;
    }
    return 1;
}
// The barriers between a batch's steps order only its own compute work (the setup, task, distribution and mesh dispatches write the records and the arena; the next step
// reads them, as shader reads and as dispatch arguments), so they are compute to compute and indirect; the last one hands the mesh output to the draws (index and vertex
// reads, the draw arguments) and the mesh shaders' own storage writes to whatever comes after: from compute (and the transfers of images first used in the batch) to
// everything. The first one stays a full barrier: it orders the work before the batch (the arena's control words cleared, the indirect records copied, the
// dispatches before). A full barrier there made the four a batch had flush and invalidate the colour and depth caches too (Turnip: the CCU), work that has none.
// A batch without a task draw has no distribution step (its setup places every mesh output), so its mesh dispatches follow the setup's barrier: two barriers and a
// dispatch fewer
static void memu_bar(int last, int site) {   // site: the caller's line, so DM_VK_GPUPROF times each step of a batch apart (setup, tasks, distribution, meshes)
    VkAccessFlags writes = VK_ACCESS_SHADER_WRITE_BIT | (last ? VK_ACCESS_TRANSFER_WRITE_BIT : 0);
    VkPipelineStageFlags src = VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | (last ? VK_PIPELINE_STAGE_TRANSFER_BIT : 0);
    VkPipelineStageFlags dst = last ? VK_PIPELINE_STAGE_ALL_COMMANDS_BIT : VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT;
    if (last && MB.private_output) {
        // Keep the execution dependency for later writes to buffers read by the batch.
        // Only the record and arena need immediate visibility. The next batch's
        // entry barrier and the submission's host barrier cover the arena controls.
        const VkBufferMemoryBarrier outputs[] = {
            {VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, .srcAccessMask = writes, .dstAccessMask = VK_ACCESS_INDIRECT_COMMAND_READ_BIT,
             .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
             .buffer = MB.rec.buf, .offset = MB.rec.off, .size = (VkDeviceSize)MB.o.n * VKA_MEMU_REC_WORDS * 4},
            {VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, .srcAccessMask = writes, .dstAccessMask = VK_ACCESS_INDEX_READ_BIT | VK_ACCESS_SHADER_READ_BIT,
             .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
             .buffer = MB.arena, .offset = 0, .size = VK_WHOLE_SIZE},
            {VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER, .srcAccessMask = writes, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT,
             .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED,
             .buffer = MB.ctl, .offset = 0, .size = 64},
        };
        vk.vkCmdPipelineBarrier(g_cb, src, dst, 0, 0, NULL, 3, outputs, 0, NULL);
        vka_memu_n_output_bar++;
    } else {
        VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = writes,
                              .dstAccessMask = last ? VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT : VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT};
        vk.vkCmdPipelineBarrier(g_cb, src, dst, 0, 1, &mb, 0, NULL, 0, NULL);
    }
    vka_memu_n_nbar++;
    if (vka_gp_active) vka_gp_mark(g_cb, __FILE_NAME__, site);   // (DM_VK_GPUPROF: a step ends here, named by the step it ends)
}
// Each batch hands out the arena from its start (DM_VK_MESH_EMU_RESET=1, live; default 1): the counter (control word 0) is cleared before the batch's first full barrier.
// The arena then holds one batch's mesh output, not every batch of the submission. A batch's output is read only by its own draws, which come before the next batch:
// a batch is made when a pass is about to open (or after the pass a split ended), so the next batch's first barrier, every stage to every stage, orders all of them
// before its compute writes the arena again, and the clear before it is ordered after the last batch's compute by that batch's last barrier (to every stage).
// The most asked (control word 1) is still kept over the whole submission, so the arena grows to the largest batch. 0 hands out across the submission, as before
static void memu_restart(void) {
    if (MB.fresh || !VKA_ENV("DM_VK_MESH_EMU_RESET", 1)) return;   // (a fresh arena's control words were cleared when it was taken)
    vk.vkCmdFillBuffer(g_cb, MB.ctl, (VkDeviceSize)VKA_MEMU_CTL_COUNTER * 4, 4, 0);
}
enum { MEMU_BEGIN, MEMU_ADD, MEMU_SETUP, MEMU_TASK, MEMU_DIST, MEMU_MESH, MEMU_END };
// Phase MEMU_ADD returns 0 when the look-ahead stops before this draw (bars: the game barriers the look-ahead crossed before it; its shaders are not hoistable), else 1
int vka_memu_batch(int phase, const vka_dstate *d, const p_draw *dw, const uint8_t *p, int idx, int bars) {
    if (phase == MEMU_BEGIN) { vka_memu_order_reset(&MB.o); MB.live = 0; MB.nok = 0; MB.ntask = 0; MB.bars = 0; MB.writes = 0; MB.private_output = 0; MB.fresh = 0; g_memu_cur = NULL; return 1; }
    if (phase == MEMU_ADD) {
        if (MB.o.n == MEMU_MAX || !g_cb) return 1;
        vka_shader *ts = NULL, *ms = NULL; unsigned bad = 0;
        const prog_t *mp = d->bst[7];   // (as draw_body: the fragment stage's program when it has a mesh shader)
        { vka_shader *m = NULL; unsigned b2 = 0; if (d->bst[1] && d->bst[1] != mp && resolve(d->bst[1], 7, &m, &b2) && (m || (b2 & 1u << 7))) mp = d->bst[1]; }
        int res = resolve(mp, 6, &ts, &bad) && resolve(mp, 7, &ms, &bad) && !bad && ms;
        // Indirect counts are copied when an entry is made, before any task or mesh dispatch of the batch: a draw past a game barrier after an entry whose shaders
        // write memory (Ocarina's foliage prepass writes the count its colour pass draws) would read the count from before that write (Asterwake c5e676e5)
        if (bars > 0 && MB.writes) return 0;
        int writes = !bars && res && (!memu_writeless(ts) || !memu_writeless(ms));
        if (bars > 0) {
            int tk = -1, mk = -1; unsigned tf = 0, mf = 0;
            int tc = res ? memu_hoist_cls(ts, &tk, &tf) : 0, mc = res ? memu_hoist_cls(ms, &mk, &mf) : 0;
            int ok = res && tc > 0 && mc > 0;
            if (ok && (tc == 1 || mc == 1)) {
                ok = VKA_ENV("DM_VK_MESH_EMU_HOIST_TEX", 1) && (tc == 2 || memu_hoist_tex_ok(d, 6, ts)) && (mc == 2 || memu_hoist_tex_ok(d, 7, ms));
            }
            if (!ok) {
                static _Atomic int nhl;
                if (atomic_fetch_add(&nhl, 1) < 4)
                    VLOG("mesh hoist stopped past barrier: ts=%016llx(cls=%d k=%d f=%#x) ms=%016llx(cls=%d k=%d f=%#x) res=%d",
                         (unsigned long long)(ts ? ts->key : 0), tc, tk, tf, (unsigned long long)(ms ? ms->key : 0), mc, mk, mf, res);
                return 0;
            }
        }
        if (MB.live < 0) return 1;
        int ei = vka_memu_order_add(&MB.o, p); if (ei < 0) return 1;
        memu_ent *E = &MB.e[ei]; memset(E, 0, sizeof *E); E->rec = ei; MB.missing[ei] = 0;
        MB.bar[ei] = (uint16_t)(bars < 65535 ? bars : 65535); if (bars > 0) vka_memu_n_cross++;
        if (MB.live > 0) memset(MB.rec.ptr + (size_t)E->rec * VKA_MEMU_REC_WORDS * 4, 0, VKA_MEMU_REC_WORDS * 4);
        if (!res) return 1;
        // A draw draw_body leaves out keeps its entry, not ok, so no dispatch runs for it and the later walks' indices still meet each draw's own entry (they count every
        // mesh draw the walk meets: an entry left out, build 446-447, gave each later draw the next one's, its compute walked with another draw's bindings, and a GPU hang):
        // DM_VK_MESH_SKIP (build 446), lower vegetation detail (DM_VK_VEGETATION=0, build 448; before, its dispatches ran) and unseen passes (DM_VK_MESH_UNSEEN, 449).
        // Defer arena / scratch / barrier setup until at least one draw in the batch is actually drawn so all-skipped batches cost zero GPU commands or barriers.
        if (vka_mesh_skipped(ms->key)) return 1;
        { vka_shader *vs[VKA_NSTAGE] = {0}; unsigned b3 = 0; vs[6] = ts; vs[7] = ms;
          if (d->bst[1] && resolve(d->bst[1], 1, &vs[1], &b3) && !b3 && (vegetation_cut(d, vs) || unseen_cut(d, vs))) return 1; }
        vka_memu_sh *mi = vka_memu_of(ms), *ti = ts ? vka_memu_of(ts) : NULL;
        if (!mi || (ts && !ti)) return 1;
        E->ts = ts; E->ms = ms; E->vs = vka_memu_vs_of(ms); E->mcs = vka_memu_cs_of(ms, !vka_depth_zero()); E->tcs = ts ? vka_memu_cs_of(ts, 0) : NULL;
        if (!E->vs || !E->mcs || (ts && !E->tcs)) return 1;
        vka_shader *c5[VKA_NSTAGE] = {0};
        c5[5] = E->mcs; if (!vka_layout_of(c5, 1, &E->ml) || !(E->mp = vka_cs_pipeline(E->mcs, &E->ml))) return 1;
        if (ts) { c5[5] = E->tcs; if (!vka_layout_of(c5, 1, &E->tl) || !(E->tp = vka_cs_pipeline(E->tcs, &E->tl))) return 1; }
        if (!MB.live) {
            MB.live = -1;
            int sa = V.sb_align > 64 ? (int)V.sb_align : 64;
            if (!vka_scratch((VkDeviceSize)MEMU_MAX * VKA_MEMU_REC_WORDS * 4, (VkDeviceSize)sa, &MB.rec)) return 1;
            int got = vka_memu_arena(g_cb, &MB.arena, &MB.ctl, &MB.cap); if (!got) return 1;
            MB.fresh = got == 2;   // (the submission's first batch: its control words were just cleared)
            vka_disp_settle(g_cb);   // (the dispatches before write what the batch reads: indirect records, buffers)
            MB.private_output = VKA_ENV("DM_VK_MESH_EMU_SYNC", 1) != 0;
            MB.guard = VKA_ENV("DM_VK_MEMU_PRODUCERS", 1) != 0; MB.setup = MB.dist = MB.pending = 0;
            memset(MB.rec.ptr, 0, (size_t)(ei + 1) * VKA_MEMU_REC_WORDS * 4);
            MB.live = 1;
        }
        uint32_t *r = (uint32_t *)(MB.rec.ptr + (size_t)E->rec * VKA_MEMU_REC_WORDS * 4);
        vka_memu_rec_mesh(&mi->L, r);
        r[VKA_MEMU_R_FLAGS] |= ts ? VKA_MEMU_F_TASK : 0; r[VKA_MEMU_R_WT] = ts ? ti->L.payload_words : 0;
        r[VKA_MEMU_R_MAXG] = V.cs_groups < 65535 ? V.cs_groups : 65535;
        if (dw->ind) {   // {count, first}, as the GPU holds it now
            VkBuffer b; VkDeviceSize o;
            if (!vka_addr(dw->ind, 8, &b, &o, NULL) || (o & 3)) { static _Atomic int k; if (atomic_fetch_add(&k, 1) < 4) VRED("indirect mesh draw record at %#llx not in placed guest RAM: skipped", (unsigned long long)dw->ind); return 1; }
            VkBufferCopy c = {o, MB.rec.off + ((VkDeviceSize)E->rec * VKA_MEMU_REC_WORDS + VKA_MEMU_R_COUNT) * 4, 8}; vk.vkCmdCopyBuffer(g_cb, b, MB.rec.buf, 1, &c);
        } else { r[VKA_MEMU_R_COUNT] = dw->count > 0 ? (uint32_t)dw->count : 0; r[VKA_MEMU_R_FIRST] = dw->first > 0 ? (uint32_t)dw->first : 0; }
        if (MB.private_output)
            MB.private_output = vka_memu_private_output(ms->e, ms->b) && (!ts || vka_memu_private_output(ts->e, ts->b));
        MB.writes |= writes;
        E->indexed = mi->L.indexed; E->points = mi->L.points; E->ok = 1; MB.nok++; MB.ntask += ts != NULL;
        if (ts) { MB.missing[ei] = 1; MB.pending++; }
        return 1;
    }
    if (MB.live <= 0 || !MB.nok) return 1;
    switch (phase) {
    case MEMU_SETUP: memu_restart();
        if (VKA_ENV("DM_VK_RP_BAR_NARROW", 1) && !vka_nan_on()) {
            VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT | VK_ACCESS_SHADER_WRITE_BIT,
                .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_UNIFORM_READ_BIT | VK_ACCESS_INDIRECT_COMMAND_READ_BIT};
            vk.vkCmdPipelineBarrier(g_cb, VK_PIPELINE_STAGE_TRANSFER_BIT | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                                    VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT | VK_PIPELINE_STAGE_DRAW_INDIRECT_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
            if (vka_gp_active) vka_gp_mark(g_cb, __FILE_NAME__, __LINE__);
        } else vka_barrier(g_cb);
        MB.setup = memu_helper(0); memu_bar(0, __LINE__); break;   // (the profile's site of the setup step)
    // DM_VK_MEMU_PRODUCERS (default 1; Asterwake c5e676e5): a step runs only when what it reads was recorded (the setup, the draw's task dispatch, the distribution),
    // and the draw site skips a draw whose mesh dispatch was not recorded, instead of drawing what the arena held from before
    case MEMU_TASK: if (idx < MB.o.n && MB.e[idx].ok && MB.e[idx].tcs && (!MB.guard || MB.setup)) {
                        memu_ent *e = &MB.e[idx];
                        e->task = memu_dispatch(d, 6, e->tcs, &e->tl, e->tp, idx, VKA_MEMU_R_TASK_X); memu_split_step(e->ts, e->tcs, 1);
                        if (e->task == MEMU_RECORDED && MB.missing[idx]) { MB.missing[idx] = 0; MB.pending--; }
                    } break;
    case MEMU_DIST: if (MB.ntask && (!MB.guard || MB.setup)) { memu_bar(0, __LINE__); MB.dist = memu_helper(1);   // (the task dispatches' step)
                                    memu_bar(0, __LINE__); } break;                 // (the distribution step)
    case MEMU_MESH: if (idx < MB.o.n && MB.e[idx].ok && (!MB.guard || memu_produced(MB.setup, MB.e[idx].task, MB.dist, !!MB.e[idx].ts))) {
                        MB.e[idx].mesh = memu_dispatch(d, 7, MB.e[idx].mcs, &MB.e[idx].ml, MB.e[idx].mp, idx, VKA_MEMU_R_MESH_X); memu_split_step(MB.e[idx].ms, MB.e[idx].mcs, 2);
                    } break;
    case MEMU_END: memu_bar(1, __LINE__);   /* (the mesh dispatches' step) */
        { uint8_t tk[MEMU_MAX]; uint64_t key[MEMU_MAX][2]; uint32_t per[MEMU_MAX];
          for (int i = 0; i < MB.o.n && i < MEMU_MAX; i++) {
              const memu_ent *e = &MB.e[i]; int ok = e->ok; vka_memu_sh *mi = ok ? vka_memu_of(e->ms) : NULL; uint32_t q[VKA_MEMU_REC_WORDS] = {0}; if (mi) vka_memu_rec_mesh(&mi->L, q);
              tk[i] = ok && e->tcs; key[i][0] = ok && e->ts ? e->ts->key : 0; key[i][1] = ok && e->ms ? e->ms->key : 0;
              per[i] = q[VKA_MEMU_R_VSTRIDE] + (q[VKA_MEMU_R_FLAGS] & VKA_MEMU_F_INTERLEAVED ? 0 : q[VKA_MEMU_R_PSTRIDE]);
          }
          vka_memu_stats_copy(g_cb, MB.rec.buf, MB.rec.off, MB.o.n, tk, key, per); }
        vka_memu_n_batches++; vka_memu_n_draws += (uint64_t)MB.o.n; break;
    }
    return 1;
}
