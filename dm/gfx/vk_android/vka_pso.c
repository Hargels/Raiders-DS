// Pipelines of the Vulkan replay. The device has no extended dynamic state 3 and no shader objects (android/spike results), so a graphics pipeline is keyed on the state those
// would have made dynamic: attachment formats and sample count, blending and write masks per attachment, logic operation, polygon mode, depth clamp, alpha to coverage, the
// topology class and the depth convention (SpecId 0 on the last pre-raster stage), with vertex input in the key only on a device without VK_EXT_vertex_input_dynamic_state.
// Everything else is dynamic (EDS1 / EDS2): viewport and scissor (one of each), cull mode, front face, topology, depth and stencil tests, depth bias, rasterizer discard,
// primitive restart, blend constants. Pipelines and set layouts live as long as the process; the VkPipelineCache goes to the app's files (DM_TEMP, the game's own temp folder)
// so the next start builds from it. Layouts follow dmsh_abi_vk.h: set 0 the per-draw records of every stage (push descriptors when they fit), set 1 the pools (vka_tex.c)
#if defined(__ANDROID__)
#include "vka_memclass.h"
#include "vka.h"
#include "vka_memu_abi.h"
#include "vka_pwlist.h"
#include "vka_starter.h"
#include "vka_psogate.h"
#include "vka_pwbusy.h"
#include "vka_pcmerge.h"
#include "vka_pace.h"
#include "vka_texlimit.h"
#include "vk_prewarm_seed.h"   // the profile's seed list (dm/games/<id>/vk_prewarm.bin; dm/games/game.py seed): dm_vk_prewarm_seed, dm_vk_prewarm_seed_len (0: none)
#include "../nvn/nvn_mtl.h"
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <stdio.h>
#include <dirent.h>   // opendir (DM_VK_PREWARM_OTHERS)
#include <unistd.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/mman.h>
#include <sys/resource.h>
#include <errno.h>
#include <time.h>
#include <sched.h>
#include <malloc.h>

static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;
// Suspend (mtl_drain, the app going to the background): the prewarm and optimizer threads stop between pipelines until the game submits again (vka_pso_pause(0) at the next
// submission), so a backgrounded app does not keep compiling on the CPU for minutes
static _Atomic int g_pso_paused;
void vka_pso_pause(int on) { atomic_store(&g_pso_paused, on != 0); }
static void pause_point(void) { while (atomic_load_explicit(&g_pso_paused, memory_order_relaxed)) usleep(100000); }
// The keys' hash, 8 bytes a step: the draw path hashes a pipeline key (about 1 KB) per draw, and FNV a byte at a time took 1 us of it on the Adreno 840 phone's cores
static inline uint64_t fnv(const void *p, size_t n, uint64_t h) { return vka_pw_fnv(p, n, h); }
_Static_assert(VKA_PW_TOPO_MAX == VK_PRIMITIVE_TOPOLOGY_PATCH_LIST && VKA_PW_POLY_MAX == VK_POLYGON_MODE_POINT && VKA_PW_LOGIC_MAX == VK_LOGIC_OP_SET
               && VKA_PW_BLENDF_MAX == VK_BLEND_FACTOR_ONE_MINUS_SRC1_ALPHA && VKA_PW_BLENDOP_MAX == VK_BLEND_OP_MAX && VKA_PW_FS_VARIANT_MAX == VKA_FS_RETYPE, "vka_pwlist.h bounds");

// A small map from a byte key to a value (layouts, pipelines): open addressing on the key's hash, keys copied
typedef struct { uint64_t h; void *key; void *val; } ment;
typedef struct { ment *e; size_t cap, n, klen; } kmap;
static void *km_get(kmap *m, const void *key, uint64_t h) {
    if (!m->cap) return NULL;
    for (size_t i = h & (m->cap - 1);; i = (i + 1) & (m->cap - 1)) { if (!m->e[i].key) return NULL; if (m->e[i].h == h && !memcmp(m->e[i].key, key, m->klen)) return m->e[i].val; }
}
static void km_put(kmap *m, const void *key, uint64_t h, void *val) {
    if (2 * (m->n + 1) > m->cap) {
        size_t nc = m->cap ? 2 * m->cap : 256; ment *n = calloc(nc, sizeof *n);
        for (size_t i = 0; i < m->cap; i++) if (m->e[i].key) { size_t j = m->e[i].h & (nc - 1); while (n[j].key) j = (j + 1) & (nc - 1); n[j] = m->e[i]; }
        free(m->e); m->e = n; m->cap = nc;
    }
    size_t j = h & (m->cap - 1); while (m->e[j].key) j = (j + 1) & (m->cap - 1);
    void *k = malloc(m->klen); memcpy(k, key, m->klen);
    m->e[j] = (ment){h, k, val}; m->n++;
}
// The value slot of key, to change an entry in place (NULL: not in the map)
static void **km_slot(kmap *m, const void *key, uint64_t h) {
    if (!m->cap) return NULL;
    for (size_t i = h & (m->cap - 1);; i = (i + 1) & (m->cap - 1)) { if (!m->e[i].key) return NULL; if (m->e[i].h == h && !memcmp(m->e[i].key, key, m->klen)) return &m->e[i].val; }
}

// ---------- Layouts ----------
static VkShaderStageFlags stage_bit(int vks) {
    static const VkShaderStageFlags b[8] = {VK_SHADER_STAGE_VERTEX_BIT, VK_SHADER_STAGE_TESSELLATION_CONTROL_BIT, VK_SHADER_STAGE_TESSELLATION_EVALUATION_BIT,
                                            VK_SHADER_STAGE_GEOMETRY_BIT, VK_SHADER_STAGE_FRAGMENT_BIT, VK_SHADER_STAGE_COMPUTE_BIT, VK_SHADER_STAGE_TASK_BIT_EXT, VK_SHADER_STAGE_MESH_BIT_EXT};
    return vks >= 0 && vks < 8 ? b[vks] : 0;
}
enum { MAXB = 6 * DMSH_VK_STAGE_BINDINGS };   // (task and mesh shaders take the tess control and vertex ranges: dmsh_abi_vk.h)
typedef struct { uint32_t n, pc; struct { uint16_t binding; uint8_t desc, pad; uint16_t count; uint16_t stages; } b[MAXB]; } lkey;   // pc: the push constant's stages (a task / mesh shader's compute form, vka_memu.c)
static kmap g_layouts = {.klen = sizeof(lkey)};
static uint64_t g_nlayouts;

// The layout of a set of shaders, remembered by the shaders themselves: building the bindings key (3 KB) and hashing it was a third of the replay's CPU time at 5,500 draws a frame
typedef struct { vka_shader *sh[VKA_NSTAGE]; uint64_t compute; } skey;
static kmap g_lshort = {.klen = sizeof(skey)};
static int layout_slow(vka_shader *const sh[VKA_NSTAGE], int compute, vka_layout *out);
int vka_layout_of(vka_shader *const sh[VKA_NSTAGE], int compute, vka_layout *out) {
    skey sk; memset(&sk, 0, sizeof sk);
    for (int st = 0; st < VKA_NSTAGE; st++) if ((st == 5) == (compute != 0)) sk.sh[st] = sh[st];
    sk.compute = compute != 0;
    uint64_t h = fnv(&sk, sizeof sk, 1469598103934665603ull);
    pthread_mutex_lock(&g_mu);
    vka_layout *L = km_get(&g_lshort, &sk, h);
    if (L) { *out = *L; pthread_mutex_unlock(&g_mu); return out->layout != VK_NULL_HANDLE; }
    pthread_mutex_unlock(&g_mu);
    memset(out, 0, sizeof *out);
    int ok = layout_slow(sh, compute, out);
    L = malloc(sizeof *L); *L = *out;
    pthread_mutex_lock(&g_mu);
    if (!km_get(&g_lshort, &sk, h)) km_put(&g_lshort, &sk, h, L); else free(L);
    pthread_mutex_unlock(&g_mu);
    return ok;
}
static int layout_slow(vka_shader *const sh[VKA_NSTAGE], int compute, vka_layout *out) {
    lkey k; memset(&k, 0, sizeof k);
    uint32_t ndesc = 0;
    for (int st = 0; st < VKA_NSTAGE; st++) {
        const vka_shader *s = sh[st];
        if (!s || (st == 5) != (compute != 0)) continue;
        for (unsigned i = 0; i < s->e->bind_count; i++) {
            const dmsh_vk_bind *b = &s->b[i];
            if (b->set != DMSH_VK_SET_DRAW || b->kind == DMSH_VK_KIND_TEX_POOL || b->kind == DMSH_VK_KIND_SAMP_POOL) continue;
            if (k.n == MAXB) { VRED_ONCE("more than %d set-0 bindings in one pipeline", MAXB); return 0; }
            k.b[k.n].binding = b->binding; k.b[k.n].desc = b->desc; k.b[k.n].count = b->count ? b->count : 1; k.b[k.n].stages = (uint16_t)stage_bit(s->e->stage);
            ndesc += k.b[k.n].count; k.n++;
        }
        if (s->memu && k.n + 2 <= MAXB) {   // a task / mesh shader drawn through compute (vka_memu.c): the arena, and for its compute form the records and the push constant
            k.b[k.n].binding = VKA_MEMU_ARENA_BINDING; k.b[k.n].desc = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; k.b[k.n].count = 1; k.b[k.n].stages = (uint16_t)stage_bit(s->e->stage); ndesc++; k.n++;
            if (s->memu == 1) { k.b[k.n].binding = VKA_MEMU_REC_BINDING; k.b[k.n].desc = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; k.b[k.n].count = 1; k.b[k.n].stages = (uint16_t)stage_bit(s->e->stage); ndesc++; k.n++;
                                k.pc |= (uint32_t)stage_bit(s->e->stage); }
        }
        if (s->gs_fx > 0 && k.n < MAXB) {   // the claim words of a geometry shader that writes memory (vka_spv_gs_claim)
            k.b[k.n].binding = VKA_GS_CLAIM_BINDING; k.b[k.n].desc = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER; k.b[k.n].count = 1; k.b[k.n].stages = (uint16_t)stage_bit(s->e->stage); ndesc++; k.n++;
        }
    }
    // Sorted by binding, so the same set of records gives the same key whatever the order of stages
    for (uint32_t i = 1; i < k.n; i++) for (uint32_t j = i; j > 0 && k.b[j - 1].binding > k.b[j].binding; j--) { typeof(k.b[0]) t = k.b[j]; k.b[j] = k.b[j - 1]; k.b[j - 1] = t; }
    uint64_t h = fnv(&k, sizeof k, 1469598103934665603ull);
    pthread_mutex_lock(&g_mu);
    vka_layout *L = km_get(&g_layouts, &k, h);
    if (L) { *out = *L; pthread_mutex_unlock(&g_mu); return out->layout != VK_NULL_HANDLE; }
    L = calloc(1, sizeof *L);
    L->ndesc = ndesc; L->push = V.push_desc && ndesc <= V.max_push;
    VkDescriptorSetLayoutBinding *lb = calloc(k.n ? k.n : 1, sizeof *lb);
    for (uint32_t i = 0; i < k.n; i++) lb[i] = (VkDescriptorSetLayoutBinding){k.b[i].binding, (VkDescriptorType)k.b[i].desc, k.b[i].count, k.b[i].stages, NULL};
    VkDescriptorSetLayoutCreateInfo li = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .flags = L->push ? VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR : 0, .bindingCount = k.n, .pBindings = lb};
    VkResult r = vk.vkCreateDescriptorSetLayout(V.dev, &li, NULL, &L->set0);
    free(lb);
    if (!r) {
        // set 1 the pool (bindless tables), set 2 the pool reads' bitmap when they are reported (vka_tex.c "Texture pool reads")
        VkDescriptorSetLayout sets[3] = {L->set0, vka_bindless_layout(), vka_pfb_layout()};
        VkPushConstantRange pr = {(VkShaderStageFlags)k.pc, 0, VKA_MEMU_PUSH_BYTES};
        VkPipelineLayoutCreateInfo pi = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .setLayoutCount = !sets[1] ? 1 : sets[2] ? 3 : 2, .pSetLayouts = sets, .pushConstantRangeCount = k.pc ? 1 : 0, .pPushConstantRanges = &pr};
        r = vk.vkCreatePipelineLayout(V.dev, &pi, NULL, &L->layout);
    }
    if (r) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VRED("pipeline layout of %u bindings (%u descriptors): %d", k.n, ndesc, r); L->layout = VK_NULL_HANDLE; }
    km_put(&g_layouts, &k, h, L); g_nlayouts++;
    *out = *L;
    pthread_mutex_unlock(&g_mu);
    return out->layout != VK_NULL_HANDLE;
}


// ---------- The pipeline cache ----------
// DM_VK_PCACHE (restart): unset = $DM_TEMP/vk_pipelines[-<driver>]-fp0.bin (-fp0: the cache's generation, vka_fpenv.h VKA_PCACHE_GEN); a path = that file, as named; 0 = no
// file (the run starts empty and keeps nothing: a cold run). DM_VK_GUEST_FPCR=1 keeps no file either: its pipelines are compiled with the game's FPCR, and no later run
// may read them (vka_fpenv.h). The files of the generation before (vk_pipelines[-<driver>].bin, pipelines compiled with the game's flush-to-zero FPCR before 2026-11-08)
// are removed when the default file is opened, with their stamps. Before 2026-11-03 "0"
// was taken as a file named 0 in the working folder, so a second "cold" run read the first one's pipelines back (stutter-agent cold2gpl: 10 MB read, warm)
// The file is kept for one shader library at a time: its stamp <file>.lib (vka_pckeep.h; written with each save) names the library it was saved with (vka_shader_lib_id) and
// lists the shaders whose pipelines it holds with their entry hashes. A file of another library is read when its shaders are mostly byte for byte the same in this one
// (a restamped library, a delta update): the stale shaders it holds (changed or dropped since) may be at most DM_VK_PCACHE_KEEP percent (restart; default 50; 0 = a file of
// another library is never read) of the live ones, counted over every update the file was carried across; otherwise, or with no stamp, the run starts empty and its first
// save replaces the file. Before 2026-11-08 the file kept the shaders of every library ever played, and a driver that deserializes and uploads every shader of a cache when
// it is opened (Mesa's vk_pipeline_cache_load; Turnip gives each its code and private memory) paid for all of them: Ocarina of Time's 72 MB Turnip cache held 1,791 shaders,
// two of them from libraries before the HMMA spill fix with 80 and 54 KB of private memory a fiber, and opening it committed 5.2 GB of GPU memory, after which the game
// was killed by lmkd at its first 3D frames (docs/reference/memory.md "Pipeline cache of earlier shader libraries"). From then until the stamp listed its shaders, every
// library update started empty, and the first start after one waited minutes for its pipelines (docs/reference/memory.md "A shader library update that threw the
// pipeline cache away")
static uint64_t g_pc_lib;   // the library this run's cache file is stamped with (0: none known; no stamp written)
static vka_pck_stamp g_pck;   // the shaders the file was read with that this library has the same, and the stale estimate (the stamp's; written again with this run's)
static uint64_t pck_hash_of(void *ctx, uint64_t key) { (void)ctx; return vka_shader_content(key); }
static VkPipelineCache g_pc; static char g_pc_path[1024], g_pw_path[1100], g_pw_shared[1100]; static uint64_t g_made; static double g_create_ms;
static _Atomic uint64_t g_saved_at, g_save_ns, g_pc_disk_bytes, g_img_burst_until;
// The cache in two generations (DM_VK_PCACHE_SPLIT, restart): the file's cache (generation 0) is what the prewarm makes the earlier runs' pipelines from; as soon as the
// prewarm is done (2, the default) or at Android's first RUNNING_LOW or worse warning after it (1), pipelines are made with a cache of their own (generation 1, saved to
// <file>.add) and the file's is destroyed. The cost: a pipeline the frame path links from parts found the parts in the file's cache, and now compiles them (build 434,
// 2026-11-28: 0.8-1.7 s of compiles a minute of play against 0.1-0.3). At the warning (build 436) it came 40 s into the run, when the GPU memory it gave back was 103 MB
// against 450 right after the prewarm: Turnip keeps a shader's code in blocks it shares with the shaders made since, and a block goes back only when all of them are gone. Mesa's vk_pipeline_cache_load
// deserializes every object of the data a cache is created with and Turnip uploads each shader (docs/reference/memory.md "Pipeline cache of earlier shader libraries"), and
// the cache kept them all for the run, those no pipeline of this run uses with them (the shaders of earlier libraries, of earlier shader variants, linking inputs): Ocarina of
// Time's 1.1 GB file on the AYN Thor Max (2026-11-28) went with 1.1-1.5 GB of "other anon" memory that was never read again and went to swap. The pipelines keep the
// objects they use (they hold references), so destroying the file's cache frees only the others. The next start merges <file>.add into the file's cache, whose first save
// writes both into the file and removes it. pc_take / pc_give: a create holds its generation, and the file's cache
// is destroyed when no create holds it
static VkPipelineCache g_pcs[2], g_pc_add; static _Atomic int g_pc_gen, g_pc_use[2]; static char g_add_path[1100]; static size_t g_main_n, g_add_n; static int g_pc_read;
static _Atomic uint64_t g_add_disk_bytes; static int g_add_in_main;   // (g_add_in_main: the file saved from the file's cache since the start: what <file>.add held is in it)
static uint64_t *g_pw_uset; static size_t g_pw_usetcap, g_pw_usetn;   // the hashes of the records this run's draws used (pw_mark_used), under g_pw_mu
static uint32_t g_pw_skip;   // vertex pipeline records the prewarm leaves to the frame path this run: the oldest-used past DM_VK_PREWARM_RECENT (pw_load)
static _Atomic int g_split_req, g_pw_over, g_pw_cut; static int g_split_mode;   // (g_pw_cut: the prewarm stopped at the boot hold's end, DM_VK_PREWARM_AFTER_HOLD)
static int g_split_mode_;   // (a memory warning asked for pc_split; the prewarm is over; DM_VK_PCACHE_SPLIT)
// When the boot hold ended (prep_end): a prewarm still unfinished DM_VK_PCACHE_SPLIT_WAIT_S (default 60) after it does not hold the file's cache for the run. The prewarm's
// records wait while the memory maps are over DM_VK_SPEC_MAPS_PCT of vm.max_map_count or Android warns, and they stay over it in a long session: Ocarina of Time on the AYN
// Thor Max (build 438, 2026-11-28), the player skipped the hold at 9,496 of 10,940 records, the maps passed 60 % at 49 s and the rest never came, so the file's cache stayed
// the whole 88 minutes (a peak of 8.2 GB and 25 RUNNING_CRITICAL warnings, against 7.3 GB and 12 in an 86-minute run whose prewarm ended in 27 s)
static _Atomic uint64_t g_prep_over_ns;
static _Atomic uint32_t g_pw_seen; static uint32_t prep_total(void);   // (the prewarm's progress, below)
static void split_request(void); static int pc_write_mapped(VkPipelineCache pc, const char *path, _Atomic uint64_t *disk);
// The switch of the Alpine Turnip build's patch (ci/patches/0001-vk-pipeline-cache-used-only.patch): while MESA_VK_PIPELINE_CACHE_USED_ONLY is 1, vkGetPipelineCacheData
// writes only the objects a pipeline holds. Mesa reads it at each call; it is set to 0 when the cache is made (so a later setenv replaces a value and never adds a variable)
// and to 1 only around pc_write_lru's first step, under g_save_mu as every serialization of the cache. Other drivers do not read it: they write every object, and
// the merge then only drops the base entries that are older than both limits and not in the cache (none, when the cache was read from them)
#define PC_USED_ONLY "MESA_VK_PIPELINE_CACHE_USED_ONLY"
static int lru_on(void); static void age_load(void); static int pc_write_lru(VkPipelineCache pc, const char *path, _Atomic uint64_t *disk); static size_t pc_lru_base(VkPipelineCache pc, size_t written);   // (the cache file as an LRU cache, below)
// (lsfg_chain.c's own cache, saved when frame generation stops, is serialized outside g_save_mu: one saved during this write would keep only its live pipelines)
static void pc_used_only(int on) { setenv(PC_USED_ONLY, on ? "1" : "0", 1); }
// The file's cache holds more than the files it was read from: its serialized size past theirs (a pipeline made from what the cache held adds nothing to it, so a count of
// pipelines made says nothing: the prewarm's thousands of cache hits counted as unsaved, and every start wrote the 1.1 GB file again)
// The base is the cache's own serialized size once read and merged (g_base_q), then what was last written from it. Build 479 and before took the sum of the two files'
// sizes, but the file and <file>.add hold entries in common and the merged cache is smaller than their sum by more than a prewarm adds: Ocarina of Time on the AYN Thor
// Max (2026-12-02, builds 473-479) compiled the same 49-200 vertex and fragment pairs at 200-450 ms each in every run's prewarm ("pipeline cache hit for some stages":
// Turnip sets the flag when its first stage lookup misses), the split found nothing unsaved and let them go, and from build 475 the boot hold ran out at 90 s with
// 3,500-4,300 of 13,500 keys made (473: all of them in 54-64 s)
static size_t g_base_q; static size_t pc_size_of(VkPipelineCache pc);
static size_t pc_extra(VkPipelineCache pc) {
    size_t q = 0; if (vk.vkGetPipelineCacheData(V.dev, pc, &q, NULL)) return 0;
    size_t base = g_base_q ? g_base_q : g_main_n + (g_add_in_main ? 0 : g_add_n);
    return q > base ? q - base : 0;
}
static VkPipelineCache pc_take(int *gen) {
    for (;;) {
        int g = atomic_load(&g_pc_gen); atomic_fetch_add(&g_pc_use[g & 1], 1);
        if (atomic_load(&g_pc_gen) == g) { *gen = g; return g_pcs[g & 1]; }
        atomic_fetch_sub(&g_pc_use[g & 1], 1);
    }
}
static void pc_give(int gen) { atomic_fetch_sub(&g_pc_use[gen & 1], 1); }
static _Thread_local VkPipelineCache tl_pc;   // the starter list's builds (st_main): a small cache of their own, let go every few records, so only the driver's disk cache keeps them
static VkResult pc_cgp(const VkGraphicsPipelineCreateInfo *ci, VkPipeline *p) { if (tl_pc) return vk.vkCreateGraphicsPipelines(V.dev, tl_pc, 1, ci, NULL, p); int g; VkPipelineCache c = pc_take(&g); VkResult r = vk.vkCreateGraphicsPipelines(V.dev, c, 1, ci, NULL, p); pc_give(g); return r; }
static VkResult pc_ccp(const VkComputePipelineCreateInfo *ci, VkPipeline *p) { if (tl_pc) return vk.vkCreateComputePipelines(V.dev, tl_pc, 1, ci, NULL, p); int g; VkPipelineCache c = pc_take(&g); VkResult r = vk.vkCreateComputePipelines(V.dev, c, 1, ci, NULL, p); pc_give(g); return r; }
// The file being saved to (the cache file, or <file>.add once split) and its size on disk
static const char *sv_path(void) { return atomic_load(&g_pc_gen) ? g_add_path : g_pc_path; }
static _Atomic uint64_t *sv_bytes(void) { return atomic_load(&g_pc_gen) ? &g_add_disk_bytes : &g_pc_disk_bytes; }
// A cache file mapped for reading (its pages are the page cache's, not the process's: a 1.1 GB file read into a malloc'd copy was 1.1 GB of the process's own memory beside
// the driver's while the cache was created); NULL when it cannot be read or is 32 bytes or less
static void *pc_map(const char *path, size_t *n) {
    *n = 0;
    int fd = path[0] ? open(path, O_RDONLY | O_CLOEXEC) : -1;
    if (fd < 0) return NULL;
    struct stat st; void *m = NULL;
    if (!fstat(fd, &st) && st.st_size > 32) {
        m = mmap(NULL, (size_t)st.st_size, PROT_READ, MAP_PRIVATE, fd, 0);
        if (m == MAP_FAILED) m = NULL; else { *n = (size_t)st.st_size; madvise(m, *n, MADV_SEQUENTIAL); }
    }
    close(fd);
    return m;
}
static void pc_unmap(const char *path, void *m, size_t n) {
    if (!m) return;
    munmap(m, n);
    int fd = open(path, O_RDONLY | O_CLOEXEC); if (fd >= 0) { posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED); close(fd); }
}
static int pc_header_ok(const void *data, size_t n) {
    uint32_t hl, ver, vendor, devid; uint8_t uuid[VK_UUID_SIZE];
    if (n < 32) return 0;
    memcpy(&hl, data, 4); memcpy(&ver, (const uint8_t *)data + 4, 4); memcpy(&vendor, (const uint8_t *)data + 8, 4); memcpy(&devid, (const uint8_t *)data + 12, 4); memcpy(uuid, (const uint8_t *)data + 16, VK_UUID_SIZE);
    return hl >= 32 && ver == VK_PIPELINE_CACHE_HEADER_VERSION_ONE && vendor == V.props.vendorID && devid == V.props.deviceID && !memcmp(uuid, V.props.pipelineCacheUUID, VK_UUID_SIZE);
}
int vka_pso_image_burst_active(void) {
    uint64_t until = atomic_load(&g_img_burst_until);
    return until && now_ns() < until;
}
// Android's memory warnings (ComponentCallbacks2.onTrimMemory while the game is visible: 5 RUNNING_MODERATE, 10 RUNNING_LOW, 15 RUNNING_CRITICAL; nxhost_mem_trim). The low-
// memory killer is close: at RUNNING_LOW or worse the speculative compiles (prewarm, optimizer; each holds the driver's compiler at hundreds of MiB) wait and the frame's run one
// at a time for 10 s (20 s after RUNNING_CRITICAL), and the texture cache gives back what is not its working set (vka_tex.c). On the AYN Thor (16 GB, Ocarina of Time at
// 8.3-9.2 GB PSS) RUNNING_CRITICAL came 10-50 s before each of five kills, while the prewarm and the optimizer compiled. DM_VK_MEM_TRIM=0 (live): warnings only logged
static _Atomic uint64_t g_trim_until; static _Atomic int g_trim_level;
int vka_mem_trim_active(void) { uint64_t u = atomic_load(&g_trim_until); return u && now_ns() < u ? atomic_load(&g_trim_level) : 0; }
static int trim_mem_plentiful(int min_avail_mb, uint64_t *avail_out, double *swap_pct_out, double *psi_out) {
    *avail_out = 0; *swap_pct_out = 0.0; *psi_out = -1.0;
    if (min_avail_mb <= 0) return 0;
    uint64_t mem_avail = 0, sw_total = 0, sw_free = 0;
    int fd = open("/proc/meminfo", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        char buf[2048]; ssize_t n = read(fd, buf, sizeof buf - 1); close(fd);
        if (n > 0) {
            buf[n] = 0;
            const char *p;
            if ((p = strstr(buf, "MemAvailable:"))) mem_avail = vka_mc_avail(strtoull(p + 13, NULL, 10) << 10, 0);   // (DM_MEM_CLASS_GB)
            if ((p = strstr(buf, "SwapTotal:"))) sw_total = strtoull(p + 10, NULL, 10) << 10;
            if ((p = strstr(buf, "SwapFree:"))) sw_free = strtoull(p + 9, NULL, 10) << 10;
        }
    }
    double psi = -1.0;
    fd = open("/proc/pressure/memory", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) {
        char buf[512]; ssize_t n = read(fd, buf, sizeof buf - 1); close(fd);
        if (n > 0) { buf[n] = 0; psi = vktl_psi_field(buf, VKTL_PSI_SOME); }
    }
    *avail_out = mem_avail;
    if (sw_total && sw_free <= sw_total) *swap_pct_out = 100.0 * (double)(sw_total - sw_free) / (double)sw_total;
    *psi_out = psi;
    return vktl_trim_ignore(mem_avail, (uint64_t)min_avail_mb << 20, sw_total, sw_free, psi);
}
void vka_mem_trim(int level) {
    int on = VKA_ENV("DM_VK_MEM_TRIM", 1);
    static _Atomic int n;
    if (!on || level < 10) { if (atomic_fetch_add(&n, 1) < 32) VLOG("Android memory warning %d (onTrimMemory)%s", level, !on ? ": DM_VK_MEM_TRIM=0, nothing given back" : ": below RUNNING_LOW, nothing given back"); return; }
    int min_avail = VKA_ENV("DM_VK_MEM_TRIM_AVAIL_MB", 0);
    if (min_avail > 0) {
        uint64_t av = 0; double sp = 0.0, psi = -1.0;
        if (trim_mem_plentiful(min_avail, &av, &sp, &psi)) {
            if (atomic_fetch_add(&n, 1) < 32)
                VLOG("Android memory warning %d ignored: MemAvailable %.0f MiB >= %d MiB, swap %.0f %% used, PSI %.1f %% (DM_VK_MEM_TRIM_AVAIL_MB)",
                     level, av / 1048576.0, min_avail, sp, psi < 0 ? 0.0 : psi);
            return;
        }
    }
    uint64_t t = now_ns(), until = t + (level >= 15 ? 20000000000ull : 10000000000ull);
    uint64_t was = atomic_load(&g_trim_until);
    if (until > was) atomic_store(&g_trim_until, until);
    if (level > atomic_load(&g_trim_level) || !was || t >= was) atomic_store(&g_trim_level, level);
    // The file's pipeline cache let go (pc_split, on the saver thread): at once when the prewarm is over, else when it ends
    // Mode 1 only. Build 489 let it go in mode 2 too, also with records left to the frame path: Ocarina of Time's first RUNNING_LOW came right after the boot hold, and
    // the 10,152 records it had left to the cache were compiled when an area needed them (vk-psoasync the busiest thread in 0.4-1.4 s hitches at area changes; build 490 back)
    if (g_pc_read && g_split_mode == 1 && !atomic_exchange(&g_split_req, 1) && atomic_load(&g_pw_over)) split_request();
    if (atomic_fetch_add(&n, 1) < 32) VLOG("Android memory warning %d (%s): for %d s speculative pipeline compiles wait (the frame's go on), the texture cache gives back what is not its working set (DM_VK_MEM_TRIM=0: off)",
                                           level, level >= 15 ? "RUNNING_CRITICAL" : "RUNNING_LOW", level >= 15 ? 20 : 10);   // (the gate's waits are timed: they see it within 250 ms)
}
void vka_pso_image_burst(uint64_t made) {   // serialized by the image table lock
    int mb = VKA_ENV("DM_VK_IMG_BURST_MB", 0);
    if (mb <= 0 || !made) return;
    static uint64_t start, bytes;
    uint64_t now = now_ns();
    if (!start || now - start >= 500000000ull) { start = now; bytes = 0; }
    bytes += made;
    if (bytes < ((uint64_t)mb << 20)) return;
    uint64_t old = atomic_exchange(&g_img_burst_until, now + 1500000000ull);
    if (now >= old) VLOG("image allocation burst: %.0f MiB in %.0f ms; speculative pipeline compiles paused",
                          bytes / 1048576.0, (now - start) / 1e6);
    start = now; bytes = 0;
}
static uint64_t g_ngfx, g_ncs, g_nfail, g_ncs_over, g_create_ns, g_frame_made;   // all pipelines made (frame path, background and prewarm); g_frame_made / g_create_ns: on the frame path only
static uint64_t g_probe_hit, g_probe_miss, g_probe_miss_ns;          // GPL: the cache-only try before a link (VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT)
static _Atomic uint64_t g_save_ns_total, g_hy_draws, g_pw_wait_ns;
static void pw_load(void); static void pw_start(void); static int pw_save(void); static void unf_load(void);
static void *saver_main(void *a);
static pthread_mutex_t g_save_mu = PTHREAD_MUTEX_INITIALIZER;   // one save at a time (the saver thread, a forced save)
static pthread_mutex_t g_sv_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_sv_cv = PTHREAD_COND_INITIALIZER; static int g_sv_want, g_sv_up;   // g_sv_want: 1 a save, 2 pc_split
static void split_request(void) { if (!g_sv_up) return; pthread_mutex_lock(&g_sv_mu); g_sv_want |= 2; pthread_cond_signal(&g_sv_cv); pthread_mutex_unlock(&g_sv_mu); }
static int pc_cold_test(void) { static int on = -1; if (on < 0) on = VKA_ENV("DM_VK_PCACHE_COLD", 0) != 0; return on; }
static void pc_open_once(void) {
    const char *e = getenv("DM_VK_PCACHE"), *t = getenv("DM_TEMP"), *home = getenv("HOME");
    if ((e && !strcmp(e, "0")) || vka_fp_guest()) g_pc_path[0] = 0;
    else if (e && *e) snprintf(g_pc_path, sizeof g_pc_path, "%s", e);
    else if ((t && *t) || (home && *home)) {   // a custom driver (DM_VK_DRIVER) keeps its own file, so switching drivers leaves the system driver's cache alone
        const char *dt = vka_driver_tag(), *dir = t && *t ? t : home;
        vka_pcache_name(g_pc_path, sizeof g_pc_path, dir, dt, VKA_PCACHE_GEN);
        static const char *gens[] = VKA_PCACHE_GENS_OLD;   // the generations before: never read again
        for (size_t g = 0; g < sizeof gens / sizeof gens[0]; g++) {
            char old[1024], olds[1100]; vka_pcache_name(old, sizeof old, dir, dt, gens[g]);
            snprintf(olds, sizeof olds, "%s.lib", old);
            struct stat sb; long long ob = stat(old, &sb) ? -1 : (long long)sb.st_size;
            if (!unlink(old)) VLOG("pipeline cache %s of the generation before " VKA_PCACHE_GEN " removed (%.0f MiB; its pipelines are made again, the prewarm list keeps their keys)", old, ob / 1048576.0);
            unlink(olds); snprintf(olds, sizeof olds, "%s.add", old); unlink(olds);
        }
    }
    // The prewarm list (pw_*): the pipeline keys of earlier runs on this driver, a file per driver as the cache (vka_fpenv.h vka_pwlist_name), so a run on one driver
    // does not make another's keys ahead and a profile's seed can be made from one driver's runs. DM_VK_PREWARM_FILE overrides; with DM_VK_PCACHE, <that file>.keys
    const char *pf = getenv("DM_VK_PREWARM_FILE");
    g_pw_shared[0] = 0;
    if (pf && *pf) snprintf(g_pw_path, sizeof g_pw_path, "%s", pf);
    else if (e && *e && strcmp(e, "0")) snprintf(g_pw_path, sizeof g_pw_path, "%s.keys", e);
    else if ((t && *t) || (home && *home)) {
        const char *dir = t && *t ? t : home;
        vka_pwlist_name(g_pw_path, sizeof g_pw_path, dir, vka_driver_tag());
        snprintf(g_pw_shared, sizeof g_pw_shared, "%s/" VKA_PWLIST_SHARED, dir);   // (every driver's list before 2026-11-18: pw_load takes it once)
    }
    size_t nmap = 0;
    if (g_pc_path[0]) snprintf(g_add_path, sizeof g_add_path, "%s.add", g_pc_path);
    void *data = pc_map(g_pc_path, &nmap); size_t n = nmap;
    // The header names the device: a cache of another driver is dropped here (the driver would ignore it too). Both keys are logged: a driver
    // build that pins an earlier build's id (Turnip's tu-build-id, ci/patches/build-id.txt) shows here that it kept the key and the cache
    {
        char dk[2 * VK_UUID_SIZE + 1], fk[2 * VK_UUID_SIZE + 1] = "none";
        for (int i = 0; i < VK_UUID_SIZE; i++) snprintf(dk + 2 * i, 3, "%02x", V.props.pipelineCacheUUID[i]);
        if (n >= 32) for (int i = 0; i < VK_UUID_SIZE; i++) snprintf(fk + 2 * i, 3, "%02x", ((const uint8_t *)data)[16 + i]);
        VLOG("pipeline cache key (the driver's pipelineCacheUUID) %s; the file's %s", dk, fk);
    }
    if (n && !pc_header_ok(data, n)) { VLOG("pipeline cache %s is another driver's: started empty", g_pc_path); n = 0; }
    g_pc_lib = g_pc_path[0] ? vka_shader_lib_id() : 0;
    memset(&g_pck, 0, sizeof g_pck);
    if (n && g_pc_lib) {   // the stamp: the library the file was saved with and the shaders it holds
        char sp[1100]; snprintf(sp, sizeof sp, "%s.lib", g_pc_path);
        char *sb = NULL; long sl = 0; FILE *sf = fopen(sp, "rb");
        if (sf) { fseek(sf, 0, SEEK_END); sl = ftell(sf); fseek(sf, 0, SEEK_SET); if (sl > 0 && sl < (64l << 20) && (sb = malloc((size_t)sl)) && fread(sb, 1, (size_t)sl, sf) != (size_t)sl) sl = 0; fclose(sf); }
        vka_pck_stamp old; vka_pck_parse(sb ? sb : "", sb ? (size_t)sl : 0, &old); free(sb);
        int keep = VKA_ENV("DM_VK_PCACHE_KEEP", 50); size_t live, changed; uint64_t dead; uint64_t t0 = now_ns();
        int d = vka_pck_decide(&old, g_pc_lib, keep, pck_hash_of, NULL, &g_pck, &live, &changed, &dead);
        double ms = (now_ns() - t0) / 1e6;
        switch (d) {
        case VKA_PCK_CARRIED:
            VLOG("pipeline cache %s (%zu bytes) is of another shader library: kept, %zu of the %zu shaders it lists are byte for byte the same in this one (%zu changed or dropped: "
                 "their pipelines are made again), %llu stale shaders in the file in all, at most %d%% of the kept ones allowed (DM_VK_PCACHE_KEEP; %.0f ms)", g_pc_path, n, live, old.n, changed,
                 (unsigned long long)dead, keep, ms); break;
        case VKA_PCK_UNVERIFIED:
            VLOG("pipeline cache %s (%zu bytes) is of another shader library: kept, its stamp (an older host's) names one library but lists no shaders; they are counted from this "
                 "run on", g_pc_path, n); break;
        case VKA_PCK_STALE:
            VLOG("pipeline cache %s (%zu bytes) is of another shader library: started empty, %zu of the %zu shaders it lists are the same in this one, %llu stale (changed or "
                 "dropped by this and earlier updates), over DM_VK_PCACHE_KEEP=%d%% of them; the next save replaces it (%.0f ms)", g_pc_path, n, live, old.n,
                 (unsigned long long)(old.dead + changed), keep, ms); n = 0; break;
        case VKA_PCK_OFF:
            VLOG("pipeline cache %s (%zu bytes) is of another shader library: started empty (DM_VK_PCACHE_KEEP=0; the next save replaces it)", g_pc_path, n); n = 0; break;
        case VKA_PCK_NO_STAMP:
            VLOG("pipeline cache %s (%zu bytes) is not stamped with its shader library: started empty (it may hold every library's shaders, which would all be loaded; the next "
                 "save replaces it)", g_pc_path, n); n = 0; break;
        default: break;
        }
        if (!vka_pck_reads(d)) vka_pck_free(&g_pck);
        vka_pck_free(&old);
    }
    // DM_VK_PCACHE_COLD=1 (build 506): a cold start to measure, with the device's own prewarm list: the run starts with an empty pipeline cache, and neither the file nor
    // the list is written (pc_cold_test in save_now), so the next normal start finds both as they were
    if (pc_cold_test() && g_pc_path[0]) { VLOG("pipeline cache %s: not read, and nothing is written this run (DM_VK_PCACHE_COLD=1, a cold-start test)", g_pc_path); n = 0; }
    VkPipelineCacheCreateInfo ci = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO, .initialDataSize = n, .pInitialData = n ? data : NULL};
    pc_used_only(0);
    VkResult r = vk.vkCreatePipelineCache(V.dev, &ci, NULL, &g_pc);
    if (r && n) { ci.initialDataSize = 0; ci.pInitialData = NULL; r = vk.vkCreatePipelineCache(V.dev, &ci, NULL, &g_pc); vka_pck_free(&g_pck); n = 0; }   // (started empty after all)
    pc_unmap(g_pc_path, data, nmap); data = NULL;
    // The pipelines the last runs made after their prewarm (<file>.add, pc_split): merged into the file's cache, and kept as the cache this run's new pipelines go to. Read
    // only with the file it was made beside (a file started empty drops it)
    g_main_n = n; g_split_mode = VKA_ENV("DM_VK_PCACHE_SPLIT", 2); g_pc_read = !r && n && g_split_mode > 0;
    age_load();
    if (!r && g_add_path[0] && !pc_cold_test()) {   // (a cold-start test leaves the .add file alone too)
        size_t an = 0; void *ad = n ? pc_map(g_add_path, &an) : NULL;
        if (ad && pc_header_ok(ad, an)) {
            VkPipelineCacheCreateInfo ai = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO, .initialDataSize = an, .pInitialData = ad};
            if (!vk.vkCreatePipelineCache(V.dev, &ai, NULL, &g_pc_add) && vk.vkMergePipelineCaches(V.dev, g_pc, 1, &g_pc_add)) { vk.vkDestroyPipelineCache(V.dev, g_pc_add, NULL); g_pc_add = VK_NULL_HANDLE; }
            if (g_pc_add) { g_add_n = an; VLOG("pipeline cache %s: %zu bytes read and merged (the pipelines earlier runs made after their prewarm)", g_add_path, an); }
        }
        pc_unmap(g_add_path, ad, an);
        if (!g_pc_add) unlink(g_add_path);
        else if (!g_pc_read) { vk.vkDestroyPipelineCache(V.dev, g_pc_add, NULL); g_pc_add = VK_NULL_HANDLE; g_add_in_main = 1; }   // (one cache for the run: its first save holds both, and removes the .add)
        atomic_store(&g_add_disk_bytes, g_add_n);
    }
    g_pcs[0] = r ? VK_NULL_HANDLE : g_pc;
    if (!r && n) {   // the merged cache's own size: what pc_extra counts new pipelines from (above)
        g_base_q = pc_size_of(g_pc);
        if (g_base_q) VLOG("pipeline cache: %zu bytes once read and merged (the files %zu%s): pipelines made past that are saved", g_base_q, g_main_n + g_add_n, g_add_n ? " together" : "");
    }
    if (r) { g_pc = VK_NULL_HANDLE; VRED("vkCreatePipelineCache %d: pipelines are built without a cache", r); }
    else VLOG("pipeline cache %s: %zu bytes read (its stamp lists %zu shaders, %llu stale)", g_pc_path[0] ? g_pc_path : e && !strcmp(e, "0") ? "(none: DM_VK_PCACHE=0)" : vka_fp_guest() ? "(none: DM_VK_GUEST_FPCR=1)" : "(not kept: no DM_TEMP or HOME)", n,
              g_pck.n, (unsigned long long)g_pck.dead);
    atomic_store(&g_pc_disk_bytes, n);
    atomic_store(&g_save_ns, now_ns());
    unf_load();
    pw_load();
    pthread_t th;
    if (!pthread_create(&th, NULL, saver_main, NULL)) { pthread_detach(th); g_sv_up = 1; }
    pw_start();
}
static void pc_open(void) { static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, pc_open_once); }   // (the prewarm threads it starts call it too: they wait for it)
// len bytes of data to path through tmp, whole or not at all: 1 when path holds them. The stream is closed exactly once (fclose ends it even when it fails, so a second
// fclose on the failure path was undefined), and tmp is removed on any failure; the file path held before stays
static int pc_write_atomic(const char *path, const char *tmp, const void *data, size_t len) {
    FILE *f = data ? fopen(tmp, "wb") : NULL;
    if (f) {
        int ok = fwrite(data, 1, len, f) == len;
        // Its pages out of the page cache once on disk: hundreds of MB of dirty file pages (written back on the system's schedule) were what the save added to memory
        // pressure besides its copy
        if (ok && len >= (8u << 20) && !fflush(f)) { int fd = fileno(f); if (!fdatasync(fd)) posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED); }
        if (fclose(f)) ok = 0;
        if (ok && !rename(tmp, path)) return 1;
    }
    unlink(tmp);
    return 0;
}
// The cache's serialized size is the size on disk of what it was last written or read to: nothing was added (Mesa's cache only grows; Hokkaido 614578449 asks the size
// first too), so the save neither copies nor writes it. A save that found it the same used to copy it whole and read the file back to compare (build 468: 0.5-1.7 s each
// for the 766 MB .add)
static size_t pc_size_of(VkPipelineCache pc) { size_t q = 0; return vk.vkGetPipelineCacheData(V.dev, pc, &q, NULL) ? 0 : q; }
static int pc_size_unchanged(VkPipelineCache pc, _Atomic uint64_t *disk) {
    size_t q = 0; uint64_t d = atomic_load(disk);
    return d && !vk.vkGetPipelineCacheData(V.dev, pc, &q, NULL) && q == d;
}
static int pc_matches_disk(const void *data, size_t len) {
    if (len != atomic_load(sv_bytes())) return 0;
    FILE *f = fopen(sv_path(), "rb");
    if (!f) return 0;
    const uint8_t *p = data;
    uint8_t block[32768];
    while (len) {
        size_t n = len < sizeof block ? len : sizeof block;
        if (fread(block, 1, n, f) != n || memcmp(p, block, n)) break;
        p += n;
        len -= n;
    }
    int same = !len && fgetc(f) == EOF && !ferror(f);
    fclose(f);
    return same;
}
// The cache and the prewarm list to their files. vkGetPipelineCacheData runs without g_mu (the cache is internally synchronized): holding it there kept the replay thread's
// pipeline lookups waiting for a 17 MB copy once a minute
// The stamp beside the file (<file>.lib): the shaders it was read with that this library keeps, and those this run made; with <file>.add it stands for both. Written whole
// or not at all (a stamp that cannot be written is removed, and the next run starts empty)
static uint64_t mem_avail_mb(void);
static void pc_write_stamp(void) {
    char sp[1100], st[1200]; snprintf(sp, sizeof sp, "%s.lib", g_pc_path); snprintf(st, sizeof st, "%s.lib.tmp", g_pc_path);
    size_t nr = 0, tl = 0; vka_pck_ent *run = g_pc_lib ? vka_shader_made(&nr) : NULL;
    char *txt = g_pc_lib ? vka_pck_format(g_pc_lib, g_pck.dead, g_pck.ent, g_pck.n, run, nr, &tl) : NULL; free(run);
    if (!pc_write_atomic(sp, st, txt, tl)) unlink(sp);
    free(txt);
}
// (build 503) When the file was last written this run (or the run started), a write the prewarm's end asks for, and when a write was first put off for the frame's misses
static uint64_t g_main_wrote_ns; static _Atomic int g_save_soon; static uint64_t g_save_put_off_ns;
static _Atomic int g_as_depth;   // (the asynchronous queue's depth, below)
static void save_now(vka_pc_save_mode mode) {
    if (pc_cold_test()) return;   // (DM_VK_PCACHE_COLD: the files stay as the last normal run left them)
    uint64_t t = now_ns();
    uint64_t made = __atomic_load_n(&g_made, __ATOMIC_RELAXED);
    size_t n = 0; void *d = NULL;
    int gen; VkPipelineCache pc = pc_take(&gen);
    const char *path = sv_path(); _Atomic uint64_t *disk = sv_bytes();
    int mapped = 0;
    int big = atomic_load(&g_pc_disk_bytes) >= (128ull << 20);
    int defer_mb = VKA_ENV("DM_VK_PCACHE_DEFER_MB", 0);
    uint64_t defer_bytes = vka_pc_defer_bytes(mode, defer_mb, VKA_ENV("DM_VK_PCACHE_DEFER_PAUSE", 0));
    static int g_compacted_pause;
    int compact_pause = !gen && !g_compacted_pause && (mode != VKA_PC_TIMED || VKA_ENV("DM_VK_PCACHE_COMPACT_TIMED", 1)) &&   // (0: on suspend only. Written in play, a 581 MiB file cost two frames of 183 and 235 ms and 2.9 s of the disk)
                        vka_pc_compact_override(mode, lru_on(), atomic_load(&g_pc_disk_bytes), VKA_ENV("DM_VK_PCACHE_COMPACT_PAUSE_MB", 0));
    int pending = pc && g_pc_path[0] && (made != g_saved_at || compact_pause);
    int deferred = pending && !compact_pause && defer_bytes && (atomic_load(disk) >= defer_bytes || pc_size_of(pc) >= defer_bytes);
    VkResult carry = VK_SUCCESS;
    if (pending && !deferred && gen && g_pc_add) {
        // A failed consolidation left the previous .add as the only saved copy of its entries.
        // Carry them into the new cache before a save can replace that file.
        carry = vk.vkMergePipelineCaches(V.dev, pc, 1, &g_pc_add);
        if (carry == VK_SUCCESS) {
            vk.vkDestroyPipelineCache(V.dev, g_pc_add, NULL);
            g_pc_add = VK_NULL_HANDLE;
            atomic_store(disk, 0);  // Force the next write even if the serialized size matches the old file.
        }
    }
    if (carry != VK_SUCCESS) {
        static _Atomic int logged;
        if (!atomic_exchange(&logged, 1))
            VRED("pipeline cache: previous additions could not be carried forward (%d); keeping their file for the next save", (int)carry);
    } else if (deferred) {
        static _Atomic int logged;
        if (!atomic_exchange(&logged, 1))
            VLOG("pipeline cache: blob writes deferred during play at %d MiB (and suspend, with DM_VK_PCACHE_DEFER_PAUSE=1); prewarm keys are still saved", defer_mb);
    } else if (pending && !gen && ((g_pc_read && big) || lru_on())) {   // (every write of the file's cache with the merge, pc_write_lru)
        // A large file's cache written through a mapping of the file (pc_write_mapped): not a copy of the whole of it in the process's memory each save. Not written when
        // it holds nothing beyond the files it was read from (the prewarm's cache hits count as made)
        // The whole file is written each time (a new file renamed over it): during the run only once DM_VK_PCACHE_MAIN_MIN_MB (default 32) of new pipelines are in, at
        // the run's end and the shader library's check whatever there is. Build 481 (Ocarina of Time, AYN Thor Max, 2026-12-03) wrote its 1.47 GB file 21 times
        // in 46 minutes, about 2.8 s each, about 31 GB to storage for 24 MB of new pipelines: the file's cache is kept for the run when the prewarm leaves records
        // to the frame path (g_pw_skip), so every timed save was this one
        size_t ex = pc_extra(pc); long mn = VKA_ENV("DM_VK_PCACHE_MAIN_MIN_MB", 256);   // (32 before build 489: Ocarina of Time's 1.7 GB file written mid-fight read its swapped-out entries back, a 264 ms freeze on 54,000 major page faults)
        // (build 497: at most a quarter of the file, at least 32 MiB. The 256 MiB was for a 1.7 GB file written whole; with a 147 MB file after build 495's driver
        // started the cache empty, a session's 30 MiB of new pipelines waited for the run's end and were lost when the run did not end cleanly)
        // (build 503: at most a sixteenth of the file, at least 16 MiB; and whatever there is once DM_VK_PCACHE_MAIN_EVERY_S (default 300) have passed since the last
        // write or the run's start, or when the prewarm that went on after the hold is done. A quarter of a 431 MB file was 107 MiB, and a 10-minute session's 37-38 MiB
        // waited for the run's end: builds 501 and 502 both started from the 451,490,717 bytes build 500 wrote, so 501's 5,635 prewarm builds were made again by 502)
        { long fq = (long)(atomic_load(&g_pc_disk_bytes) >> 24); if (fq < 16) fq = 16; if (mn > fq && !getenv("DM_VK_PCACHE_MAIN_MIN_MB")) mn = fq; }
        if (!g_main_wrote_ns) g_main_wrote_ns = t;
        long every = VKA_ENV("DM_VK_PCACHE_MAIN_EVERY_S", 300);
        int due = atomic_load(&g_save_soon) || (every > 0 && t - g_main_wrote_ns >= (uint64_t)every * 1000000000ull);
        // Not while the frame's own misses wait in the asynchronous queue (the driver's cache lock is held while it serializes, and their builds would wait), for at most 60 s
        int busy = mode == VKA_PC_TIMED && atomic_load(&g_as_depth) > 0;
        if (busy && !g_save_put_off_ns) g_save_put_off_ns = t;
        if (busy && t - g_save_put_off_ns >= 60000000000ull) busy = 0;
        if (!ex && !compact_pause) g_saved_at = made;
        else if (busy) {}
        else if (mode == VKA_PC_TIMED && !due && !compact_pause && big && mn > 0 && ex < (size_t)mn << 20) { static _Atomic int k; if (!atomic_exchange(&k, 1)) VLOG("pipeline cache: %.1f MiB of new pipelines kept for the run's end or %ld MiB (DM_VK_PCACHE_MAIN_MIN_MB): the file is %.0f MiB and written whole", ex / 1048576.0, mn, atomic_load(&g_pc_disk_bytes) / 1048576.0); }
        else if (pc_write_lru(pc, g_pc_path, &g_pc_disk_bytes)) {
            if (compact_pause) g_compacted_pause = 1;
            g_saved_at = made; n = (size_t)atomic_load(&g_pc_disk_bytes); g_main_n = n; g_base_q = pc_lru_base(pc, n); mapped = 1;
            g_main_wrote_ns = now_ns(); g_save_put_off_ns = 0; atomic_store(&g_save_soon, 0);
            if (g_add_n) { unlink(g_add_path); g_add_n = 0; g_add_in_main = 1; }   // (the file's cache holds what the .add did)
            pc_write_stamp();
        } else { static _Atomic int k; if (atomic_fetch_add(&k, 1) < 2) VRED("pipeline cache not written to %s (through its mapping)", g_pc_path); }
    }
    else if (pc && g_pc_path[0] && made != g_saved_at && gen && pc_size_unchanged(pc, disk)) g_saved_at = made;   // (the size first: build 470, below)
    else if (pc && g_pc_path[0] && made != g_saved_at && gen && pc_size_of(pc) >= (128ull << 20)) {
        // <file>.add once it is large, through its mapping too (Hokkaido 614578449's point, from fritchii 6a891ecfdd: a save copies the whole cache through memory and
        // pushes the game's pages out). Ocarina of Time's .add held 766 MB in build 468 (AYN Thor Max, 2026-12-01) and each save copied it into the heap, 0.5-3 s on
        // this thread, six times in 13 minutes, three of them writing nothing; swap ended 3 GB used of 4
        if (pc_write_mapped(pc, path, disk)) { g_saved_at = made; n = (size_t)atomic_load(disk); mapped = 1; pc_write_stamp(); }
        else { static _Atomic int k; if (atomic_fetch_add(&k, 1) < 2) VRED("pipeline cache not written to %s (through its mapping)", path); }
    }
    else if (pc && g_pc_path[0] && made != g_saved_at) {
        // The cache grows between the size query and the copy while prewarm and optimizer threads add pipelines: the copy then answers VK_INCOMPLETE with a partial
        // blob. Tried up to 3 times with a quarter more room; only a complete copy (VK_SUCCESS) is written
        VkResult gr = VK_INCOMPLETE;
        for (int tr = 0; tr < 3 && gr == VK_INCOMPLETE; tr++) {
            size_t q = 0; if (vk.vkGetPipelineCacheData(V.dev, pc, &q, NULL) || !q) { gr = VK_ERROR_UNKNOWN; break; }
            n = tr ? q + q / 4 : q; free(d); d = malloc(n); if (!d) { gr = VK_ERROR_OUT_OF_HOST_MEMORY; break; }
            gr = vk.vkGetPipelineCacheData(V.dev, pc, &n, d);
        }
        if (gr != VK_SUCCESS) { free(d); d = NULL; n = 0; static _Atomic int k; if (atomic_fetch_add(&k, 1) < 4) VRED("pipeline cache not saved: vkGetPipelineCacheData %d after 3 tries (pipelines being added meanwhile); the next save tries again", (int)gr); }
        if (d) {
            char tmp[1200]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
            int same = pc_matches_disk(d, n);
            if (same || pc_write_atomic(path, tmp, d, n)) {
                g_saved_at = made;
                atomic_store(disk, n);
                if (!gen) { g_main_n = n; g_base_q = n; if (g_add_n) { unlink(g_add_path); g_add_n = 0; g_add_in_main = 1; } }   // (the file's cache holds what the .add did)
                pc_write_stamp();   // (after the file it stands for)
                if (same) { free(d); d = NULL; n = 0; }
            }
            else { static _Atomic int k; if (atomic_fetch_add(&k, 1) < 2) VRED("pipeline cache not written to %s", path); free(d); d = NULL; n = 0; }   // (the copy is freed: it was dropped unfreed)
        }
    }
    pc_give(gen);
    int keys = pw_save();
    uint64_t dt = now_ns() - t; atomic_fetch_add(&g_save_ns_total, dt);
    if (deferred && (keys > 0 || mode == VKA_PC_PAUSE)) VLOG("pipeline cache: blob deferred%s, prewarm list %d keys (%zu used by this run), %.0f ms",
                                                           mode == VKA_PC_PAUSE ? " on suspend" : "", keys, g_pw_usetn, dt / 1e6);
    else if (carry != VK_SUCCESS) VLOG("pipeline cache: previous additions kept, prewarm list %d keys, %.0f ms", keys, dt / 1e6);
    else if (!d && !mapped && keys > 0) VLOG("pipeline cache: nothing new for %s (%llu pipelines made this run, all from it), prewarm list %d keys (%zu of them used by this run's draws, written last), %.0f ms (on the saver thread)", g_pc_path[0] ? path : "(none)",
                                        (unsigned long long)made, keys, g_pw_usetn, dt / 1e6);
    else if (d || mapped || keys > 0) VLOG("pipeline cache: %zu bytes written to %s%s (%llu pipelines made this run), prewarm list %d keys (%zu of them used by this run's draws, written last), %.0f ms (on the saver thread)", n, g_pc_path[0] ? path : "(none)", mapped ? " through its mapping" : "",
                            (unsigned long long)made, keys, g_pw_usetn, dt / 1e6);
    free(d);
}
// Memory of this process, MiB: /proc/self/status's RssAnon and VmSwap, KGSL's GPU memory of this pid (mapped + unmapped); -1 where unreadable
static long st_mb(const char *key) {
    FILE *f = fopen("/proc/self/status", "r"); if (!f) return -1;
    char l[256]; long kb = -1; size_t k = strlen(key);
    while (fgets(l, sizeof l, f)) if (!strncmp(l, key, k)) { kb = strtol(l + k, NULL, 10); break; }
    fclose(f);
    return kb < 0 ? -1 : kb / 1024;
}
static long gpu_mb(void) {
    long t = 0; char p[128];
    for (int i = 0; i < 2; i++) {
        snprintf(p, sizeof p, "/sys/class/kgsl/kgsl/proc/%d/gpumem_%s", (int)getpid(), i ? "unmapped" : "mapped");
        FILE *f = fopen(p, "r"); long long b = -1; if (f) { if (fscanf(f, "%lld", &b) != 1) b = -1; fclose(f); }
        if (b < 0) return -1; t += (long)(b >> 20);
    }
    return t;
}
// The file's cache written into the file through a shared mapping of it (pages of the page cache, written back and dropped, not a copy in the process's memory). 1 when written
static int pc_write_mapped(VkPipelineCache pc, const char *path, _Atomic uint64_t *disk) {
    char tmp[1200]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    int fd = open(tmp, O_RDWR | O_CREAT | O_TRUNC | O_CLOEXEC, 0600), ok = 0;
    if (fd < 0) return 0;
    size_t n = 0;
    for (int tr = 0; tr < 3 && !ok; tr++) {   // (pipelines added between the size query and the copy: VK_INCOMPLETE, tried again with a quarter more room)
        size_t q = 0; if (vk.vkGetPipelineCacheData(V.dev, pc, &q, NULL) || q <= 32) break;
        q += q / 4;
        if (ftruncate(fd, (off_t)q)) break;
        void *m = mmap(NULL, q, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
        if (m == MAP_FAILED) break;
        n = q; VkResult r = vk.vkGetPipelineCacheData(V.dev, pc, &n, m);
        ok = r == VK_SUCCESS && !msync(m, n, MS_SYNC);
        munmap(m, q);
        if (r != VK_SUCCESS && r != VK_INCOMPLETE) break;
    }
    if (ok) ok = !ftruncate(fd, (off_t)n) && !fdatasync(fd);
    posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED);
    close(fd);
    if (ok && !rename(tmp, path)) { atomic_store(disk, n); return 1; }
    unlink(tmp);
    return 0;
}
// ---------- The cache file as a least-recently-used cache (build 496; vka_pcmerge.h) ----------
// Each write of the cache file is merged: what the run's pipelines hold now (the driver's used-only switch, pc_used_only), and from the files the cache was read from (the
// file, its .add) each entry used within the last DM_VK_PCACHE_KEEP_RUNS starts (default 30) or DM_VK_PCACHE_KEEP_DAYS days (default 30), its last use in <file>.age.
// Before it every write was the whole cache: everything it was read from plus what the run made, never anything less, and Ocarina of Time's file reached 1.9 GB (about
// 20,800 shaders, AYN Thor Max, 2026-12-04) with the shaders of earlier shader libraries and the parts of linked pipelines the optimizer replaced, all loaded at each start
// (docs/reference/memory.md "A pipeline cache file that only grew"). Build 495 wrote only what the pipelines held, and only after a prewarm that made every record: with
// records left to the frame path (DM_VK_PREWARM_RECENT, the boot hold) that never happened, and every later save would write the rest back. DM_VK_PCACHE_COMPACT=0:
// the whole cache, as before. The age table's entries start at the run that first writes them, so nothing leaves the file for the first 30 starts and 30 days
static vkpc_age *g_age; static size_t g_nage; static uint32_t g_run, g_day; static int g_lru = -1;
static int lru_on(void) { if (g_lru < 0) g_lru = VKA_ENV("DM_VK_PCACHE_COMPACT", 1) != 0; return g_lru; }
static void age_load(void) {   // (pc_open_once: the age table, and this run's number one past the last)
    char ap[1200]; snprintf(ap, sizeof ap, "%s.age", g_pc_path);
    size_t an = 0; void *ad = g_pc_path[0] ? pc_map(ap, &an) : NULL; uint32_t r = 0;
    if (ad) vkpc_age_parse(ad, an, &r, &g_age, &g_nage);
    pc_unmap(ap, ad, an);
    g_run = r + 1; g_day = (uint32_t)(time(NULL) / 86400);
    if (g_pc_path[0]) { char lp[1300]; snprintf(lp, sizeof lp, "%s.x", g_pc_path); unlink(lp); snprintf(lp, sizeof lp, "%s.lru.tmp", g_pc_path); unlink(lp); }   // (a write cut short)
}
typedef struct { int fd; uint8_t *b; size_t n, cap; int bad; } lru_out;
static int lru_put(void *ctx, const void *p, size_t n) {
    lru_out *o = ctx; if (o->bad) return 0;
    while (n) {
        if (o->n == o->cap) { size_t w = 0; while (w < o->n) { ssize_t k = write(o->fd, o->b + w, o->n - w); if (k <= 0) { if (k < 0 && errno == EINTR) continue; o->bad = 1; return 0; } w += (size_t)k; } o->n = 0; }
        size_t c = o->cap - o->n < n ? o->cap - o->n : n; memcpy(o->b + o->n, p, c); o->n += c; p = (const uint8_t *)p + c; n -= c;
    }
    return 1;
}
static int age_write(const vkpc_age *a, size_t n) {
    char ap[1200], tmp[1300]; snprintf(ap, sizeof ap, "%s.age", g_pc_path); snprintf(tmp, sizeof tmp, "%s.tmp", ap);
    size_t len = 16 + n * sizeof *a; uint8_t *b = malloc(len); if (!b) return 0;
    uint32_t h[2] = {g_run, (uint32_t)n}; memcpy(b, VKPC_AGE_MAGIC, 8); memcpy(b + 8, h, 8); if (n) memcpy(b + 16, a, n * sizeof *a);
    int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600), ok = fd >= 0;
    for (size_t w = 0; ok && w < len;) { ssize_t k = write(fd, b + w, len - w); if (k > 0) w += (size_t)k; else if (k < 0 && errno == EINTR) continue; else ok = 0; }
    free(b);
    if (fd >= 0) { ok = ok && !fdatasync(fd); close(fd); }
    if (ok && !rename(tmp, ap)) return 1;
    unlink(tmp); return 0;
}
// The file's write (under g_save_mu, as every write of it): merged as above; when the merge cannot be made (a write or a mapping failed), the whole cache as before. 1: written
static int pc_write_lru(VkPipelineCache pc, const char *path, _Atomic uint64_t *disk) {
    if (!lru_on()) return pc_write_mapped(pc, path, disk);
    uint64_t t0 = now_ns();
    char xp[1200], tmp[1300]; snprintf(xp, sizeof xp, "%s.x", path); snprintf(tmp, sizeof tmp, "%s.lru.tmp", path);
    _Atomic uint64_t xb = 0;
    pc_used_only(1); int ok = pc_write_mapped(pc, xp, &xb); pc_used_only(0);   // what is in use now: a file of its own, mapped below (not a copy in the heap)
    size_t xn = 0, bn[2] = {0, 0}; void *x = ok ? pc_map(xp, &xn) : NULL, *bm[2] = {NULL, NULL}; const char *bp[2] = {path, g_add_path};
    // The bases: the files the cache was read from, as they are now (this run's earlier writes are in the file). One that cannot be mapped: the whole cache written instead
    // (a base left out would lose every entry of it no pipeline holds now)
    int nb = 0, need = !!g_main_n + !!(g_add_n && g_add_path[0]);
    if (x && g_main_n) { bm[nb] = pc_map(path, &bn[nb]); if (bm[nb]) nb++; }
    if (x && g_add_n && g_add_path[0]) { bm[nb] = pc_map(g_add_path, &bn[nb]); if (bm[nb]) { bp[nb] = g_add_path; nb++; } }
    if (x && nb < need) { ok = 0; pc_unmap(xp, x, xn); x = NULL; }
    vkpc_age *na = NULL; size_t nna = 0; vkpc_stats st; memset(&st, 0, sizeof st); int merged = 0;
    if (x) {
        int fd = open(tmp, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600);
        lru_out o = {fd, malloc(1 << 20), 0, 1 << 20, 0};
        int kr = VKA_ENV("DM_VK_PCACHE_KEEP_RUNS", 30), kd = VKA_ENV("DM_VK_PCACHE_KEEP_DAYS", 30);
        if (fd >= 0 && o.b) {
            const uint8_t *bb[2] = {bm[0], bm[1]};
            merged = vkpc_merge(x, xn, bb, bn, nb, g_age, g_nage, g_run, g_day, kr > 0 ? (uint32_t)kr : 0, kd > 0 ? (uint32_t)kd : 0, lru_put, &o, &na, &nna, &st);
            if (merged && o.n) { size_t w = 0; while (w < o.n) { ssize_t k = write(fd, o.b + w, o.n - w); if (k <= 0) { if (k < 0 && errno == EINTR) continue; o.bad = 1; break; } w += (size_t)k; } }
            merged = merged && !o.bad && !fdatasync(fd);
        }
        if (fd >= 0) { posix_fadvise(fd, 0, 0, POSIX_FADV_DONTNEED); close(fd); }
        free(o.b);
        if (merged && rename(tmp, path)) merged = 0;
        if (!merged) { unlink(tmp); free(na); na = NULL; }
    }
    for (int b = 0; b < nb; b++) pc_unmap(bp[b], bm[b], bn[b]);
    pc_unmap(xp, x, xn); unlink(xp);
    if (!merged) {
        static _Atomic int k; if (atomic_fetch_add(&k, 1) < 2) VRED("pipeline cache: the merged write of %s failed (%s): the whole cache written instead", path, ok ? "the merge" : "what is in use, or a file it was read from");
        return pc_write_mapped(pc, path, disk);
    }
    atomic_store(disk, st.out_bytes);
    if (age_write(na, nna)) { free(g_age); g_age = na; g_nage = nna; } else free(na);
    VLOG("pipeline cache: %.1f MiB written to %s: %zu entries in use now (%.1f MiB), %zu kept from the file (%.1f MiB), %zu not used for %d starts and %d days left out (%.1f MiB); run %u, %.0f ms",
         st.out_bytes / 1048576.0, path, st.x_n, st.x_bytes / 1048576.0, st.kept_n, st.kept_bytes / 1048576.0, st.old_n, (int)VKA_ENV("DM_VK_PCACHE_KEEP_RUNS", 30),
         (int)VKA_ENV("DM_VK_PCACHE_KEEP_DAYS", 30), st.old_bytes / 1048576.0, (unsigned)g_run, (now_ns() - t0) / 1e6);
    // (2026-12-12) The ages, to choose DM_VK_PCACHE_KEEP_RUNS from data: the file is read whole at every start and held for the run (the file's cache kept while records
    // are left to the frame path), so its size is memory (Ocarina of Time on the AYN Thor Max: 512 MB at build 590, 674 MB a day later, nothing left out under 12 starts
    // and 7 days). "back" is cumulative over the run's writes (an entry counts at the first write that finds it in use: later writes see this run's age)
    static size_t bk_n[5], bk_b[5]; for (int i = 0; i < 5; i++) { bk_n[i] += st.back_n[i]; bk_b[i] += st.back_bytes[i]; }
    VLOG("pipeline cache ages (starts since last use 1-3 / 4-6 / 7-12 / 13-30 / 31+): kept from the file %zu / %zu / %zu / %zu / %zu entries (%.0f / %.0f / %.0f / %.0f / %.0f MiB); "
         "used again this run after that many starts unused %zu / %zu / %zu / %zu / %zu (%.0f / %.0f / %.0f / %.0f / %.0f MiB)",
         st.kept_age_n[0], st.kept_age_n[1], st.kept_age_n[2], st.kept_age_n[3], st.kept_age_n[4],
         st.kept_age_bytes[0] / 1048576.0, st.kept_age_bytes[1] / 1048576.0, st.kept_age_bytes[2] / 1048576.0, st.kept_age_bytes[3] / 1048576.0, st.kept_age_bytes[4] / 1048576.0,
         bk_n[0], bk_n[1], bk_n[2], bk_n[3], bk_n[4], bk_b[0] / 1048576.0, bk_b[1] / 1048576.0, bk_b[2] / 1048576.0, bk_b[3] / 1048576.0, bk_b[4] / 1048576.0);
    return 1;
}
// The base pc_extra measures new pipelines from after a write: the cache's own size then (it holds more than the merged file: what no pipeline holds now), else the file's
static size_t pc_lru_base(VkPipelineCache pc, size_t written) { size_t q = lru_on() ? pc_size_of(pc) : 0; return q ? q : written; }
// After the prewarm (pw_main's last thread): new pipelines go to their own cache, and the file's cache is destroyed (g_pcs, DM_VK_PCACHE_SPLIT). The file's cache is
// written to the file first when it holds what the file and <file>.add do not: pipelines made since the last save (the prewarm's compiles), or a large .add merged in
static void pc_split(void) {
    if (!g_pc_read || !g_add_path[0]) return;
    uint64_t t0 = now_ns();
    long a0 = st_mb("RssAnon:"), s0 = st_mb("VmSwap:"), q0 = gpu_mb();
    pthread_mutex_lock(&g_save_mu);
    if (atomic_load(&g_pc_gen)) {
        pthread_mutex_unlock(&g_save_mu);
        return;
    }
    VkPipelineCache old = g_pcs[0], keep = g_add_in_main ? VK_NULL_HANDLE : g_pc_add;
    size_t unsaved = pc_extra(old);
    // As soon as the prewarm is done (DM_VK_PCACHE_SPLIT=2), what it compiled is written into the file first; at a memory warning not (a write of the whole file then
    // would add its pages to the pressure): those pipelines are made again by the next run's prewarm
    int rewrite = g_split_mode == 2 && unsaved && !vka_mem_trim_active();
    if (rewrite) keep = VK_NULL_HANDLE;   // (what the .add held is in the file's cache, which is written to the file below)
    VkPipelineCache nb = keep;
    if (!nb) {
        VkPipelineCacheCreateInfo ci = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
        if (vk.vkCreatePipelineCache(V.dev, &ci, NULL, &nb)) { pthread_mutex_unlock(&g_save_mu); VRED("pipeline cache: no second cache (vkCreatePipelineCache): the file's is kept for the run"); return; }
    }
    // Saves wait until the split has dealt with the previous .add. The LRU merge still needs to read it.
    g_pcs[1] = nb; g_pc = nb; atomic_store(&g_pc_gen, 1);
    uint64_t tw = now_ns();
    while (atomic_load(&g_pc_use[0])) { struct timespec ts = {0, 2000000}; nanosleep(&ts, NULL); }   // the creates that hold the file's cache end
    double wait_ms = (now_ns() - tw) / 1e6;
    int wrote = 0;
    if (rewrite) {
        wrote = pc_write_lru(old, g_pc_path, &g_pc_disk_bytes);
        if (wrote) {
            g_main_n = atomic_load(&g_pc_disk_bytes);
            g_base_q = pc_lru_base(old, g_main_n);
            if (g_add_n) {
                unlink(g_add_path);
                g_add_n = 0;
            }
            atomic_store(&g_add_disk_bytes, 0);
            pc_write_stamp();
        }
    }
    if (keep == g_pc_add || wrote || g_add_in_main) {
        if (g_pc_add && g_pc_add != nb) vk.vkDestroyPipelineCache(V.dev, g_pc_add, NULL);
        g_pc_add = VK_NULL_HANDLE;
    }
    size_t main_n = g_main_n;
    pthread_mutex_unlock(&g_save_mu);
    if (rewrite && !wrote) VRED("pipeline cache: the file's cache could not be written to %s before it was let go: the pipelines made since the last save are made again next run", g_pc_path);
    vk.vkDestroyPipelineCache(V.dev, old, NULL);
    long a1 = st_mb("RssAnon:"), s1 = st_mb("VmSwap:"), q1 = gpu_mb();
    char un[160] = ""; if (unsaved && !wrote) snprintf(un, sizeof un, "; %.1f MiB of pipelines made since its last save are not in the file (the next prewarm makes them)", unsaved / 1048576.0);
    VLOG("pipeline cache: the file's cache (%zu MiB read) let go %s, new pipelines go to %s%s; process memory %ld -> %ld MiB resident, %ld -> %ld MiB in swap, GPU %ld -> %ld MiB%s%s "
         "(%.0f ms, %.0f of them waiting for creates; DM_VK_PCACHE_SPLIT=0: one cache for the run)", main_n >> 20, g_split_mode == 2 ? "after the prewarm" : "at Android's memory warning",
         g_add_path, keep ? " (with what it held)" : "", a0, a1, s0, s1, q0, q1, wrote ? "; the file written from it first" : "", un, (now_ns() - t0) / 1e6, wait_ms);
}
static void *saver_main(void *a) {
    (void)a; pthread_setname_np(pthread_self(), "vk-pcache"); vka_fp_host("vk-pcache");
    for (;;) {
        pthread_mutex_lock(&g_sv_mu); while (!g_sv_want) pthread_cond_wait(&g_sv_cv, &g_sv_mu); int want = g_sv_want; g_sv_want = 0; pthread_mutex_unlock(&g_sv_mu);
        if (want & 2) pc_split();   // (vka_mem_trim: the file's cache let go)
        if (want & 4) { pthread_mutex_lock(&g_save_mu); save_now(VKA_PC_PAUSE); pthread_mutex_unlock(&g_save_mu); }
        else if (want & 1) { pthread_mutex_lock(&g_save_mu); save_now(VKA_PC_TIMED); pthread_mutex_unlock(&g_save_mu); }
    }
    return NULL;
}
// From the replay thread at each submission, and after a pipeline that took over 1 s on the frame path (a cold first 3D frame is one submission of a minute or more of
// pipelines, and a run stopped in it saved none of them, so every run started cold again: Ocarina of Time, 2026-11-08): a save is due DM_VK_PCACHE_SAVE_S seconds (default
// 20) after the last one when pipelines were made since; it runs on the saver thread. force 1 (the end of the run, the shader library check): now, on the caller's thread.
// force 2 (a pipeline that took over 1 s): due DM_VK_PCACHE_SAVE_SLOW_S (default 3) after the last save, on the saver thread. With the 20 s rule a slow one made in the last
// 20 s of a run was lost when the process was stopped or killed, and the next run made it again on the frame path: Ocarina of Time's compute pipeline 3d0d6d61bb9076e7,
// 3.1 s in run p-sys1 five seconds after its last save, 2.3 s again in the warm run after it (2026-11-08)
void vka_pso_save(int force) {
    if (!g_pc) return;
    uint64_t t = now_ns();
    if (g_split_mode == 2 && g_pc_read && !g_pw_skip && !atomic_load(&g_pc_gen) && !atomic_load(&g_pw_over) && !atomic_load(&g_split_req)) {   // (g_prep_over_ns; the cache kept when records are left to the frame path)
        uint64_t pe = atomic_load(&g_prep_over_ns); int wait_s = VKA_ENV("DM_VK_PCACHE_SPLIT_WAIT_S", 60);
        if (pe && t > pe && t - pe >= (uint64_t)(wait_s > 0 ? wait_s : 0) * 1000000000ull && !atomic_exchange(&g_split_req, 1)) {
            VLOG("pipeline cache: the prewarm has not finished %d s after the boot hold (%u of %u records taken; it waits while the memory maps are high or Android warns): the "
                 "file's cache is let go now, and a record it leaves is made when the game meets it", wait_s, (unsigned)atomic_load(&g_pw_seen), prep_total());
            split_request();
        }
    }
    if (force != 1) {
        if (__atomic_load_n(&g_made, __ATOMIC_RELAXED) == g_saved_at) return;
        if (!force && vka_pso_image_burst_active()) return;
        // Android's memory warning (vka_mem_trim): a save copies the whole cache (vkGetPipelineCacheData) and writes it, hundreds of MB; it waits until the warning ends
        if (vka_mem_trim_active()) return;
        // A large cache (128 MiB or more) is saved at most every 120 s, a slow pipeline's urgent save every 60 s: Ocarina of Time's 360 MB file saved every 20 s
        // was followed by Android's RUNNING_CRITICAL warning each time (AYN Thor, 2026-11-25)
        int strong = VKA_ENV("DM_VK_RAM_SAVER", 0) >= 2, large = atomic_load(sv_bytes()) >= (128ull << 20);
        int normal = VKA_ENV("DM_VK_PCACHE_SAVE_S", 0), urgent = VKA_ENV("DM_VK_PCACHE_SAVE_SLOW_S", 0);
        if (!normal) normal = large ? 120 : strong ? 60 : 20;
        if (!urgent) urgent = large ? 60 : 3;
        int s = force == 2 ? urgent : normal;
        if (s < 1) s = 1;
        uint64_t last = atomic_load(&g_save_ns);   // (claimed with a compare-and-swap: the prewarm threads call this too while the boot hold runs, several at once)
        if (t <= last || t - last < (uint64_t)s * 1000000000ull ||
            !atomic_compare_exchange_strong(&g_save_ns, &last, t)) return;
        // A timed save waits for MemAvailable of the cache once more (twice where it is copied: one under 128 MiB) and DM_VK_PCACHE_SAVE_HEADROOM_MB (default 512) beside
        // it (Hokkaido 614578449: twice the cache and 512 MiB on Android); the run's end and the shader library's check save as before. Tried again at the next interval
        uint64_t sz = atomic_load(sv_bytes()), av = mem_avail_mb(), hr = (uint64_t)VKA_ENV("DM_VK_PCACHE_SAVE_HEADROOM_MB", 512);
        uint64_t need = ((sz >= (128ull << 20) ? sz : 2 * sz) >> 20) + hr;
        if (av && av < need) {
            static _Atomic int k; int c = atomic_fetch_add(&k, 1);
            if (c < 4 || !(c & (c - 1))) VLOG("pipeline cache: a timed save put off: MemAvailable %llu MiB, under %llu (the cache %llu MiB, headroom %llu; %d put off so far)",
                                            (unsigned long long)av, (unsigned long long)need, (unsigned long long)(sz >> 20), (unsigned long long)hr, c + 1);
            return;
        }
        if (g_sv_up) { pthread_mutex_lock(&g_sv_mu); g_sv_want |= 1; pthread_cond_signal(&g_sv_cv); pthread_mutex_unlock(&g_sv_mu); return; }
    }
    atomic_store(&g_save_ns, t);
    pthread_mutex_lock(&g_save_mu); save_now(force == 1 ? VKA_PC_FINAL : VKA_PC_TIMED); pthread_mutex_unlock(&g_save_mu);
}
void vka_pso_save_pause(void) {
    if (!g_pc) return;
    atomic_store(&g_save_ns, now_ns());
    pthread_mutex_lock(&g_save_mu);
    save_now(VKA_PC_PAUSE);
    pthread_mutex_unlock(&g_save_mu);
}
void vka_pso_save_pause_async(void) {
    if (!g_pc || !g_sv_up) return;
    atomic_store(&g_save_ns, now_ns());
    pthread_mutex_lock(&g_sv_mu);
    g_sv_want |= 4;
    pthread_cond_signal(&g_sv_cv);
    pthread_mutex_unlock(&g_sv_mu);
}
void vka_gpl_line(char *out, size_t n);
void vka_pso_async_line(char *out, size_t n);
void mtl_pso_line(char *out, size_t n) {
    if (!n) return;
    int k = snprintf(out, n, "%llu graphics + %llu compute pipelines (%llu failed, %llu compute (program, layout) pairs not made for shared memory, %llu on the frame path), %llu set layouts, %.0f ms creating", (unsigned long long)g_ngfx, (unsigned long long)g_ncs,
                     (unsigned long long)g_nfail, (unsigned long long)g_ncs_over, (unsigned long long)g_frame_made, (unsigned long long)g_nlayouts, g_create_ms);
    if (V.gpl && k > 0 && (size_t)k + 3 < n) { memcpy(out + k, "; ", 3); vka_gpl_line(out + k + 2, n - (size_t)k - 2); }
    size_t o = strlen(out); char a[200]; vka_pso_async_line(a, sizeof a);
    if (a[0] && o + 2 < n) snprintf(out + o, n - o, "; %s", a);    if (vka_shader_rel_on()) {   // DM_VK_MOD_RELEASE: what it gave back (vka_shader.c "Modules only while a pipeline is built")
        uint64_t rs, rm, rr; vka_shader_rel_stats(&rs, &rm, &rr); o = strlen(out);
        if (o + 2 < n) snprintf(out + o, n - o, "; shader modules given back %llu times (%llu modules), %llu base modules made again", (unsigned long long)rs, (unsigned long long)rm, (unsigned long long)rr);
    }
}

// The long-frame log's counters (hle_nvn.c): pipelines made on the frame path and the time it took, cumulative (it takes each frame's difference). Background and prewarm
// pipelines are not the frame's. Shader modules are made with the shader (vka_shader_make), not counted here
void mtl_create_stats(uint64_t *lib, uint64_t *pso) { pthread_mutex_lock(&g_mu); if (lib) *lib = 0; if (pso) *pso = g_frame_made; pthread_mutex_unlock(&g_mu); }
void mtl_create_ns(uint64_t *lib_ns, uint64_t *pso_ns) { pthread_mutex_lock(&g_mu); if (lib_ns) *lib_ns = 0; if (pso_ns) *pso_ns = g_create_ns; pthread_mutex_unlock(&g_mu); }
// "draws with a hybrid pipeline" of the [longframe] line: on Android, draws recorded with a fast-linked GPL pipeline (before its optimized one took its place); made = pipelines
// linked. (The Mac's hybrid pipelines are its pulling stand-ins; this stub returned 0 on Android until 2026-11-03, whatever GPL did)
static uint64_t g_nlinked_pub;
void mtl_hybrid_stats(uint64_t *draws, uint64_t *made, uint64_t *none) { if (draws) *draws = atomic_load(&g_hy_draws); if (made) *made = __atomic_load_n(&g_nlinked_pub, __ATOMIC_RELAXED); if (none) *none = 0; }
// Pipeline-side attribution for the [longframe] line (vka_extra.c): the saver's time, the frame path's waits for a prewarm thread making the same pipeline
void vka_pso_waits(uint64_t *save_ns, uint64_t *pw_wait_ns) { if (save_ns) *save_ns = atomic_load(&g_save_ns_total); if (pw_wait_ns) *pw_wait_ns = atomic_load(&g_pw_wait_ns); }

// ---------- Graphics pipelines ----------
// The map's value: the pipeline (VK_NULL_HANDLE = failed, its draws skipped), whether it is a fast-linked one, and whether a thread is still making it (busy: the frame path
// waits for that thread instead of making it a second time). p and linked change in place when the optimized pipeline replaces the linked one
typedef struct gval { VkPipeline p; uint8_t linked, busy, pw, used; pid_t tid; uint64_t pwh; } gval;   // pw, tid: a prewarm thread is making it (busy), that thread (busy_wait); pwh: its record's hash (made by the prewarm), used: a draw has used it (pw_mark_used)
typedef struct { vka_shader *sh[VKA_NSTAGE]; VkPipelineLayout layout; vka_gkey k; } gkey_full;   // (sh[5], compute, stays NULL)
static kmap g_gfx = {.klen = sizeof(gkey_full)};
static pthread_cond_t g_busy_cv = PTHREAD_COND_INITIALIZER;
// The create info of a graphics pipeline, built in place (its members point at one another): the whole pipeline and each stage library take their parts from it
typedef struct {
    VkPipelineShaderStageCreateInfo ss[5]; uint32_t ns; VkPipelineShaderStageRequiredSubgroupSizeCreateInfo rsg[5];
    VkBool32 gl_true; uint32_t afunc; VkSpecializationMapEntry me, ae; VkSpecializationInfo spec, aspec;
    VkVertexInputBindingDescription vb[33]; VkVertexInputAttributeDescription va[32]; VkVertexInputBindingDivisorDescription vd[33];
    VkPipelineVertexInputDivisorStateCreateInfo vds; VkPipelineVertexInputStateCreateInfo vi; VkPipelineInputAssemblyStateCreateInfo ia; VkPipelineTessellationStateCreateInfo ts; VkPipelineTessellationDomainOriginStateCreateInfo tdo;
    VkPipelineViewportStateCreateInfo vp; VkPipelineRasterizationStateCreateInfo rs; VkPipelineMultisampleStateCreateInfo ms; VkPipelineDepthStencilStateCreateInfo ds;
    VkPipelineColorBlendAttachmentState cb[8]; VkPipelineColorBlendStateCreateInfo bs; VkDynamicState dyn[24]; VkPipelineDynamicStateCreateInfo dy;
    VkFormat cf[8]; VkPipelineRenderingCreateInfo ri; VkGraphicsPipelineCreateInfo ci; int tess, mesh;   // mesh: a task / mesh pipeline (pstate_fill)
    VkDescriptorSetLayout set0;   // the layout's set 0 (the library probe's independent-sets layout)
    vka_shader *sh[VKA_NSTAGE];
    int pinned;   // pstate_fill holds sh's modules until pstate_free (vka_shader_pin; DM_VK_MOD_RELEASE gives them back at the last unpin)
} pstate;
// A pstate's end: its shaders' hold let go (P from calloc, so one pstate_fill never ran on has pinned 0)
static void pstate_free(pstate *P) { if (P && P->pinned) vka_shader_unpin(P->sh, VKA_NSTAGE); free(P); }

// A VkFormat's class for colour outputs: 1 UINT, 2 SINT, 0 the rest (float, normalized, scaled)
static int vkf_int_class(uint32_t f) {
    static const uint16_t u[] = {13, 20, 27, 34, 41, 48, 55, 62, 68, 74, 81, 88, 95, 98, 101, 104, 107, 110, 113, 116, 119};
    for (size_t i = 0; i < sizeof u / sizeof *u; i++) { if (f == u[i]) return 1; if (f == u[i] + 1u) return 2; }
    return 0;
}
// VKA_FS_RETYPE: the pixel shader's float outputs (fout_types) that it writes (fout_mask) into UINT / SINT attachments of the key: retyped in its module (vka_shader_fout_module)
static void fout_masks(const vka_shader *fs, const vka_gkey *k, uint32_t *um, uint32_t *sm) {
    *um = *sm = 0;
    for (uint32_t i = 0; i < k->ncolor && i < 8; i++) {
        int c = vkf_int_class(k->cfmt[i]);
        if (c && (fs->e->fout_mask >> i & 1) && (fs->e->fout_types >> (2 * i) & 3) == DMSH_VK_TYPE_FLOAT) { if (c == 1) *um |= 1u << i; else *sm |= 1u << i; }
    }
}
// 0 = a stage's module is missing (logged by vka_shader_module)
static int pstate_fill(pstate *P, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k) {
    memset(P, 0, sizeof *P);
    memcpy(P->sh, sh, sizeof P->sh);
    vka_shader_pin(P->sh, VKA_NSTAGE); P->pinned = 1;   // (before any module is fetched; let go in pstate_free, also after a 0)
    // Stages: vertex, tess control, tess evaluation, geometry, fragment; the GL depth constant on the last of the first four. A mesh pipeline (NVN2 task and mesh programs,
    // nvnCommandBufferDrawMeshTasks): task (optional), mesh, fragment, the GL depth constant on the mesh stage; it has no vertex input or input assembly state
    static const int ovtx[5] = {0, 3, 4, 2, 1}, omesh[5] = {6, 7, 1, -1, -1};
    const int mesh = sh[7] != NULL, *order = mesh ? omesh : ovtx, nord = mesh ? 3 : 5;
    int last_pre = -1;
    for (int i = 0; i < nord - 1; i++) if (sh[order[i]]) last_pre = order[i];
    P->gl_true = VK_TRUE; P->me = (VkSpecializationMapEntry){DMSH_VK_SPEC_GL_DEPTH, 0, sizeof(VkBool32)}; P->spec = (VkSpecializationInfo){1, &P->me, sizeof P->gl_true, &P->gl_true};
    P->afunc = k->alpha_func; P->ae = (VkSpecializationMapEntry){DMSH_VK_SPEC_ALPHA_FUNC, 0, sizeof(uint32_t)};   // the alpha test's function on an F_ALPHA_TEST pixel shader
    P->aspec = (VkSpecializationInfo){1, &P->ae, sizeof P->afunc, &P->afunc};
    const int fv = k->fs_variant & ~VKA_FS_PFB_PLAIN, plain = (k->fs_variant & VKA_FS_PFB_PLAIN) != 0;   // (the flag: DM_VK_POOL_FB_SAMPLE's frames off, vka_draw.c)
    for (int i = 0; i < nord; i++) {
        vka_shader *s = sh[order[i]]; if (!s) continue;
        int fs = order[i] == 1, gl = k->gl_depth && order[i] == last_pre && (s->e->flags & DMSH_VK_F_GL_DEPTH);
        uint32_t fu = 0, fsm = 0; if (fs && fv == VKA_FS_RETYPE) fout_masks(s, k, &fu, &fsm);
        VkShaderModule mod = order[i] == 0 && (k->vin_u | k->vin_s) ? vka_shader_vin_module(s, k->vin_u, k->vin_s) : order[i] == 2 && k->gs_fx ? vka_shader_gs_module(s)
                           : fs && fv == VKA_FS_RETYPE ? (fu | fsm ? vka_shader_fout_module(s, fu, fsm) : vka_shader_module(s, DMSH_VK_MOD_BASE))
                           : vka_shader_module(s, fs ? fv : DMSH_VK_MOD_BASE);
        if (!mod && order[i] == 2 && k->gs_fx) mod = vka_shader_module(s, DMSH_VK_MOD_BASE);   // no module with the claim (logged): the shader as it is
        if (mod && order[i] == 2 && sh[1]) {   // the pixel shader's inputs the geometry shader does not write, added (vka_shader_gs_link_module); none: the module above
            VkShaderModule lm = vka_shader_gs_link_module(s, sh[0], sh[1], k->gs_fx && mod == vka_shader_gs_module(s));
            if (lm) mod = lm;
        }
        if (!mod) return 0;
        // A task or mesh module that reads its subgroup lanes, with its specialization constants folded in instead of VkSpecializationInfo (vka_shader_spec_module)
        VkShaderModule frz = order[i] >= 6 ? vka_shader_spec_module(s, gl) : VK_NULL_HANDLE;
        if (frz) mod = frz;
        // Float textures and images bound to integer texture views (vka_draw.c tex_masks): the module above with them retyped (vka_shader_tex_module); not with the geometry claim
        int rg = vka_shader_tex_range(s);
        unsigned tmode = order[i] == 4 && !mesh ? k->tess_mode : 0;   // (the evaluation stage's modes: vka_tess.h)
        if (rg >= 0 && rg < 5 && (k->tex_u[rg] | k->tex_s[rg] | tmode)) {
            vka_texmod_key tk = {fs ? (fv == VKA_FS_RETYPE ? DMSH_VK_MOD_BASE : fv) : DMSH_VK_MOD_BASE, order[i] == 0 ? k->vin_u : 0, order[i] == 0 ? k->vin_s : 0,
                                 fu, fsm, frz ? gl : -1, k->tex_u[rg], k->tex_s[rg], tmode};
            VkShaderModule t = order[i] == 2 && k->gs_fx ? VK_NULL_HANDLE : vka_shader_tex_module(s, &tk);
            if (!t && tmode && (tk.tex_u | tk.tex_s)) { tk.tex_u = tk.tex_s = 0; t = vka_shader_tex_module(s, &tk); }
            if (t) mod = t;
            else if (tmode) return 0;   // (logged)
            else VRED_ONCE("%016llx: a stage module with its textures retyped was not made: its integer texture views are read as floats", (unsigned long long)s->key);
        }
        // A pixel module that reports its pool reads was given early depth tests where they give the late ones' result; alpha to coverage, or its alpha test on, takes the
        // twin without them (vka_shader.c "Texture pool reads"); with the plain flag, such a late one's copy without the feedback code (DM_VK_POOL_FB_SAMPLE)
        if (fs) mod = vka_shader_pfb_pick(mod, k->a2c, k->alpha_func, plain);
        vka_pstats_mod(mod, s->key);   // DM_VK_PSO_STATS_KEYS
        uint32_t n = P->ns++;
        P->ss[n] = (VkPipelineShaderStageCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .stage = (VkShaderStageFlagBits)stage_bit(s->e->stage), .module = mod, .pName = "main",
                                                    .pSpecializationInfo = frz ? NULL : gl ? &P->spec : fs && P->afunc && (s->e->flags & DMSH_VK_F_ALPHA_TEST) ? &P->aspec : NULL};
        uint32_t pin = (s->e->flags & DMSH_VK_F_SUBGROUP) ? vka_shader_sg_pin(s->e->stage) : 0;   // subgroup shaders of a stage whose size the device varies: pinned to the library's (vka_shader_sg_pin)
        if (pin) { P->rsg[n] = (VkPipelineShaderStageRequiredSubgroupSizeCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO, .requiredSubgroupSize = pin};
                   P->ss[n].pNext = &P->rsg[n]; }
    }
    uint32_t nvb = 0, nva = 0, nvd = 0;
    if (k->vin_static) {
        for (uint32_t i = 0; i < 32; i++) if (k->va[i].used) P->va[nva++] = (VkVertexInputAttributeDescription){i, k->va[i].binding, (VkFormat)k->va[i].fmt, k->va[i].offset};
        for (uint32_t i = 0; i < 33; i++) if (k->vb[i].used) {
            P->vb[nvb++] = (VkVertexInputBindingDescription){i, k->vb[i].stride, k->vb[i].divisor ? VK_VERTEX_INPUT_RATE_INSTANCE : VK_VERTEX_INPUT_RATE_VERTEX};
            if (k->vb[i].divisor > 1) P->vd[nvd++] = (VkVertexInputBindingDivisorDescription){i, k->vb[i].divisor};
        }
    }
    P->vds = (VkPipelineVertexInputDivisorStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_DIVISOR_STATE_CREATE_INFO, .vertexBindingDivisorCount = nvd, .pVertexBindingDivisors = P->vd};
    P->vi = (VkPipelineVertexInputStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO, .pNext = nvd ? &P->vds : NULL, .vertexBindingDescriptionCount = nvb, .pVertexBindingDescriptions = P->vb,
                                                   .vertexAttributeDescriptionCount = nva, .pVertexAttributeDescriptions = P->va};
    P->ia = (VkPipelineInputAssemblyStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO, .topology = (VkPrimitiveTopology)k->topo};
    // Domain shaders keep OpenGL's coordinates (lower left): with Vulkan's upper-left default the vertex order they declare comes out reversed (Banana Native bf132f83, GPL)
    P->tdo = (VkPipelineTessellationDomainOriginStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_DOMAIN_ORIGIN_STATE_CREATE_INFO, .domainOrigin = VK_TESSELLATION_DOMAIN_ORIGIN_LOWER_LEFT};
    P->ts = (VkPipelineTessellationStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_TESSELLATION_STATE_CREATE_INFO, .pNext = &P->tdo, .patchControlPoints = k->patch_cp ? k->patch_cp : 3};
    P->vp = (VkPipelineViewportStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO, .viewportCount = 1, .scissorCount = 1};   // one viewport, as nvn_mtl.m draws
    P->rs = (VkPipelineRasterizationStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO, .depthClampEnable = k->depth_clamp && V.depth_clamp,
        .polygonMode = (VkPolygonMode)k->poly_mode, .lineWidth = 1.0f};
    P->ms = (VkPipelineMultisampleStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO, .rasterizationSamples = (VkSampleCountFlagBits)(k->samples ? k->samples : 1), .alphaToCoverageEnable = k->a2c};
    P->ds = (VkPipelineDepthStencilStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO, .maxDepthBounds = 1.0f};
    for (int i = 0; i < k->ncolor; i++)
        P->cb[i] = (VkPipelineColorBlendAttachmentState){k->att[i].en, (VkBlendFactor)k->att[i].src, (VkBlendFactor)k->att[i].dst, (VkBlendOp)k->att[i].op,
                                                          (VkBlendFactor)k->att[i].srca, (VkBlendFactor)k->att[i].dsta, (VkBlendOp)k->att[i].opa, k->att[i].mask};
    P->bs = (VkPipelineColorBlendStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO, .logicOpEnable = k->logic_en, .logicOp = (VkLogicOp)k->logic_op, .attachmentCount = k->ncolor, .pAttachments = P->cb};
    static const VkDynamicState base[] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE,
        VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY, VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE, VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_DEPTH_BOUNDS_TEST_ENABLE,
        VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE, VK_DYNAMIC_STATE_STENCIL_OP, VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_STENCIL_REFERENCE,
        VK_DYNAMIC_STATE_DEPTH_BIAS, VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE, VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE, VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE, VK_DYNAMIC_STATE_BLEND_CONSTANTS,
        VK_DYNAMIC_STATE_LINE_WIDTH};
    uint32_t nd = 0;
    for (size_t i = 0; i < sizeof base / sizeof *base; i++)   // (a mesh pipeline may not name the primitive topology or restart: it has no input assembly)
        if (!mesh || (base[i] != VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY && base[i] != VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE)) P->dyn[nd++] = base[i];
    if (!k->vin_static && !mesh) P->dyn[nd++] = VK_DYNAMIC_STATE_VERTEX_INPUT_EXT;
    if (V.depth_bounds) P->dyn[nd++] = VK_DYNAMIC_STATE_DEPTH_BOUNDS;   // NVN's SetDepthBounds, set at the draw (vka_draw.c); the pipeline's own (0, 1) otherwise
    if (V.vrs) P->dyn[nd++] = VK_DYNAMIC_STATE_FRAGMENT_SHADING_RATE_KHR;   // DM_VK_VRS: each pass sets it (vka_draw.c vrs_pass)
    P->dy = (VkPipelineDynamicStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = nd, .pDynamicStates = P->dyn};
    for (int i = 0; i < k->ncolor; i++) P->cf[i] = (VkFormat)k->cfmt[i];
    P->ri = (VkPipelineRenderingCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO, .colorAttachmentCount = k->ncolor, .pColorAttachmentFormats = P->cf,
                                            .depthAttachmentFormat = (VkFormat)k->dfmt, .stencilAttachmentFormat = (VkFormat)k->sfmt};
    P->tess = !mesh && (sh[3] || sh[4]); P->mesh = mesh;
    P->ci = (VkGraphicsPipelineCreateInfo){VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = vka_classic_rp() ? P->ri.pNext : &P->ri, .stageCount = P->ns, .pStages = P->ss, .pVertexInputState = mesh ? NULL : &P->vi,
        .pInputAssemblyState = mesh ? NULL : &P->ia,
        .pTessellationState = P->tess ? &P->ts : NULL, .pViewportState = &P->vp, .pRasterizationState = &P->rs, .pMultisampleState = &P->ms, .pDepthStencilState = &P->ds, .pColorBlendState = &P->bs,
        .pDynamicState = &P->dy, .layout = lay->layout};
    if (vka_classic_rp()) { P->ci.renderPass = vka_rp_compat(P->cf, k->ncolor, (VkFormat)k->dfmt, (VkFormat)k->sfmt, k->samples); P->ci.subpass = 0; }   // DM_VK_CLASSIC_RP
    P->set0 = lay->set0;
    return 1;
}
static const char *stage_name(VkShaderStageFlagBits b) { return b == VK_SHADER_STAGE_VERTEX_BIT ? "vertex" : b == VK_SHADER_STAGE_FRAGMENT_BIT ? "fragment" : b == VK_SHADER_STAGE_GEOMETRY_BIT ? "geometry"
                                                              : b == VK_SHADER_STAGE_TASK_BIT_EXT ? "task" : b == VK_SHADER_STAGE_MESH_BIT_EXT ? "mesh" : "tessellation"; }
// Pipelines being made now (whole pipelines, any thread): the watchdog's dump names them (vka_pso_wait_dump), so a stop inside the driver's compiler says which shaders
// (a frame-pointer backtrace ends in the stripped driver). Slots are claimed with a compare-and-swap; a build that finds none full is simply not listed
enum { NBUILD = 16 };
static struct { _Atomic pid_t tid; _Atomic uint64_t t0, c0, vs, fs; const char *_Atomic what; } g_build[NBUILD];   // c0: the building thread's CPU time at the start (build 510)
static uint64_t thread_cpu_ns(void) { struct timespec t; clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static void vka_pso_wait_dump(void) {
    uint64_t t = now_ns(); int n = 0;
    for (int i = 0; i < NBUILD; i++) { pid_t id = atomic_load(&g_build[i].tid); if (!id) continue; n++;
        fprintf(stderr, "[dm] [vk] %s being made by thread %d for %.1f s: shaders %016llx %016llx\n", atomic_load(&g_build[i].what), (int)id, (t - atomic_load(&g_build[i].t0)) / 1e9,
                (unsigned long long)atomic_load(&g_build[i].vs), (unsigned long long)atomic_load(&g_build[i].fs)); }
    if (!n) fprintf(stderr, "[dm] [vk] no pipeline being made\n");
}
void crash_set_wait_dump(void (*fn)(void));
static void build_reg(void) { crash_set_wait_dump(vka_pso_wait_dump); }
static int build_begin(const char *what, uint64_t vs, uint64_t fs) {
    static pthread_once_t o = PTHREAD_ONCE_INIT; pthread_once(&o, build_reg);
    for (int i = 0; i < NBUILD; i++) { pid_t z = 0; if (atomic_compare_exchange_strong(&g_build[i].tid, &z, -1)) {
        atomic_store(&g_build[i].what, what); atomic_store(&g_build[i].vs, vs); atomic_store(&g_build[i].fs, fs); atomic_store(&g_build[i].t0, now_ns()); atomic_store(&g_build[i].c0, thread_cpu_ns()); atomic_store(&g_build[i].tid, gettid()); return i; } }
    return -1;
}
// Shaders (pre-rasterization or compute keys) whose build took DM_VK_HEAVY_LIST_MS of its own thread's CPU time or more on this driver, kept beside its pipeline cache
// (<cache file>.heavy3: a hex key and the CPU ms a line, appended as they are found; a load keeps the lines at the threshold, so a new one needs no new list).
// Build 510 judged by CPU time, not wall time: while every compiler thread shared the replay thread's one core (until build 509, docs/reference/threads.md "Compiler
// threads inherited the replay thread's pinned core") 4 compute pipelines of 0.33 s alone took 1.2-1.7 s each, and Ocarina of Time's list filled to its 1,024 with them.
// Build 511 raised the threshold from 1 s (DM_VK_PREWARM_HEAVY_MS) to 2.5 s: build 510's first cold hold added 99 whole graphics pipelines of 1.0-1.8 s of CPU (vertex
// shaders the driver compiles again for each pixel shader) and 62 compute pipelines of 1.0-4.3 s, and its last 30 s ran one compile at a time behind them.
// The lists of earlier builds (<cache file>.heavy, .heavy2) are removed at the next start. Turnip compiles some of them again every run, cache hit or not (Ocarina of Time: vertex b1f06157308e3b22 8.6-18 s in each of four
// runs), and prewarm threads that start them in the same second all pass the age check of pw_heavy_hold: three at once took 58,619 maps of 65,530. A known one is held
// from its start
static int heavy_list_ms(void) { return VKA_ENV("DM_VK_HEAVY_LIST_MS", 2500); }   // (0: no list)
enum { NHEAVY = 1024 };
static uint64_t g_heavy[NHEAVY]; static _Atomic int g_heavy_n; static char g_heavy_path[1100]; static pthread_mutex_t g_heavy_mu = PTHREAD_MUTEX_INITIALIZER;
static int heavy_has(uint64_t k) { int n = atomic_load(&g_heavy_n); for (int i = 0; i < n; i++) if (g_heavy[i] == k) return 1; return 0; }
static void heavy_add(uint64_t k, int save, unsigned cpu_ms) {
    pthread_mutex_lock(&g_heavy_mu);
    int n = atomic_load(&g_heavy_n);
    if (k && n < NHEAVY && !heavy_has(k)) {
        g_heavy[n] = k; atomic_store(&g_heavy_n, n + 1);
        if (!g_heavy_path[0] && g_pc_path[0]) snprintf(g_heavy_path, sizeof g_heavy_path, "%s.heavy3", g_pc_path);
        FILE *f = save && g_heavy_path[0] ? fopen(g_heavy_path, "a") : NULL;
        if (f) { fprintf(f, "%016llx %u\n", (unsigned long long)k, cpu_ms); fclose(f); }
    }
    pthread_mutex_unlock(&g_heavy_mu);
}
static void heavy_load(void) {
    if (!g_pc_path[0]) return;
    static const char *const old_kind[] = { ".heavy", ".heavy2" }, *const old_why[] = { "by wall time", "from 1 s of CPU" };
    for (int i = 0; i < 2; i++) { char old[1200]; snprintf(old, sizeof old, "%s%s", g_pc_path, old_kind[i]); struct stat sb;
        if (!stat(old, &sb) && !unlink(old)) VLOG("long compiles: the list of earlier builds %s (%s, %lld bytes) removed: a build is long from %d ms of its own CPU time (DM_VK_HEAVY_LIST_MS)",
                                                  old_why[i], old, (long long)sb.st_size, heavy_list_ms()); }
    pthread_mutex_lock(&g_heavy_mu); snprintf(g_heavy_path, sizeof g_heavy_path, "%s.heavy3", g_pc_path); pthread_mutex_unlock(&g_heavy_mu);
    FILE *f = fopen(g_heavy_path, "r"); if (!f) return;
    int ms = heavy_list_ms(), under = 0;
    char ln[64]; while (fgets(ln, sizeof ln, f)) { char *e; uint64_t k = strtoull(ln, &e, 16); unsigned c = (unsigned)strtoul(e, NULL, 10); if (!k) continue; if (ms > 0 && c < (unsigned)ms) { under++; continue; } heavy_add(k, 0, c); }
    fclose(f);
    VLOG("long compiles: %d shaders of earlier runs on this driver (%s; %d more under DM_VK_HEAVY_LIST_MS=%d left out): outside the boot hold each runs alone, in it as many at once as the memory maps allow",
         atomic_load(&g_heavy_n), g_heavy_path, under, ms);
}
// Speculative compiles that did not finish (vka_pwbusy.h): while a prewarm key or an optimizer's twin builds, its shader key is in <cache file>.busy; a key still there at
// the next start was building when the process ended, and joins <cache file>.unfinished, which prewarm and the optimizer leave out on this driver (a workaround for a
// driver compiler that runs away on one shader: Pokopia's af8f64d9f5542ef2, 60-77 s and the process's memory maps on Qualcomm's). A build of it that finishes on any path
// takes it off the list (build_end)
static vkpb_set g_busy, g_unf; static char g_busy_path[1100], g_unf_path[1100]; static pthread_mutex_t g_unf_mu = PTHREAD_MUTEX_INITIALIZER; static _Atomic int g_unf_n;
static _Atomic uint32_t g_pw_unf;   // prewarm keys left out for it this run
static void unf_write(const char *path, const vkpb_set *s) {   // caller holds g_unf_mu; a temporary file renamed over it, so a crash mid-write leaves the old one
    if (!path[0]) return;
    char b[VKPB_MAX * 17 + 1], tmp[1200]; size_t n = vkpb_format(s, b, sizeof b);
    snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "w"); if (!f) return;
    if (fwrite(b, 1, n, f) != n) { fclose(f); unlink(tmp); return; }
    if (fclose(f) || rename(tmp, path)) unlink(tmp);
}
static int unf_read(const char *path, vkpb_set *s) {
    FILE *f = fopen(path, "r"); if (!f) return 0;
    char b[VKPB_MAX * 17 + 64]; size_t n = fread(b, 1, sizeof b, f); fclose(f);
    return vkpb_parse(s, b, n);
}
static int unf_has(uint64_t k) { if (!k || !atomic_load(&g_unf_n)) return 0; pthread_mutex_lock(&g_unf_mu); int r = vkpb_has(&g_unf, k); pthread_mutex_unlock(&g_unf_mu); return r; }
static void unf_load(void) {   // once, at the pipeline cache's opening (pc_open_once), before the prewarm threads start
    if (!g_pc_path[0]) return;
    pthread_mutex_lock(&g_unf_mu);
    snprintf(g_busy_path, sizeof g_busy_path, "%s.busy", g_pc_path); snprintf(g_unf_path, sizeof g_unf_path, "%s.unfinished", g_pc_path);
    unf_read(g_unf_path, &g_unf);
    vkpb_set busy; memset(&busy, 0, sizeof busy); unf_read(g_busy_path, &busy);
    int added = vkpb_carry(&g_unf, &busy);
    for (int i = 0; i < busy.n; i++)
        VRED("pipeline compile of shader %016llx was still running when the process ended (an earlier run on this driver): prewarm and the optimizer leave it out from now "
             "on (%s); a draw that needs it still has it made", (unsigned long long)busy.k[i], g_unf_path);
    if (added) unf_write(g_unf_path, &g_unf);
    if (busy.n) unlink(g_busy_path);
    atomic_store(&g_unf_n, g_unf.n);
    if (g_unf.n && !added) VLOG("speculative compiles left out: %d shaders whose compile did not finish in an earlier run on this driver (%s)", g_unf.n, g_unf_path);
    pthread_mutex_unlock(&g_unf_mu);
}
static void spec_begin(uint64_t k) {   // a speculative build of shader k starts
    if (!k || !g_busy_path[0]) return;
    pthread_mutex_lock(&g_unf_mu); if (vkpb_add(&g_busy, k)) unf_write(g_busy_path, &g_busy); pthread_mutex_unlock(&g_unf_mu);
}
static void spec_end(uint64_t k) {
    if (!k || !g_busy_path[0]) return;
    pthread_mutex_lock(&g_unf_mu);
    if (vkpb_del(&g_busy, k)) { if (g_busy.n) unf_write(g_busy_path, &g_busy); else unlink(g_busy_path); }
    pthread_mutex_unlock(&g_unf_mu);
}
static void unf_done(uint64_t k) {   // a build of shader k returned (build_end): off the unfinished list
    if (!k || !atomic_load(&g_unf_n)) return;
    pthread_mutex_lock(&g_unf_mu);
    if (vkpb_del(&g_unf, k)) {
        atomic_store(&g_unf_n, g_unf.n); unf_write(g_unf_path, &g_unf);
        VLOG("pipeline compile of shader %016llx finished this time: no longer left out of prewarm (%s)", (unsigned long long)k, g_unf_path);
    }
    pthread_mutex_unlock(&g_unf_mu);
}
static void build_end(int i) {
    if (i < 0) return;
    uint64_t vs = atomic_load(&g_build[i].vs), fs = atomic_load(&g_build[i].fs), age = now_ns() - atomic_load(&g_build[i].t0), cpu = thread_cpu_ns() - atomic_load(&g_build[i].c0);
    const char *what = atomic_load(&g_build[i].what);
    atomic_store(&g_build[i].tid, 0);
    int ms = heavy_list_ms();
    uint64_t k = vs ? vs : fs;
    unf_done(k);
    if (k && ms > 0 && cpu >= (uint64_t)ms * 1000000ull && !heavy_has(k)) {   // (the thread's CPU time: build 510; from 2.5 s: build 511)
        heavy_add(k, 1, (unsigned)(cpu / 1000000ull));
        VLOG("long compile: %s of shader %016llx took %.1f s of CPU (%.1f s in all): remembered (%s), compiles hold for such shaders", what, (unsigned long long)k, cpu / 1e9, age / 1e9, g_heavy_path[0] ? g_heavy_path : "this run only");
    }
}
// The same list in the log, with each thread's name (the memory maps thread's histogram, vka_mem.c maps_hist_log, DM_VK_MAPS_HIST): which compiles run while the maps
// outside the guest block climb
void vka_pso_builds_log(void) {
    uint64_t t = now_ns(); int n = 0;
    for (int i = 0; i < NBUILD; i++) {
        pid_t id = atomic_load(&g_build[i].tid); if (id <= 0) continue;
        char path[64], comm[32] = "?"; snprintf(path, sizeof path, "/proc/self/task/%d/comm", (int)id);
        int fd = open(path, O_RDONLY | O_CLOEXEC);
        if (fd >= 0) { ssize_t k = read(fd, comm, sizeof comm - 1); close(fd); if (k > 0) { comm[k] = 0; if (comm[k - 1] == '\n') comm[k - 1] = 0; } }
        VLOG("  being made now: %s by thread %d '%s' for %.1f s (shaders %016llx %016llx)", atomic_load(&g_build[i].what), (int)id, comm,
             (t - atomic_load(&g_build[i].t0)) / 1e9, (unsigned long long)atomic_load(&g_build[i].vs), (unsigned long long)atomic_load(&g_build[i].fs));
        n++;
    }
    if (!n) VLOG("  being made now: no pipeline");
}
// DM_VK_PSO_STATS=1 (restart, diagnostic): every whole pipeline is made with the driver's statistics captured (VK_KHR_pipeline_executable_properties) and logs one
// `pso stats` line a stage: the shaders' keys, then each statistic the driver reports (Turnip: instructions, nops, registers, max waves, sync stalls...); with
// DM_VK_PSO_ISA=<dir> (made when missing) or =log each stage's internal representations (Turnip: NIR and the ir3 disassembly) go to <dir>/<vertex>_<fragment>_<stage>.txt or the log.
// Read with the pipeline cache off (DM_VK_PCACHE=0) and the libraries off (DM_VK_GPL=0): a cached or linked pipeline has no statistics
static void pso_stats(VkPipeline p, vka_shader *const sh[VKA_NSTAGE], int mesh) {
    static PFN_vkGetPipelineExecutablePropertiesKHR gp; static PFN_vkGetPipelineExecutableStatisticsKHR gs; static PFN_vkGetPipelineExecutableInternalRepresentationsKHR gi;
    if (!gp) { gp = (PFN_vkGetPipelineExecutablePropertiesKHR)vk.vkGetDeviceProcAddr(V.dev, "vkGetPipelineExecutablePropertiesKHR");
               gs = (PFN_vkGetPipelineExecutableStatisticsKHR)vk.vkGetDeviceProcAddr(V.dev, "vkGetPipelineExecutableStatisticsKHR");
               gi = (PFN_vkGetPipelineExecutableInternalRepresentationsKHR)vk.vkGetDeviceProcAddr(V.dev, "vkGetPipelineExecutableInternalRepresentationsKHR"); }
    if (!gp || !gs) return;
    const vka_shader *pre = mesh ? sh[7] : sh[0];
    unsigned long long vk_ = pre ? (unsigned long long)pre->key : 0, fk = sh[1] ? (unsigned long long)sh[1]->key : 0;
    VkPipelineInfoKHR pi = {VK_STRUCTURE_TYPE_PIPELINE_INFO_KHR, .pipeline = p};
    VkPipelineExecutablePropertiesKHR ep[8]; uint32_t ne = 8;
    for (uint32_t i = 0; i < 8; i++) ep[i] = (VkPipelineExecutablePropertiesKHR){VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_PROPERTIES_KHR};
    if (gp(V.dev, &pi, &ne, ep) < 0) return;
    char isa_dir[256]; int isa = vka_env_str("DM_VK_PSO_ISA", isa_dir, sizeof isa_dir) && isa_dir[0] && strcmp(isa_dir, "1");
    for (uint32_t e = 0; e < ne; e++) {
        VkPipelineExecutableInfoKHR ei = {VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_INFO_KHR, .pipeline = p, .executableIndex = e};
        VkPipelineExecutableStatisticKHR st[48]; uint32_t ns = 48;
        for (uint32_t i = 0; i < 48; i++) st[i] = (VkPipelineExecutableStatisticKHR){VK_STRUCTURE_TYPE_PIPELINE_EXECUTABLE_STATISTIC_KHR};
        char line[1600]; size_t o = (size_t)snprintf(line, sizeof line, "pso stats %016llx/%016llx %s:", vk_, fk, ep[e].name);
        if (gs(V.dev, &ei, &ns, st) >= 0)
            for (uint32_t i = 0; i < ns && o < sizeof line; i++) {
                const VkPipelineExecutableStatisticKHR *s = &st[i];
                if (s->format == VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_FLOAT64_KHR) o += (size_t)snprintf(line + o, sizeof line - o, " %s=%g;", s->name, s->value.f64);
                else if (s->format == VK_PIPELINE_EXECUTABLE_STATISTIC_FORMAT_BOOL32_KHR) o += (size_t)snprintf(line + o, sizeof line - o, " %s=%u;", s->name, s->value.b32);
                else o += (size_t)snprintf(line + o, sizeof line - o, " %s=%llu;", s->name, (unsigned long long)s->value.u64);
            }
        VLOG("%s", line);
        if (isa && gi) { char tag[48]; snprintf(tag, sizeof tag, "%016llx_%016llx", vk_, fk); vka_isa_out(p, e, tag); }   // (vka_dev.c: the folder made, or the log)
    }
}
// The whole pipeline (optimized), with creation feedback (core in 1.3) for the line of a slow one: whether the pipeline cache had it and each stage's share. how: NULL = on the
// frame path (counted as the frame's), else where it was made (" in the background", " (prewarm)")
static VkPipeline full_pipeline(pstate *P, vka_shader *const sh[VKA_NSTAGE], const char *how) {
    VkPipelineCreationFeedback fb_all = {0}, fb_st[5]; memset(fb_st, 0, sizeof fb_st);
    VkPipelineCreationFeedbackCreateInfo fbi = {VK_STRUCTURE_TYPE_PIPELINE_CREATION_FEEDBACK_CREATE_INFO, .pNext = P->ci.pNext, .pPipelineCreationFeedback = &fb_all,
                                                .pipelineStageCreationFeedbackCount = P->ns, .pPipelineStageCreationFeedbacks = fb_st};
    P->ci.pNext = &fbi;
    uint64_t t0 = now_ns();
    VkPipeline p = VK_NULL_HANDLE;
    const vka_shader *pre0 = P->mesh ? sh[7] : sh[0];
    int bslot = build_begin("whole graphics pipeline", pre0 ? pre0->key : 0, sh[1] ? sh[1]->key : 0);
    VkPipelineCreateFlags flags0 = P->ci.flags;
    if (V.pexec) P->ci.flags |= VK_PIPELINE_CREATE_CAPTURE_STATISTICS_BIT_KHR | VK_PIPELINE_CREATE_CAPTURE_INTERNAL_REPRESENTATIONS_BIT_KHR;
    VkResult r = pc_cgp(&P->ci, &p);
    P->ci.flags = flags0;
    build_end(bslot);
    if (!r && V.pexec) pso_stats(p, sh, P->mesh);
    P->ci.pNext = fbi.pNext;
    uint64_t dns = now_ns() - t0; double ms_ = dns / 1e6;
    pthread_mutex_lock(&g_mu);
    if (r) { p = VK_NULL_HANDLE; g_nfail++; } else { g_ngfx++; g_made++; if (!how) g_frame_made++; }
    g_create_ms += ms_; if (!how) g_create_ns += dns;   // made in the background or by prewarm: not the frame's time
    pthread_mutex_unlock(&g_mu);
    if (r < 0) vka_rp_refused(P->ci.renderPass, r);   // classic render passes: that render pass is given to no later pipeline (VK_NULL_HANDLE with dynamic rendering: nothing)
    if (!how && !r && ms_ > 1000) vka_pso_save(2);   // a slow one on the frame path: saved within seconds, not at the next submission (see vka_pso_save)
    const vka_shader *pre = P->mesh ? sh[7] : sh[0];   // the vertex shader, or a mesh pipeline's mesh shader
    if (r) {   // every stage named: a geometry or tessellation shader in the pipeline is as likely to be the one the driver's compiler refused (DKB's terrain pipeline, 2026-11-07)
        static _Atomic int n;
        if (atomic_fetch_add(&n, 1) < 16) {
            char mid[96]; size_t o = 0; mid[0] = 0;
            if (!P->mesh && sh[3]) o += (size_t)snprintf(mid + o, sizeof mid - o, " tess control %016llx", (unsigned long long)sh[3]->key);
            if (!P->mesh && sh[4] && o < sizeof mid) o += (size_t)snprintf(mid + o, sizeof mid - o, " tess evaluation %016llx", (unsigned long long)sh[4]->key);
            if (!P->mesh && sh[2] && o < sizeof mid) o += (size_t)snprintf(mid + o, sizeof mid - o, " geometry %016llx", (unsigned long long)sh[2]->key);
            VRED("graphics pipeline (%s %016llx%s fragment %016llx, %u colour targets, topology %u): %d; its draws are skipped", P->mesh ? "mesh" : "vertex",
                 pre ? (unsigned long long)pre->key : 0ull, mid, sh[1] ? (unsigned long long)sh[1]->key : 0ull, P->ri.colorAttachmentCount, P->mesh ? 0u : P->ia.topology, r);
        }
    }
    else if (P->mesh) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 32) VLOG("mesh pipeline: task %016llx mesh %016llx fragment %016llx, %.1f ms%s", sh[6] ? (unsigned long long)sh[6]->key : 0ull,
                                                                                      (unsigned long long)sh[7]->key, sh[1] ? (unsigned long long)sh[1]->key : 0ull, ms_, how ? how : ""); }
    else if (ms_ > 50 && !tl_pc) {
        static _Atomic int n;
        if (atomic_fetch_add(&n, 1) < 200) {
            // The whole pipeline's hit flag is the driver's: Turnip sets it when any stage was found in the cache and marks no stage (cached), so a slow pipeline with it
            // compiled at least one stage, which the stage times show (Ocarina of Time, 2026-11-22: "hit; vertex 5 ms, fragment 470 ms" was a fragment shader compiled);
            // the line says "hit for some stages" for it, not "hit"
            char st[160]; size_t o = 0; st[0] = 0;
            for (uint32_t i = 0; i < P->ns && o < sizeof st; i++)
                o += (size_t)snprintf(st + o, sizeof st - o, "%s%s %.0f ms%s", i ? ", " : "", stage_name(P->ss[i].stage), (fb_st[i].flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT) ? fb_st[i].duration / 1e6 : -1.0,
                                      (fb_st[i].flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT) ? " (cached)" : "");
            VLOG("graphics pipeline (%s %016llx fragment %016llx) took %.0f ms%s (pipeline cache %s; %s)", P->mesh ? "mesh" : "vertex", pre ? (unsigned long long)pre->key : 0ull, sh[1] ? (unsigned long long)sh[1]->key : 0ull, ms_, how ? how : "",
                 !(fb_all.flags & VK_PIPELINE_CREATION_FEEDBACK_VALID_BIT) ? "?" : (fb_all.flags & VK_PIPELINE_CREATION_FEEDBACK_APPLICATION_PIPELINE_CACHE_HIT_BIT) ? "hit for some stages" : "miss", st[0] ? st : "no stage times");
        }
    }
    return p;
}

// ---------- Graphics pipeline libraries (VK_EXT_graphics_pipeline_library, V.gpl) ----------
// Making a pipeline the cache lacks took 60-160 ms on the Adreno 840's own driver (500 ms at the phone's 1 GHz thermal cap), on the replay thread in the middle of a frame:
// the frame's GPU work waited for the rest of its recording, and the game's frame-rate controller, which times frame start to GPU end, dropped to 20 fps for a moment.
// With libraries the pipeline is linked without optimization from four parts, each kept by its own key: vertex input, the pre-rasterization shaders, the fragment shader
// and the fragment output. Parts recur far more than whole pipelines (a fragment shader with many vertex shaders, the same targets and blending), so a miss usually compiles
// one stage, or none. The optimized whole pipeline is then made on a background thread (into the pipeline cache) and takes the linked one's place in the map; draws recorded
// before that keep the linked one, which stays alive with the process like every pipeline here.
// Found 2026-11-03 (stutter-agent cold2gpl / cold3gpl / gpl-2335 logs): Qualcomm's Adreno 840 driver (build 718a07726a) refused EVERY pre-rasterization library with
// VK_ERROR_UNKNOWN (-13), 0 made in any run: no pipeline was ever linked, each miss paid a vertex-input library, a refused library and then the whole pipeline on the frame
// path (cold3gpl 70 ms a pipeline against 59 without GPL). The first refusal now runs a probe (pre_probe): the same library made with one thing changed at a time, each
// result logged; a change that makes it is adopted for the run (g_pre_adapt), and with none, GPL turns itself off after DM_VK_GPL_GIVEUP refusals (default 3) with no
// pre-rasterization library made, so a miss costs the whole pipeline only
enum { L_VI, L_PRE, L_FS, L_FO, L_PREFS, NLIB };
typedef struct { uint8_t topo; uint32_t vin_static; uint8_t va[sizeof(((vka_gkey *)0)->va)], vb[sizeof(((vka_gkey *)0)->vb)]; } vikey;
// rp: with classic render passes (DM_VK_CLASSIC_RP) the shader parts are made against the pipeline's render pass (vka_rp_compat), which must be the same for every part
// of one link; the fragment output's key holds the formats and samples that pick it
// mod: vka_shader_module_id, the module's content ID with DM_VK_MOD_RELEASE (a module given back and made again finds its parts), its handle without (as before build 614)
typedef struct { uint64_t mod[4]; VkShaderStageFlagBits stage[4]; uint32_t pin[4]; uint8_t gl[4]; VkPipelineLayout layout; VkRenderPass rp; uint8_t depth_clamp, poly_mode, tess, vin_static; } prekey;
typedef struct { uint64_t mod; uint32_t pin, afunc; VkPipelineLayout layout; VkRenderPass rp; uint8_t samples, a2c, vin_static; } fskey;
typedef struct { uint32_t cfmt[8], dfmt, sfmt; uint8_t ncolor, samples, a2c, logic_en, logic_op, vin_static, att[8][8]; } fokey;
typedef struct { prekey pre; fskey fs; } prefskey;
static kmap g_lib[NLIB] = {{.klen = sizeof(vikey)}, {.klen = sizeof(prekey)}, {.klen = sizeof(fskey)}, {.klen = sizeof(fokey)}, {.klen = sizeof(prefskey)}};
static uint64_t g_nlib[NLIB], g_nlinked, g_nopt; static double g_lib_ms, g_link_ms;
static const char *const g_lib_name[NLIB] = {"vertex input", "pre-rasterization", "fragment shader", "fragment output", "pre-rasterization + fragment shader"};
enum { A_NOCACHE = 1, A_RETAIN = 2, A_NORI = 4, A_COMBINED = 8 };
static unsigned g_pre_adapt; static int g_pre_probed, g_pre_refused; static _Atomic int g_gpl_off;
// With classic render passes (DM_VK_CLASSIC_RP) too: until 2026-11-11 they turned the libraries off, so every pipeline the cache lacked was made whole and optimized, and
// the asynchronous threads (DM_VK_PSO_ASYNC), meant to link, compiled whole pipelines instead (Turnip on the Adreno 840: 0.2-3.8 s each in Ocarina of Time's market,
// a backlog of 431 that drained for minutes). The libraries take the pipeline's render pass instead (gpl_link)
static int gpl_on(void) { return V.gpl && !atomic_load(&g_gpl_off); }
// The background compile threads that run under nice 10 (build 499): the prewarm thread that goes on after the boot hold (DM_VK_PREWARM_COLD_BG) and the optimizer. A
// frame that waits for a stage library one of them is building (lib_make) raises them to its own priority, as busy_wait does for a pipeline: the library of a shader
// the cold prewarm links (pw_link_now) is the one the frame path's next miss of the same shader needs. Each puts itself back before its next job
static _Atomic int g_bg_tid[2];
static void bg_boost(void) {
    errno = 0; int me = getpriority(PRIO_PROCESS, 0); if (me == -1 && errno) return;
    for (int i = 0; i < 2; i++) { int t = atomic_load(&g_bg_tid[i]); if (t > 0 && t != gettid()) setpriority(PRIO_PROCESS, (id_t)t, me); }
}
// A library's map value: the library, LIB_REFUSED (the driver refused it: the whole pipeline is made instead) or LIB_BUSY (a thread is making it). Several threads link
// (the replay thread, the DM_VK_PSO_ASYNC threads) and often miss the same part at once (one fragment shader under many vertex shaders): the first claims the key with
// LIB_BUSY and makes it, the others wait for it on g_lib_cv instead of compiling it again (each copy a slow compile, a second map entry and a leaked library). A thread
// holds at most one claim and gives it up before it asks for its next part, so the waits cannot form a cycle
#define LIB_REFUSED ((void *)(uintptr_t)1)
#define LIB_BUSY ((void *)(uintptr_t)2)
static pthread_cond_t g_lib_cv = PTHREAD_COND_INITIALIZER;
static VkPipeline lib_make(int kind, const void *key, size_t klen, VkGraphicsPipelineCreateInfo *ci, VkGraphicsPipelineLibraryFlagsEXT part, int *refused, uint64_t vs, uint64_t fs) {
    uint64_t h = fnv(key, klen, 1469598103934665603ull);
    pthread_mutex_lock(&g_mu);
    void *hit;
    while ((hit = km_get(&g_lib[kind], key, h)) == LIB_BUSY) { bg_boost(); pthread_cond_wait(&g_lib_cv, &g_mu); }   // (looked up again: an adaptation may have emptied the map meanwhile)
    if (!hit) km_put(&g_lib[kind], key, h, LIB_BUSY);
    pthread_mutex_unlock(&g_mu);
    if (hit) return hit == LIB_REFUSED ? VK_NULL_HANDLE : (VkPipeline)hit;
    int shp = kind == L_PRE || kind == L_PREFS;
    VkGraphicsPipelineLibraryCreateInfoEXT li = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT, .pNext = shp && (g_pre_adapt & A_NORI) ? NULL : ci->pNext, .flags = part};
    ci->pNext = &li; ci->flags |= VK_PIPELINE_CREATE_LIBRARY_BIT_KHR | (g_pre_adapt & A_RETAIN ? VK_PIPELINE_CREATE_RETAIN_LINK_TIME_OPTIMIZATION_INFO_BIT_EXT : 0);
    uint64_t t0 = now_ns();
    int bs = build_begin(g_lib_name[kind], vs, fs);
    VkPipeline p = VK_NULL_HANDLE; VkResult r = shp && (g_pre_adapt & A_NOCACHE) ? vk.vkCreateGraphicsPipelines(V.dev, VK_NULL_HANDLE, 1, ci, NULL, &p) : pc_cgp(ci, &p);
    build_end(bs);
    ci->pNext = li.pNext;
    double ms_ = (now_ns() - t0) / 1e6;
    pthread_mutex_lock(&g_mu);
    if (r) p = VK_NULL_HANDLE; else g_nlib[kind]++;
    g_lib_ms += ms_;
    void **slot = km_slot(&g_lib[kind], key, h);   // (gone if an adaptation emptied the map while it was made: then not kept, as it was made without the adaptation)
    if (slot) *slot = p ? (void *)p : LIB_REFUSED;
    pthread_cond_broadcast(&g_lib_cv);
    pthread_mutex_unlock(&g_mu);
    if (r) { if (refused) *refused = r; static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VRED("graphics pipeline library (%s): %d; the whole pipeline is made instead", g_lib_name[kind], r); }
    else if (ms_ > 50) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 100) VLOG("graphics pipeline library (%s) took %.0f ms", g_lib_name[kind], ms_); }
    return p;
}
// Each library names only the dynamic states of its own part (the Adreno 840's driver refused a pre-rasterization library given the whole list, VK_ERROR_UNKNOWN);
// the link takes them from the libraries
static int dyn_part(VkDynamicState d) {
    switch (d) {
    case VK_DYNAMIC_STATE_VERTEX_INPUT_EXT: case VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY: case VK_DYNAMIC_STATE_PRIMITIVE_RESTART_ENABLE: return L_VI;
    case VK_DYNAMIC_STATE_VIEWPORT: case VK_DYNAMIC_STATE_SCISSOR: case VK_DYNAMIC_STATE_LINE_WIDTH: case VK_DYNAMIC_STATE_DEPTH_BIAS: case VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE:
    case VK_DYNAMIC_STATE_CULL_MODE: case VK_DYNAMIC_STATE_FRONT_FACE: case VK_DYNAMIC_STATE_RASTERIZER_DISCARD_ENABLE: return L_PRE;
    case VK_DYNAMIC_STATE_BLEND_CONSTANTS: return L_FO;
    default: return L_FS;   // depth and stencil tests, depth bounds
    }
}
static void dyn_of(const pstate *P, int part, VkDynamicState *out, VkPipelineDynamicStateCreateInfo *dy) {
    uint32_t n = 0;
    for (uint32_t i = 0; i < P->dy.dynamicStateCount; i++) {
        int d = dyn_part(P->dyn[i]), both = P->dyn[i] == VK_DYNAMIC_STATE_FRAGMENT_SHADING_RATE_KHR;   // (the shading rate is state of both the pre-rasterization and the fragment shader parts)
        if (d == part || (both && part == L_PRE) || (part == L_PREFS && (d == L_PRE || d == L_FS))) out[n++] = P->dyn[i];
    }
    *dy = (VkPipelineDynamicStateCreateInfo){VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO, .dynamicStateCount = n, .pDynamicStates = out};
}
// One try of the probe: the library made (and destroyed), its result
static VkResult try_lib(VkGraphicsPipelineCreateInfo ci, VkGraphicsPipelineLibraryFlagsEXT part, VkPipelineCache pc, VkPipelineCreateFlags extra) {
    VkGraphicsPipelineLibraryCreateInfoEXT li = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_LIBRARY_CREATE_INFO_EXT, .pNext = ci.pNext, .flags = part};
    ci.pNext = &li; ci.flags |= VK_PIPELINE_CREATE_LIBRARY_BIT_KHR | extra;
    int bs = build_begin("linked graphics pipeline", 0, 0);
    VkPipeline p = VK_NULL_HANDLE; VkResult r = pc ? pc_cgp(&ci, &p) : vk.vkCreateGraphicsPipelines(V.dev, VK_NULL_HANDLE, 1, &ci, NULL, &p);   // (pc: with the cache, the one in use)
    build_end(bs);
    if (!r && p) vk.vkDestroyPipeline(V.dev, p, NULL);
    return r;
}
// The probe at the first refused pre-rasterization library (once a run): the same library with one thing changed at a time, then all the simplifications together. Logged as one
// line; returns the adaptation to use from now on (0 = none of the adoptable ones made it)
static unsigned pre_probe(const VkGraphicsPipelineCreateInfo *ci0, const pstate *P, const VkPipelineShaderStageCreateInfo *pre, uint32_t npre, const VkPipelineShaderStageCreateInfo *fs, VkResult first) {
    char line[900]; size_t o = 0; line[0] = 0;
#define NOTE(name, r) do { if (o < sizeof line) o += (size_t)snprintf(line + o, sizeof line - o, "%s%s %s", o ? ", " : "", name, (r) ? "refused" : "made"); \
                           if ((r) && o < sizeof line) o += (size_t)snprintf(line + o, sizeof line - o, " (%d)", (int)(r)); } while (0)
    VkPipelineCreateFlags RET = VK_PIPELINE_CREATE_RETAIN_LINK_TIME_OPTIMIZATION_INFO_BIT_EXT;
    VkResult r_same = try_lib(*ci0, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, g_pc, 0); NOTE("again as made", r_same);
    VkResult r_nc = try_lib(*ci0, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, VK_NULL_HANDLE, 0); NOTE("no pipeline cache", r_nc);
    VkResult r_ret = try_lib(*ci0, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, g_pc, RET); NOTE("RETAIN_LINK_TIME_OPTIMIZATION_INFO", r_ret);
    VkGraphicsPipelineCreateInfo c = *ci0; c.pNext = NULL;
    VkResult r_nori = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, g_pc, 0); NOTE("no VkPipelineRenderingCreateInfo", r_nori);
    VkViewport vp0 = {0, 0, 64, 64, 0, 1}; VkRect2D sc0 = {{0, 0}, {64, 64}};
    VkPipelineViewportStateCreateInfo vps = P->vp; vps.pViewports = &vp0; vps.pScissors = &sc0;
    c = *ci0; c.pViewportState = &vps; c.pDynamicState = NULL;
    VkResult r_nodyn = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, g_pc, 0); NOTE("no dynamic state", r_nodyn);
    VkPipelineShaderStageCreateInfo st[4]; int pinned = 0;
    for (uint32_t i = 0; i < npre; i++) { st[i] = pre[i]; st[i].pSpecializationInfo = NULL; }
    c = *ci0; c.pStages = st;
    VkResult r_nospec = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, g_pc, 0); NOTE("no specialization constants", r_nospec);
    for (uint32_t i = 0; i < npre; i++) { st[i] = pre[i]; if (st[i].pNext) pinned = 1; st[i].pNext = NULL; }
    if (pinned) { VkResult r = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, g_pc, 0); NOTE("no subgroup size pins", r); }
    if (npre > 1) { c = *ci0; c.stageCount = 1; c.pStages = pre; c.pTessellationState = NULL; VkResult r = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, g_pc, 0); NOTE("first stage only", r); }
    {   // The pipeline layout with independent sets (diagnostic: a pipeline of such a layout binds only with it, not adopted)
        VkDescriptorSetLayout sets[3] = {P->set0, vka_bindless_layout(), vka_pfb_layout()}; VkPipelineLayout il = VK_NULL_HANDLE;
        VkPipelineLayoutCreateInfo pi = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO, .flags = VK_PIPELINE_LAYOUT_CREATE_INDEPENDENT_SETS_BIT_EXT, .setLayoutCount = !sets[1] ? 1 : sets[2] ? 3 : 2, .pSetLayouts = sets};
        if (P->set0 && !vk.vkCreatePipelineLayout(V.dev, &pi, NULL, &il)) { c = *ci0; c.layout = il; VkResult r = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, g_pc, 0); NOTE("independent-sets layout", r); vk.vkDestroyPipelineLayout(V.dev, il, NULL); }
    }
    VkResult r_comb = VK_ERROR_UNKNOWN;
    {   // Pre-rasterization and the fragment shader in one library
        VkPipelineShaderStageCreateInfo both[5]; uint32_t nb = 0; for (uint32_t i = 0; i < npre; i++) both[nb++] = pre[i]; if (fs) both[nb++] = *fs;
        VkDynamicState dl[24]; VkPipelineDynamicStateCreateInfo dy; dyn_of(P, L_PREFS, dl, &dy);
        c = *ci0; c.stageCount = nb; c.pStages = both; c.pMultisampleState = &P->ms; c.pDepthStencilState = &P->ds; c.pDynamicState = &dy;
        r_comb = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT | VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT, g_pc, 0); NOTE("with the fragment shader", r_comb);
        c.pDynamicState = NULL; c.pViewportState = &vps;
        VkResult r = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT | VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT, g_pc, 0); NOTE("with the fragment shader, no dynamic state", r);
    }
    {   // Everything at once: no cache, no rendering info, no dynamic state, no specialization constants, no pins, the first stage only
        VkPipelineShaderStageCreateInfo s1 = pre[0]; s1.pSpecializationInfo = NULL; s1.pNext = NULL;
        c = *ci0; c.pNext = NULL; c.pViewportState = &vps; c.pDynamicState = NULL; c.stageCount = 1; c.pStages = &s1; c.pTessellationState = NULL;
        VkResult r = try_lib(c, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, VK_NULL_HANDLE, RET); NOTE("all simplified", r);
    }
#undef NOTE
    unsigned a = !r_same ? 0 : !r_nc ? A_NOCACHE : !r_ret ? A_RETAIN : !r_nori ? A_NORI : !r_comb ? A_COMBINED : 0;
    VLOG("graphics pipeline library probe (pre-rasterization refused with %d; vertex %s, %u stage%s): %s; %s", first, npre ? stage_name(pre[0].stage) : "-", npre, npre == 1 ? "" : "s", line,
         !r_same ? "the second try made it (a transient refusal)" : a == A_NOCACHE ? "adopted: libraries without the pipeline cache" : a == A_RETAIN ? "adopted: RETAIN_LINK_TIME_OPTIMIZATION_INFO"
         : a == A_NORI ? "adopted: no VkPipelineRenderingCreateInfo" : a == A_COMBINED ? "adopted: one library for pre-rasterization and the fragment shader" : "nothing adoptable");
    return a;
}
// The parts of P, each made once; then the link. VK_NULL_HANDLE = a part failed (the caller makes the whole pipeline)
static VkPipeline gpl_link(pstate *P, const vka_gkey *k) {
    const vka_shader *pre0 = P->mesh ? P->sh[7] : P->sh[0];
    uint64_t vs_key = pre0 ? pre0->key : 0;
    uint64_t fs_key = P->sh[1] ? P->sh[1]->key : 0;
    VkDynamicState dl[NLIB][24]; VkPipelineDynamicStateCreateInfo dy[NLIB];
    for (int i = 0; i < NLIB; i++) dyn_of(P, i, dl[i], &dy[i]);
    VkPipeline part[4]; uint32_t nparts = 0;
    {   vikey key; memset(&key, 0, sizeof key); key.topo = k->topo; key.vin_static = k->vin_static;
        if (k->vin_static) { memcpy(key.va, k->va, sizeof key.va); memcpy(key.vb, k->vb, sizeof key.vb); }
        VkGraphicsPipelineCreateInfo ci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pVertexInputState = &P->vi, .pInputAssemblyState = &P->ia, .pDynamicState = &dy[L_VI]};
        if (!(part[nparts++] = lib_make(L_VI, &key, sizeof key, &ci, VK_GRAPHICS_PIPELINE_LIBRARY_VERTEX_INPUT_INTERFACE_BIT_EXT, NULL, 0, 0))) return VK_NULL_HANDLE; }
    VkPipelineShaderStageCreateInfo pre[4], *fs = NULL; uint32_t npre = 0;
    for (uint32_t i = 0; i < P->ns; i++) { if (P->ss[i].stage == VK_SHADER_STAGE_FRAGMENT_BIT) fs = &P->ss[i]; else if (npre < 4) pre[npre++] = P->ss[i]; }
    VkPipelineRenderingCreateInfo ri0 = {VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO};   // the shader parts take only the view mask (0); the formats are the output's
    prekey pk; memset(&pk, 0, sizeof pk);
    for (uint32_t i = 0; i < npre; i++) { pk.mod[i] = vka_shader_module_id(pre[i].module); pk.stage[i] = pre[i].stage; pk.gl[i] = pre[i].pSpecializationInfo != NULL;
                                          pk.pin[i] = pre[i].pNext ? ((const VkPipelineShaderStageRequiredSubgroupSizeCreateInfo *)pre[i].pNext)->requiredSubgroupSize : 0; }
    VkRenderPass rp = P->ci.renderPass;   // (VK_NULL_HANDLE with dynamic rendering; pstate_fill sets it for classic render passes)
    pk.layout = P->ci.layout; pk.rp = rp; pk.depth_clamp = (uint8_t)P->rs.depthClampEnable; pk.poly_mode = (uint8_t)P->rs.polygonMode; pk.tess = P->tess ? k->patch_cp : 0; pk.vin_static = (uint8_t)k->vin_static;
    fskey fk; memset(&fk, 0, sizeof fk);
    if (fs) { fk.mod = vka_shader_module_id(fs->module); fk.afunc = fs->pSpecializationInfo ? P->afunc : 0; fk.pin = fs->pNext ? ((const VkPipelineShaderStageRequiredSubgroupSizeCreateInfo *)fs->pNext)->requiredSubgroupSize : 0; }
    fk.layout = P->ci.layout; fk.rp = rp; fk.samples = (uint8_t)P->ms.rasterizationSamples; fk.a2c = (uint8_t)P->ms.alphaToCoverageEnable; fk.vin_static = (uint8_t)k->vin_static;
    if (g_pre_adapt & A_COMBINED) {
        prefskey key; memset(&key, 0, sizeof key); key.pre = pk; key.fs = fk;
        VkPipelineShaderStageCreateInfo both[5]; uint32_t nb = 0; for (uint32_t i = 0; i < npre; i++) both[nb++] = pre[i]; if (fs) both[nb++] = *fs;
        VkGraphicsPipelineCreateInfo ci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri0, .stageCount = nb, .pStages = both, .pTessellationState = P->tess ? &P->ts : NULL,
                                           .pViewportState = &P->vp, .pRasterizationState = &P->rs, .pMultisampleState = &P->ms, .pDepthStencilState = &P->ds, .pDynamicState = &dy[L_PREFS], .layout = P->ci.layout,
                                           .renderPass = rp};
        if (!(part[nparts++] = lib_make(L_PREFS, &key, sizeof key, &ci, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT | VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT, NULL, vs_key, fs_key))) return VK_NULL_HANDLE;
    } else {
        VkGraphicsPipelineCreateInfo ci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri0, .stageCount = npre, .pStages = pre, .pTessellationState = P->tess ? &P->ts : NULL,
                                           .pViewportState = &P->vp, .pRasterizationState = &P->rs, .pDynamicState = &dy[L_PRE], .layout = P->ci.layout, .renderPass = rp};
        int refused = 0;
        VkGraphicsPipelineCreateInfo ci_probe = ci;   // (lib_make chains its own structure onto ci and restores it)
        if (!(part[nparts++] = lib_make(L_PRE, &pk, sizeof pk, &ci, VK_GRAPHICS_PIPELINE_LIBRARY_PRE_RASTERIZATION_SHADERS_BIT_EXT, &refused, vs_key, 0))) {
            if (refused && !__atomic_load_n(&g_nlib[L_PRE], __ATOMIC_RELAXED)) {
                int first = 0;
                pthread_mutex_lock(&g_mu); int nref = ++g_pre_refused; if (!g_pre_probed) { g_pre_probed = 1; first = 1; } pthread_mutex_unlock(&g_mu);
                // DM_VK_GPL_PROBE=1 (default 0 since 2026-11-03): the probe makes ~11-13 libraries synchronously on the replay thread, a 1-6 s hitch in the middle of a frame at
                // every run's first refusal; it is a one-off diagnostic run (android/STUTTER-TEST.md step 1), not something every run should pay for
                if (first && VKA_ENV("DM_VK_GPL_PROBE", 0)) {
                    unsigned a = pre_probe(&ci_probe, P, pre, npre, fs, (VkResult)refused);
                    if (a) { pthread_mutex_lock(&g_mu); g_pre_adapt = a; for (int i = L_PRE; i < NLIB; i += L_PREFS - L_PRE) { free(g_lib[i].e); g_lib[i].e = NULL; g_lib[i].cap = g_lib[i].n = 0; } pthread_mutex_unlock(&g_mu); }   // (the refused pre-rasterization entries: tried again with the adaptation)
                }
                int giveup = VKA_ENV("DM_VK_GPL_GIVEUP", 3);
                if (!g_pre_adapt && giveup > 0 && nref >= giveup && !atomic_exchange(&g_gpl_off, 1))
                    VLOG("graphics pipeline libraries: off for this run: %d pre-rasterization libraries refused and none made (the probe found nothing to adopt); a pipeline the cache lacks is made whole (DM_VK_GPL_GIVEUP=0 keeps trying)", nref);
            }
            return VK_NULL_HANDLE;
        }
        VkGraphicsPipelineCreateInfo cf = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &ri0, .stageCount = fs ? 1 : 0, .pStages = fs, .pMultisampleState = &P->ms,
                                           .pDepthStencilState = &P->ds, .pDynamicState = &dy[L_FS], .layout = P->ci.layout, .renderPass = rp};
        if (!(part[nparts++] = lib_make(L_FS, &fk, sizeof fk, &cf, VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_SHADER_BIT_EXT, NULL, 0, fs_key))) return VK_NULL_HANDLE;
    }
    {   fokey key; memset(&key, 0, sizeof key);
        memcpy(key.cfmt, k->cfmt, sizeof key.cfmt); key.dfmt = k->dfmt; key.sfmt = k->sfmt; key.ncolor = k->ncolor; key.samples = (uint8_t)P->ms.rasterizationSamples; key.a2c = k->a2c;
        key.logic_en = k->logic_en; key.logic_op = k->logic_op; key.vin_static = (uint8_t)k->vin_static; memcpy(key.att, k->att, sizeof key.att);
        VkGraphicsPipelineCreateInfo ci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &P->ri, .pMultisampleState = &P->ms, .pColorBlendState = &P->bs, .pDynamicState = &dy[L_FO],
                                           .renderPass = rp};   // (with a render pass the formats come from it; P->ri is then ignored)
        if (!(part[nparts++] = lib_make(L_FO, &key, sizeof key, &ci, VK_GRAPHICS_PIPELINE_LIBRARY_FRAGMENT_OUTPUT_INTERFACE_BIT_EXT, NULL, 0, 0))) return VK_NULL_HANDLE; }
    VkPipelineLibraryCreateInfoKHR libs = {VK_STRUCTURE_TYPE_PIPELINE_LIBRARY_CREATE_INFO_KHR, .libraryCount = nparts, .pLibraries = part};
    VkGraphicsPipelineCreateInfo ci = {VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO, .pNext = &libs, .layout = P->ci.layout, .renderPass = rp};   // no LINK_TIME_OPTIMIZATION: the fast link
    uint64_t t0 = now_ns();
    int bs = build_begin("graphics pipeline (no cache)", vs_key, fs_key);
    VkPipeline p = VK_NULL_HANDLE; VkResult r = vk.vkCreateGraphicsPipelines(V.dev, VK_NULL_HANDLE, 1, &ci, NULL, &p);
    build_end(bs);
    pthread_mutex_lock(&g_mu); g_link_ms += (now_ns() - t0) / 1e6; if (!r) { g_nlinked++; __atomic_store_n(&g_nlinked_pub, g_nlinked, __ATOMIC_RELAXED); } pthread_mutex_unlock(&g_mu);
    if (r) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VRED("graphics pipeline link: %d; the whole pipeline is made instead", r); return VK_NULL_HANDLE; }
    return p;
}

// DM_VK_PREWARM_OVERLAP=1: every background compile on its own, ungated (the default on drivers other than Turnip before 2026-11-11); default 0: the gate below
static int pso_overlap(void) { return VKA_ENV("DM_VK_PREWARM_OVERLAP", 0) != 0; }
static int pso_heavy_ms(void) { return VKA_ENV("DM_VK_PREWARM_HEAVY_MS", 1000); }
static uint64_t pso_heavy_ns(void) { int ms = pso_heavy_ms(); return ms > 0 ? (uint64_t)ms * 1000000ull : 0; }

// Whether a pipeline thread holds its next compile: while a build anywhere in the process (frame path, asynchronous, prewarm) has run for heavy_ns or more, or while
// another build of the same pre-rasterization or compute shader (key) runs.
static _Atomic int g_gate_hs;
static int pw_heavy_hold(uint64_t key, uint64_t heavy_ns) {
    // (a long one's hold for another long one: not while the gate lets several run, vkpg_heavy_slots in the boot hold)
    uint64_t t = now_ns(); int mine = key && heavy_has(key) && atomic_load_explicit(&g_gate_hs, memory_order_relaxed) <= 1;
    for (int i = 0; i < NBUILD; i++) {
        if (atomic_load(&g_build[i].tid) <= 0) continue;
        uint64_t vs = atomic_load(&g_build[i].vs);
        uint64_t fs = atomic_load(&g_build[i].fs);
        if (t - atomic_load(&g_build[i].t0) >= heavy_ns || (key && (vs == key || fs == key)) || (mine && ((vs && heavy_has(vs)) || (fs && heavy_has(fs))))) return 1;
    }
    return 0;
}
// The background compiles' gate (vka_psogate.h): the asynchronous threads' compiles (draws wait for them) first, the optimizer's and prewarm's after them, as many at once
// as MemAvailable and the memory maps' headroom allow (DM_VK_PSO_SLOTS at most, default 4; 1 on Turnip, gate_cap), a shader known to compile long (.heavy) alone. It replaced one mutex
// (g_pw_one) that on Turnip ran every background compile one at a time in whatever order the threads reached it: with Ocarina of Time's market, 431 pipelines that
// draws waited for queued behind 751 prewarm keys, and after them still drained at one pipeline at a time with 1.7 GB of memory and half the maps budget free.
// The memory and maps it reads are refreshed at most every 500 ms, by the thread that finds them stale, outside the gate's lock (/proc/self/maps takes milliseconds)
static uint64_t mem_avail_mb(void);
int plat_maps_count(int *max);
static pthread_mutex_t g_gate_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_gate_cv = PTHREAD_COND_INITIALIZER;
static vkpg_state g_gate; static _Atomic int g_gate_slots = 1, g_gate_slots_logged, g_gate_maps = -1, g_gate_mx; static _Atomic uint64_t g_gate_spec_held; static _Atomic uint64_t g_gate_t, g_gate_frame_wait_ns, g_gate_spec_wait_ns;
static _Atomic int g_gate_reserve_held;
static _Atomic int g_gate_hs = 1;   // long compiles allowed at once (vkpg_heavy_slots in the boot hold, else 1): gate_enter_pct, pw_heavy_hold, prep_diag
// DM_VK_PSO_SLOTS's default: 2 on Turnip (driverID), 4 elsewhere (vka_psogate.h vkpg_cap_default)
// RAM saver Strong (DM_VK_RAM_SAVER=2) keeps it at 1 everywhere: each compile in the driver holds tens to hundreds of MiB while it runs
// During the boot hold (g_prep, prep_wait below) the cap is DM_VK_PREPARE_SLOTS (4) if that is more, on Turnip too since build 506. Turnip's own cap came from
// device losses while Mario Kart World loaded (docs/reference/rendering.md "Concurrent background pipeline compiles lose the device on Turnip": Adreno 840, the
// game submitting beside the compiles); in the hold the game submits nothing, its replay thread waits in prep_wait at its next pipeline (Ocarina of Time's cold hold,
// build 504: no frame, pace or submission line in its 90 s). With the cap of 2 that hold made 3,723 records in 90 s, the after-hold thread the rest in 10 minutes
// of play. vkpg_slots still gives fewer while MemAvailable or the memory maps' headroom are short, a known long compile still runs alone, and RAM saver Strong keeps 1
static _Atomic int g_prep;
static _Atomic int g_pw_hold_threads;   // (build 512) the prewarm threads of a cold boot hold (pw_start): the hold's slots are at least as many
static int prep_raises(void) { return VKA_ENV("DM_VK_RAM_SAVER", 0) < 2; }
static int gate_cap(void) {
    int strong = VKA_ENV("DM_VK_RAM_SAVER", 0) >= 2, cap = VKA_ENV("DM_VK_PSO_SLOTS", strong ? 1 : vkpg_cap_default(V.driver_id == VK_DRIVER_ID_MESA_TURNIP));
    if (atomic_load_explicit(&g_prep, memory_order_relaxed) && prep_raises()) { int ht = atomic_load(&g_pw_hold_threads), p = VKA_ENV("DM_VK_PREPARE_SLOTS", ht > VKPG_CAP ? ht : VKPG_CAP); if (p > cap) cap = p; }
    return cap;
}
static int gate_slots(void) {
    uint64_t t = now_ns(), last = atomic_load(&g_gate_t);
    if ((!last || t - last >= 500000000ull) && atomic_compare_exchange_strong(&g_gate_t, &last, t)) {
        int mx = 0, maps = plat_maps_count(&mx);
        uint64_t av = mem_avail_mb();
        int reserve = VKA_ENV("DM_VK_IMG_RESERVE_MB", 0), held = atomic_load(&g_gate_reserve_held);
        int hold = reserve > 0 && VKA_ENV("DM_VK_RAM_SAVER", 0) >= 2 &&
                   (av ? av < (uint64_t)reserve + (held ? 256u : 0u) : held);
        if (hold != held) {
            atomic_store(&g_gate_reserve_held, hold);
            VLOG("speculative pipeline compiles %s: MemAvailable %llu MiB (reserve %d MiB)",
                 hold ? "held" : "resumed", (unsigned long long)av, reserve);
        }
        // (build 512) in the boot hold a compile counts VKPG_PREP_MAPS_PER maps against the budget, not VKPG_MAPS_PER (the cold holds' measure, vka_psogate.h)
        int cap = gate_cap(), n = vkpg_slots_per(av, maps, mx, cap, atomic_load(&g_prep) && prep_raises() ? VKPG_PREP_MAPS_PER : VKPG_MAPS_PER), was = atomic_exchange(&g_gate_slots, n);
        atomic_store(&g_gate_maps, maps); atomic_store(&g_gate_mx, mx);
        if ((n != was || !last) && atomic_fetch_add(&g_gate_slots_logged, 1) < 32)
            VLOG("background pipeline compiles: %d at once (was %d): MemAvailable %llu MiB, memory maps %d of %d (DM_VK_PSO_SLOTS at most %d%s)", n, was, (unsigned long long)av, maps, mx,
                 cap, atomic_load(&g_prep) && prep_raises() ? ", DM_VK_PREPARE_SLOTS while the boot hold runs" : getenv("DM_VK_PSO_SLOTS") ? "" : VKA_ENV("DM_VK_RAM_SAVER", 0) >= 2 ? ", 1 by default with RAM saver Strong" : V.driver_id == VK_DRIVER_ID_MESA_TURNIP ? ", 2 on Turnip by default outside the boot hold" : "");
    }
    return atomic_load(&g_gate_slots);   // (an Android memory warning: vkpg_trim_slots in gate_enter_pct)
}
static int *gate_waiters(vkpg_state *g, int frame, int heavy) {
    if (frame == VKPG_REQUIRED) return &g->required_wait;
    if (frame == VKPG_FRAME) return heavy ? &g->frame_heavy_wait : &g->frame_wait;
    return heavy ? &g->spec_heavy_wait : &g->spec_wait;
}
// spec_pct: the share of vm.max_map_count a speculative compile waits over (DM_VK_SPEC_MAPS_PCT for prewarm; the optimizer's own, gate_enter_opt)
static int spec_frame_slot(void) { static int on = -1; if (on < 0) on = VKA_ENV("DM_VK_SPEC_FRAME_SLOT", 1) != 0; return on; }
static int gate_enter_pct(int frame, int heavy, int spec_pct) {
    if (pso_overlap()) return -1;
    uint64_t t0 = now_ns(); int waited = 0;
    for (;;) {
        int slots = vkpg_trim_slots(gate_slots(), vka_mem_trim_active() != 0, frame);   // (outside the lock: a refresh reads /proc/self/maps)
        // (build 499) Out of the boot hold a background compile (prewarm, optimizer) leaves one of two or more slots to the frame's: the frame's compiles wait for a slot
        // (vkpg_may_enter), and a background compile of 0.1-0.5 s in each of them was a frame's wait. DM_VK_SPEC_FRAME_SLOT=0: as before
        if (!frame && slots >= 2 && !atomic_load_explicit(&g_prep, memory_order_relaxed) && spec_frame_slot()) slots--;
        pthread_mutex_lock(&g_gate_mu);
        vkpg_state o = g_gate;   // the others: this thread's own wait left out
        if (waited) (*gate_waiters(&o, frame, heavy))--;
        // a speculative compile waits while the maps are over vkpg_spec_ok's share (the count is the slots' own, read every 0.5 s); the frame's never does
        int held = !frame && !vkpg_spec_ok(atomic_load(&g_gate_maps), atomic_load(&g_gate_mx), spec_pct);
        if (held && !atomic_exchange(&g_gate_spec_held, 1))
            VLOG("speculative pipeline compiles (prewarm, optimizer) wait: memory maps %d of %d (from %d %% of vm.max_map_count; the driver's compiles leave maps behind), the frame's compiles go on",
                 atomic_load(&g_gate_maps), atomic_load(&g_gate_mx), spec_pct);
        int burst = !frame && (atomic_load(&g_gate_reserve_held) || vka_pso_image_burst_active() || vka_mem_trim_active());
        // (build 511) In the boot hold a long compile runs beside others while the maps have room (vkpg_heavy_slots); DM_VK_PREPARE_HEAVY=0: alone, as outside it
        int hs = atomic_load_explicit(&g_prep, memory_order_relaxed) && prep_raises() && VKA_ENV("DM_VK_PREPARE_HEAVY", 1) ? vkpg_heavy_slots(atomic_load(&g_gate_maps), atomic_load(&g_gate_mx)) : 1;
        atomic_store_explicit(&g_gate_hs, hs, memory_order_relaxed);
        if (!held && !burst && vkpg_may_enter_h(&o, slots, frame, heavy, hs)) break;   // (with the lock held)
        if (!waited) { waited = 1; (*gate_waiters(&g_gate, frame, heavy))++; }
        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_nsec += 250000000; if (ts.tv_nsec >= 1000000000) { ts.tv_sec++; ts.tv_nsec -= 1000000000; }
        pthread_cond_timedwait(&g_gate_cv, &g_gate_mu, &ts);   // (timed: memory freed elsewhere raises the slots without a gate_leave)
        pthread_mutex_unlock(&g_gate_mu);
        if (frame != VKPG_REQUIRED) pause_point();
    }
    if (waited) (*gate_waiters(&g_gate, frame, heavy))--;
    g_gate.busy++; if (heavy) g_gate.heavy_busy++;
    pthread_mutex_unlock(&g_gate_mu);
    if (waited) atomic_fetch_add(frame ? &g_gate_frame_wait_ns : &g_gate_spec_wait_ns, now_ns() - t0);
    return heavy ? 1 : 0;
}
static int gate_enter(int frame, int heavy) { return gate_enter_pct(frame, heavy, VKA_ENV("DM_VK_SPEC_MAPS_PCT", VKPG_SPEC_PCT)); }
// The optimizer's compiles replace linked pipelines that draw every frame (the [longframe] line's "draws with a hybrid pipeline"), so they wait over a share of their own:
// DM_VK_OPT_MAPS_PCT (default 60, never under DM_VK_SPEC_MAPS_PCT; 0 = never held). Ocarina of Time on Turnip keeps about 40 % of the maps in Hyrule Field, so a share of
// 35 (RAM saver Strong's DM_VK_SPEC_MAPS_PCT) held the optimizer for the whole run: "53 linked, 0 optimized in the background, 53 waiting" (build 380 log)
static int gate_enter_opt(int heavy) {
    int sp = VKA_ENV("DM_VK_SPEC_MAPS_PCT", VKPG_SPEC_PCT), op = VKA_ENV("DM_VK_OPT_MAPS_PCT", 60);
    return gate_enter_pct(0, heavy, op <= 0 || sp <= 0 ? 0 : op > sp ? op : sp);
}
static void gate_leave(int tok) {
    if (tok < 0) return;
    pthread_mutex_lock(&g_gate_mu);
    g_gate.busy--; if (tok) g_gate.heavy_busy--;
    pthread_cond_broadcast(&g_gate_cv);
    pthread_mutex_unlock(&g_gate_mu);
}
// A job's shaders against the .heavy list: its pre-rasterization (or compute) shader or its fragment shader
static int gate_heavy(const vka_shader *pre, const vka_shader *fs) { return (pre && heavy_has(pre->key)) || (fs && heavy_has(fs->key)); }
// The hold of pw_heavy_hold inside the gate: another build of the same shader (the driver would compile it twice), or a known long one outside the gate (the frame
// path's own compute and mesh pipelines). Its age clause (any build past DM_VK_PREWARM_HEAVY_MS) is the ungated threads' only: in the gate the slots already follow
// memory and the maps, and the age clause made every slot wait for any 1 s compile (most of the market's whole pipelines on Turnip took 1-3 s). The time held, ns
static uint64_t gate_hold(int tok, uint64_t key) {
    uint64_t h = pso_heavy_ns(), t0 = 0;
    if (!h) return 0;
    if (tok >= 0) h = UINT64_MAX;
    while (pw_heavy_hold(key, h)) { if (!t0) t0 = now_ns(); usleep(50000); pause_point(); }
    return t0 ? now_ns() - t0 : 0;
}

// The background thread that makes the optimized pipelines, one after another, oldest first; each takes its linked pipeline's place in its map entry
typedef struct opt_job { struct opt_job *next; gval *g; vka_shader *sh[VKA_NSTAGE]; vka_layout lay; vka_gkey k; } opt_job;
static opt_job *g_opt_head, **g_opt_tail = &g_opt_head; static pthread_mutex_t g_opt_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_opt_cv = PTHREAD_COND_INITIALIZER;
static uint64_t g_opt_waiting;
// ---------- Compiler threads' cores (build 509) ----------
// A thread starts with the cores of the thread that made it. The compiler threads are made by the replay thread, and the launcher pins that one to the fastest cores
// alone (Native.pinThreads: the replay thread "vk-replay" to the cores at the top clock, a single core on a Snapdragon 8 Gen 2), while it leaves threads of other
// names where they are. So every prewarm, asynchronous, optimizer and waiting thread shared that one core with the replay thread: build 508's cold boot holds
// (Ocarina of Time, AYN Thor Max, 2026-12-06) ran 4 prewarm threads all on cpu7, the process at 1.04-1.06 cores, each thread 15-45 % of the time on the core and
// 40-55 % runnable waiting for it, so 4 compiles at once took about 1.2 s each where one took 0.33 s, and in play the asynchronous compiles took the replay thread's core.
// A compiler thread now takes every core but those the replay thread is pinned to (when that is a part of them), and the prewarm threads in the boot hold, where
// the replay thread waits for them, every core. Android puts every thread back on all cores when the app goes to the background and back
int vka_rec_tid(void);   // vka_exec.c: the replay (recording) thread
static void vka_compiler_place(int all) {
    long n = sysconf(_SC_NPROCESSORS_CONF); if (n < 1) return; if (n > CPU_SETSIZE) n = CPU_SETSIZE;
    cpu_set_t every, rep, to; CPU_ZERO(&every); for (int c = 0; c < n; c++) CPU_SET(c, &every);
    to = every; int left = 0;
    int rt = all ? 0 : vka_rec_tid();
    if (rt > 0 && rt != (int)gettid() && !sched_getaffinity(rt, sizeof rep, &rep)) {
        cpu_set_t x; CPU_AND(&x, &rep, &every);
        if (CPU_COUNT(&x) && CPU_COUNT(&x) < CPU_COUNT(&every)) { CPU_XOR(&to, &every, &x); left = CPU_COUNT(&x); }
    }
    int r = sched_setaffinity(0, sizeof to, &to);
    static _Atomic int logged[2]; if (!atomic_exchange(&logged[all ? 1 : 0], 1))
        VLOG("compiler threads %s: %d of %ld cores%s%s", all ? "in the boot hold" : "beside the game", CPU_COUNT(&to), n,
             left ? ", the replay thread's pinned cores left to it" : all ? " (the replay thread waits for them)" : "", r ? " (sched_setaffinity refused)" : "");
}
static void *opt_main(void *a) {
    (void)a; pthread_setname_np(pthread_self(), "vk-psopt"); vka_fp_host("vk-psopt"); vka_compiler_place(0);
    // Under the game's threads, as the prewarm and asynchronous threads: nothing waits for an optimized pipeline (its linked one draws meanwhile). Before 2026-11-10 it kept
    // the priority of the thread that queued its first job: nice 10 when that was an asynchronous thread, but the replay thread's -8 without DM_VK_PSO_ASYNC (the default),
    // so every optimized compile (60-130 ms each on Turnip) competed with the recording and the game's threads for a core
    // Build 499: nice 19, and paced (DM_VK_OPT_PACE, default 1): a job waits while a frame was late within the last second (at most 5 s, then it goes), and with the
    // CPU at DM_VK_OPT_HOT_C (default 90) or more it rests as long as its compile took. A cold cache queues thousands of jobs (pw_link_now), and the optimizer was the
    // busiest thread of a 184 ms frame with the CPU at 94 C (AYN Thor Max, 2026-12-05); nothing waits for its pipelines, the linked ones draw meanwhile. While the boot
    // hold runs it waits: the hold's slots go to the prewarm's links
    setpriority(PRIO_PROCESS, 0, 19); atomic_store(&g_bg_tid[1], gettid());
    int pace = VKA_ENV("DM_VK_OPT_PACE", 1) != 0, hot_c = VKA_ENV("DM_VK_OPT_HOT_C", 90);
    for (;;) {
        pause_point();
        while (pace && atomic_load(&g_prep)) { usleep(200000); pause_point(); }   // (the boot hold: its slots for the prewarm's links, which cover more records)
        if (pace) { uint64_t w0 = now_ns(); extern _Atomic int64_t vka_late_ns;
                    while (now_ns() - w0 < 5000000000ull && now_ns() - (uint64_t)atomic_load(&vka_late_ns) < 1000000000ull) { usleep(100000); pause_point(); } }
        pthread_mutex_lock(&g_opt_mu);
        while (!g_opt_head) pthread_cond_wait(&g_opt_cv, &g_opt_mu);
        opt_job *j = g_opt_head; g_opt_head = j->next; if (!g_opt_head) g_opt_tail = &g_opt_head;
        pthread_mutex_unlock(&g_opt_mu);
        const vka_shader *pre = j->sh[7] ? j->sh[7] : j->sh[0];
        uint64_t key = pre ? pre->key : (j->sh[1] ? j->sh[1]->key : 0);
        int left = unf_has(key);   // its compile did not finish in an earlier run (unf_load): the linked pipeline stays
        int tok = left ? -1 : gate_enter_opt(gate_heavy(pre, j->sh[1]));   // speculative (its linked pipeline draws meanwhile), with its own maps share
        if (!left) gate_hold(tok, key);
        pstate *P = left ? NULL : calloc(1, sizeof *P);
        if (P) spec_begin(key);
        uint64_t jt0 = now_ns();
        VkPipeline p = P && pstate_fill(P, j->sh, &j->lay, &j->k) ? full_pipeline(P, j->sh, " in the background") : VK_NULL_HANDLE;
        uint64_t jns = now_ns() - jt0;
        if (P) spec_end(key);
        if (!left) gate_leave(tok);
        setpriority(PRIO_PROCESS, 0, 19);   // (back down if a waiting frame raised it, bg_boost)
        if (pace && hot_c > 0) { extern _Atomic int vka_cpu_c; int c = atomic_load(&vka_cpu_c); if (c >= hot_c) { struct timespec rs = {(time_t)(jns / 1000000000ull), (long)(jns % 1000000000ull)}; nanosleep(&rs, NULL); } }
        pthread_mutex_lock(&g_mu);
        if (p) { __atomic_store_n(&j->g->p, p, __ATOMIC_RELEASE); __atomic_store_n(&j->g->linked, 0, __ATOMIC_RELEASE); g_nopt++; }   // a failure keeps the linked pipeline (logged)
        g_opt_waiting--;
        pthread_mutex_unlock(&g_mu);
        pstate_free(P); free(j);
    }
    return NULL;
}
static void opt_queue(gval *g, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k) {
    static int ok;
    opt_job *j = malloc(sizeof *j); if (!j) return;
    j->next = NULL; j->g = g; memcpy(j->sh, sh, sizeof j->sh); j->lay = *lay; j->k = *k;
    if (!ok) { pthread_t th; static _Atomic int tried; if (!atomic_exchange(&tried, 1)) { ok = !vka_compiler_thread(&th, opt_main, NULL); if (ok) pthread_detach(th); else VRED("pipeline optimizer thread not started: linked pipelines stay"); } }
    if (!ok) { free(j); return; }
    pthread_mutex_lock(&g_mu); g_opt_waiting++; pthread_mutex_unlock(&g_mu);
    pthread_mutex_lock(&g_opt_mu); *g_opt_tail = j; g_opt_tail = &j->next; pthread_cond_signal(&g_opt_cv); pthread_mutex_unlock(&g_opt_mu);
}
void vka_gpl_line(char *out, size_t n) {
    pthread_mutex_lock(&g_mu);
    if (n) snprintf(out, n, "libraries %llu vertex input / %llu pre-rasterization / %llu fragment shader / %llu fragment output / %llu combined, %.0f ms; %llu linked (%.1f ms), %llu optimized in the background, %llu waiting; "
                    "cache-only tries %llu hit / %llu missed (%.0f ms in the misses)%s",
                    (unsigned long long)g_nlib[L_VI], (unsigned long long)g_nlib[L_PRE], (unsigned long long)g_nlib[L_FS], (unsigned long long)g_nlib[L_FO], (unsigned long long)g_nlib[L_PREFS], g_lib_ms,
                    (unsigned long long)g_nlinked, g_link_ms, (unsigned long long)g_nopt, (unsigned long long)g_opt_waiting, (unsigned long long)g_probe_hit, (unsigned long long)g_probe_miss,
                    g_probe_miss_ns / 1e6, atomic_load(&g_gpl_off) ? "; OFF for this run (pre-rasterization refused)" : "");
    pthread_mutex_unlock(&g_mu);
}

// ---------- The prewarm list (2026-11-03) ----------
// The pipeline keys a run made on its frame path, kept beside the pipeline cache, one list per driver (vk_pipelines-<driver>.keys, vka_fpenv.h vka_pwlist_name) and made again by DM_VK_PREWARM background threads (default 2, nice 10)
// as soon as the next run makes its first pipeline: by the time the game reaches a scene, the pipelines it needs are in the map, and the frame path neither compiles nor
// even reads the cache for them. With the driver's pipeline cache warm each costs 1-4 ms on a background core; with it cold (a new driver) each is a compile, still off the
// frame path. A key names shaders by their library key and the state bytes (vka_gkey), not driver code, so one list serves every driver and survives a shader library
// change (a shader that is no longer in the library drops its records). Records whose shaders are missing are dropped at the next save; the list keeps at most
// DM_VK_PREWARM_KEEP records (default 16384), and a run makes at most DM_VK_PREWARM_MAX of them (default 8192): about 1 KB of host memory each, plus the driver's pipeline
// inst[0] / inst[1]: an instanced run's pipeline (vka_draw.c): its vertex / pixel shader is the variant of key[0] / key[1] for the uniform block in slot inst - 1 of the shader's
// own binding range (binding stage * DMSH_VK_STAGE_BINDINGS + slot; 0: the shader itself).
// Older lists have zeros there; an older build reading a newer list makes the plain pipeline of such a record, which is harmless
// The records' format, their check and the layout fingerprint: vka_pwlist.h
static pthread_mutex_t g_pw_mu = PTHREAD_MUTEX_INITIALIZER;
static uint8_t *g_pw_buf; static size_t g_pw_len, g_pw_cap; static uint32_t g_pw_n; static int g_pw_dirty;   // every record (loaded, then new), under g_pw_mu
static uint64_t *g_pw_set; static size_t g_pw_setcap, g_pw_setn;   // their hashes
static _Thread_local uint64_t tl_pwh;   // the record a prewarm thread is making (gfx_obtain keeps it in the pipeline's gval)
static uint8_t *g_pw_load; static size_t g_pw_load_len; static uint32_t g_pw_load_n;   // the loaded records, read by the prewarm threads (not changed after pw_load)
static _Atomic uint32_t g_pw_next, g_pw_next_mesh, g_pw_tix, g_pw_done, g_pw_made, g_pw_had, g_pw_bad; static int g_pw_threads; static uint64_t g_pw_t0; static uint32_t g_pw_seed_n;
static size_t pw_size(const pwrec *r) { return vka_pw_size(r); }
static int pw_set_add(uint64_t h) {   // 1 = new
    if (!h) h = 1;
    if (2 * (g_pw_setn + 1) > g_pw_setcap) {
        size_t nc = g_pw_setcap ? 2 * g_pw_setcap : 1024; uint64_t *n = calloc(nc, sizeof *n); if (!n) return 0;
        for (size_t i = 0; i < g_pw_setcap; i++) if (g_pw_set[i]) { size_t j = g_pw_set[i] & (nc - 1); while (n[j]) j = (j + 1) & (nc - 1); n[j] = g_pw_set[i]; }
        free(g_pw_set); g_pw_set = n; g_pw_setcap = nc;
    }
    size_t j = h & (g_pw_setcap - 1);
    for (; g_pw_set[j]; j = (j + 1) & (g_pw_setcap - 1)) if (g_pw_set[j] == h) return 0;
    g_pw_set[j] = h; g_pw_setn++; return 1;
}
static int hset_add(uint64_t **set, size_t *cap, size_t *n, uint64_t h) {   // 1 = new
    if (!h) h = 1;
    if (2 * (*n + 1) > *cap) {
        size_t nc = *cap ? 2 * *cap : 1024; uint64_t *t = calloc(nc, sizeof *t); if (!t) return 0;
        for (size_t i = 0; i < *cap; i++) if ((*set)[i]) { size_t j = (*set)[i] & (nc - 1); while (t[j]) j = (j + 1) & (nc - 1); t[j] = (*set)[i]; }
        free(*set); *set = t; *cap = nc;
    }
    size_t j = h & (*cap - 1);
    for (; (*set)[j]; j = (j + 1) & (*cap - 1)) if ((*set)[j] == h) return 0;
    (*set)[j] = h; (*n)++; return 1;
}
static int hset_has(const uint64_t *set, size_t cap, uint64_t h) {
    if (!cap) return 0;
    if (!h) h = 1;
    for (size_t j = h & (cap - 1); set[j]; j = (j + 1) & (cap - 1)) if (set[j] == h) return 1;
    return 0;
}
// A record a draw used this run (the first draw of a prewarm-made pipeline, gval_use; or the frame path made it, pw_note): pw_save writes the used records last, so the
// list runs from the longest unused to the most recently used, and the next run's prewarm makes only the newest DM_VK_PREWARM_RECENT vertex records (pw_load)
static void pw_mark_used(uint64_t h) {
    pthread_mutex_lock(&g_pw_mu);
    if (hset_add(&g_pw_uset, &g_pw_usetcap, &g_pw_usetn, h)) g_pw_dirty = 1;
    pthread_mutex_unlock(&g_pw_mu);
}
// Every record is kept in memory for the run (the loaded ones first, then the new ones); DM_VK_PREWARM_KEEP applies when the list is written (pw_save keeps the newest).
// The cap was checked here against the count including the loaded records, so a list that had reached it took no new key ever again: it froze
static void pw_append(const pwrec *r, const void *kb) {   // caller holds g_pw_mu
    size_t sz = pw_size(r);
    if (g_pw_len + sz > g_pw_cap) { size_t nc = g_pw_cap ? 2 * g_pw_cap : 65536; while (nc < g_pw_len + sz) nc *= 2; uint8_t *n = realloc(g_pw_buf, nc); if (!n) return; g_pw_buf = n; g_pw_cap = nc; }
    memcpy(g_pw_buf + g_pw_len, r, sizeof *r); memset(g_pw_buf + g_pw_len + sizeof *r, 0, sz - sizeof *r); memcpy(g_pw_buf + g_pw_len + sizeof *r, kb, r->klen);
    g_pw_len += sz; g_pw_n++;
}
// A graphics pipeline's stages as a record's five slots (vka_pwlist.h): a vertex pipeline's are its first five, a mesh pipeline's mesh, fragment and task
static void pw_slots(vka_shader *const sh[VKA_NSTAGE], vka_shader *s5[5], int *kind) {
    if (sh[7]) { *kind = VKA_PW_MESH; s5[0] = sh[7]; s5[1] = sh[1]; s5[2] = sh[6]; s5[3] = s5[4] = NULL; }
    else { *kind = VKA_PW_GFX; for (int i = 0; i < 5; i++) s5[i] = sh[i]; }
}
// A pipeline the frame path made: into the list unless it is there. sh: the record's five slots (vertex: sh[0..4]; mesh: mesh, fragment, task; compute: the shader)
static void pw_note(int kind, vka_shader *const sh[5], const void *kb, uint32_t klen) {
    if (!g_pw_path[0]) return;
    pwrec r; memset(&r, 0, sizeof r); r.kind = (uint8_t)kind; r.klen = klen;
    for (int i = 0; i < 5; i++) {   // an instanced variant: its base key and its binding, so the next run makes it ahead too (its pipeline was a frame-path hitch every run)
        if (!vka_shader_is_variant(sh[i])) { r.key[i] = sh[i] ? sh[i]->key : 0; continue; }
        uint32_t lo = sh[i]->e->stage * DMSH_VK_STAGE_BINDINGS, b = sh[i]->inst_bind - 1;
        if (kind != VKA_PW_GFX || i > 1 || !sh[i]->inst_bind || b < lo || b - lo >= DMSH_VK_STAGE_BINDINGS) return;
        r.key[i] = sh[i]->e->key; r.inst[i] = (uint8_t)(b - lo + 1);
    }
    uint64_t h = vka_pw_hash(&r, kb);
    pthread_mutex_lock(&g_pw_mu);
    if (pw_set_add(h)) { pw_append(&r, kb); g_pw_dirty = 1; }
    if (hset_add(&g_pw_uset, &g_pw_usetcap, &g_pw_usetn, h)) g_pw_dirty = 1;   // (made on the frame path: used)
    pthread_mutex_unlock(&g_pw_mu);
}
// A compute pipeline the frame path made: its record, with the retype masks as key bytes when its images are retyped (vka_pwlist.h VKA_PW_CS_MASKS), so the next run's
// prewarm makes the module its dispatches use, not the base one they do not
static void pw_note_cs(vka_shader *cs, uint64_t umask, uint64_t smask) {
    vka_shader *s5[5] = {cs, NULL, NULL, NULL, NULL}; uint64_t m[2] = {umask, smask};
    if (umask | smask) pw_note(VKA_PW_CS, s5, m, VKA_PW_CS_MASKS); else pw_note(VKA_PW_CS, s5, "", 0);
}
// The records of one list into the run's (caller holds g_pw_mu), those already there skipped: the count taken, *skipped those with impossible values. -1 = not read (*why)
static int pw_take(const uint8_t *d, size_t len, uint32_t *skipped, const char **why) {
    size_t o; uint32_t want, n = 0, took = 0; int e = vka_pw_header(d, len, &o, &want);
    if (e) { *why = e == VKA_PW_LAYOUT ? "another key layout (an older or newer host)" : e == VKA_PW_FORMAT ? "another format" : "too short"; return -1; }
    pwrec r; const uint8_t *kb; int ok;
    while (n < want && vka_pw_next(d, len, &o, &r, &kb, &ok)) {
        n++;
        if (!ok) { (*skipped)++; continue; }
        r.bad = 0;
        if (pw_set_add(vka_pw_hash(&r, kb))) { pw_append(&r, kb); took++; }
    }
    return (int)took;
}
// The profile's measured slow mesh-emulation compute pipelines go first so that the boot hold can reach them even with a large local list.
static int pw_seed_compute(void) {   // caller holds g_pw_mu
    if (!V.memu || V.driver_id != VK_DRIVER_ID_MESA_TURNIP || V.props.vendorID != 0x5143 || V.props.deviceID != 0x43050a01) return 0;
    uint32_t first = g_pw_n;
    for (size_t i = 0; i < dm_vk_prewarm_compute_seed_len; i++) {
        pwrec r = {.kind = VKA_PW_CS, .key = {dm_vk_prewarm_compute_seed[i]}};
        if (pw_set_add(vka_pw_hash(&r, ""))) pw_append(&r, "");
    }
    return (int)(g_pw_n - first);
}
// The run's list: priority compute seeds, this device's own <cache>.keys, then the rest of the profile's seed records.
// DM_VK_PREWARM_SEED=0 disables both forms of profile seed. The worker resolves the shader keys against the active library.
#ifdef DM_VK_BUILD_RECIPES
// Build-specific pipeline recipes (Banana Native b9960c3a, GPL; adapted from Asterwake captures: android/PREWARM-NOTICE.txt). These records belong only to the startup queue. The persistent list keeps its original
// offsets and gains a recipe only when the game actually requests that pipeline.
static size_t g_pw_history_len;
static void pw_build_recipes(void) {
    if (!dm_vk_recipes_len || !dm_vk_recipe_modules_n) return;   // (the common host: the profile library registered none)
    for (size_t i = 0; i < dm_vk_recipe_modules_n; i++) {
        int j = 0;
        while (j < g_nmod && strcmp(g_mod[j].name, dm_vk_recipe_modules[i].name)) j++;
        if (j == g_nmod || strcmp(g_mod[j].build_id, dm_vk_recipe_modules[i].id)) {
            VLOG("prewarm recipes: %s build does not match", dm_vk_recipe_modules[i].name);
            return;
        }
    }
    size_t off;
    uint32_t count;
    if (vka_pw_header(dm_vk_recipes, dm_vk_recipes_len, &off, &count)) {
        VRED("prewarm recipes: incompatible Vulkan pipeline layout");
        return;
    }
    uint8_t *queue = realloc(g_pw_load, g_pw_load_len + dm_vk_recipes_len);
    if (!queue) return;
    g_pw_load = queue;
    uint32_t added = 0;
    for (uint32_t i = 0; i < count; i++) {
        pwrec r;
        const uint8_t *kb;
        int ok;
        size_t start = off;
        if (!vka_pw_next(dm_vk_recipes, dm_vk_recipes_len, &off, &r, &kb, &ok)) break;
        if (!ok) continue;
        if (r.kind == VKA_PW_GFX) {
            if (kb[offsetof(vka_gkey, vin_static)] != !V.vin_dyn) continue;
            if (r.key[2] && !V.geom) continue;
        }
        uint64_t h = vka_pw_hash(&r, kb);
        if (!h) h = 1;
        if (g_pw_setcap) {
            size_t j = h & (g_pw_setcap - 1);
            while (g_pw_set[j] && g_pw_set[j] != h) j = (j + 1) & (g_pw_setcap - 1);
            if (g_pw_set[j]) continue;
        }
        int stage = 0;
        while (stage < 5 && (!r.key[stage] || vka_shader_lib_has(r.key[stage]))) stage++;
        if (stage < 5) continue;
        memcpy(g_pw_load + g_pw_load_len, dm_vk_recipes + start, off - start);
        g_pw_load_len += off - start;
        added++;
    }
    g_pw_seed_n += added;
    g_pw_load_n += added;
    VLOG("prewarm recipes: %u of %u added for this build", added, count);
}
#endif

static void st_load(void); static void st_run(void); static int pw_perf_cores(void);
static void pw_load(void) {
    if (!g_pw_path[0]) return;
    uint32_t skipped = 0; const char *why = NULL; int own = -1, seed = -1;
    FILE *f = fopen(g_pw_path, "rb");
    // No list of this driver's yet: the one every driver shared before 2026-11-18 (vka_fpenv.h vka_pwlist_name), once, so an update does not start cold. It may hold
    // other drivers' keys, which this driver's list (written from it at the next save) keeps; a vertex key of the other vertex input path is not made (pw_main). The
    // shared file stays for the other drivers
    if (!f && g_pw_shared[0] && (f = fopen(g_pw_shared, "rb"))) { VLOG("prewarm list %s: none yet; the list every driver shared before, %s, taken as its start", g_pw_path, g_pw_shared); g_pw_dirty = 1; }
    uint8_t *d = NULL; long sz = 0;
    if (f) { fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET); d = sz > 0 ? malloc((size_t)sz) : NULL; if (d && fread(d, 1, (size_t)sz, f) != (size_t)sz) { free(d); d = NULL; } fclose(f); }
    pthread_mutex_lock(&g_pw_mu);
    int compute_seed = VKA_ENV("DM_VK_PREWARM_SEED", 1) ? pw_seed_compute() : 0;
    if (compute_seed) g_pw_dirty = 1;
    if (!f) VLOG("prewarm list %s: none yet (written as this run makes pipelines)", g_pw_path);
    else if ((own = d ? pw_take(d, (size_t)sz, &skipped, &why) : -1) < 0) { VLOG("prewarm list %s: %s, not used (rewritten as this run makes pipelines)", g_pw_path, d ? why : "unreadable"); g_pw_dirty = 1; }
    if (skipped) { VLOG("prewarm list %s: %u records with impossible values skipped (dropped at the next save)", g_pw_path, skipped); g_pw_dirty = 1; }
    free(d);
    // Other drivers' lists in the same folder (DM_VK_PREWARM_OTHERS, read once, default 1, 2.0.693): a key names shaders and state, not how a driver compiles them, so a new
    // driver starts with what this device played on the old one instead of making it on the frame path. Ocarina of Time on the bundled Turnip's move to Mesa main of
    // 2026-12-20 (2.0.692): the new driver's own list held 1,484 keys against the old one's 8,718, and the second start compiled on the frame path in 102 frames over 100 ms
    // (28.7 s, 8.3 s, 6.6 s, 6.4 s at worst). Their records join after this driver's own, are made ahead like its own, and stay in its list from the next save
    if (VKA_ENV("DM_VK_PREWARM_OTHERS", 1) && !getenv("DM_VK_PREWARM_FILE")) {
        char dir[1100]; snprintf(dir, sizeof dir, "%s", g_pw_path); char *sl = strrchr(dir, '/');
        if (sl) {
            *sl = 0; const char *own_name = sl + 1; DIR *dd = opendir(dir); uint32_t took_all = 0; int files = 0;
            for (struct dirent *de; dd && (de = readdir(dd)); ) {
                size_t nl = strlen(de->d_name);
                if (strncmp(de->d_name, "vk_pipelines-", 13) || nl < 18 || strcmp(de->d_name + nl - 5, ".keys") || !strcmp(de->d_name, own_name)) continue;
                char path[1400]; snprintf(path, sizeof path, "%s/%s", dir, de->d_name);
                FILE *of = fopen(path, "rb"); if (!of) continue;
                fseek(of, 0, SEEK_END); long osz = ftell(of); fseek(of, 0, SEEK_SET);
                uint8_t *od = osz > 0 && osz < (64l << 20) ? malloc((size_t)osz) : NULL;
                if (od && fread(od, 1, (size_t)osz, of) == (size_t)osz) {
                    uint32_t sk = 0; const char *ow = NULL; int t = pw_take(od, (size_t)osz, &sk, &ow);
                    if (t > 0) { took_all += (uint32_t)t; files++; g_pw_dirty = 1; }
                }
                free(od); fclose(of);
            }
            if (dd) closedir(dd);
            if (took_all) VLOG("prewarm list %s: %u keys from %d other drivers' lists in its folder taken too (DM_VK_PREWARM_OTHERS=0 leaves them out)", g_pw_path, took_all, files);
        }
    }
    if (dm_vk_prewarm_seed_len && VKA_ENV("DM_VK_PREWARM_SEED", 1)) {
        uint32_t sk = 0; const char *sw = NULL;
        seed = pw_take(dm_vk_prewarm_seed, dm_vk_prewarm_seed_len, &sk, &sw);
        if (seed < 0) VRED("prewarm seed of the profile (vk_prewarm.bin, %u bytes): %s, not used: dm/tools/vk_prewarm.py makes it again from a run of this host", (unsigned)dm_vk_prewarm_seed_len, sw);
        else if (seed) g_pw_dirty = 1;   // kept in this device's list from now on
    }
    g_pw_seed_n = (uint32_t)(compute_seed + (seed > 0 ? seed : 0));
    g_pw_load = malloc(g_pw_len ? g_pw_len : 1); if (g_pw_load) { memcpy(g_pw_load, g_pw_buf, g_pw_len); g_pw_load_len = g_pw_len; g_pw_load_n = g_pw_n; }
    // DM_VK_PREWARM_RECENT (read once; default 4096, 0 all): the vertex pipeline records the prewarm makes, the newest of the list (the most recently used, pw_save's
    // order); the older ones are left to the frame path, where the pipeline cache, kept for the run (no pc_split then), makes them in milliseconds. Every record was made
    // before: Ocarina of Time's list had grown to 13,480 (64 s of prepare warm, 90 s and more after a shader change) and their pipelines held 2.9 GB of the driver's
    // memory, which pushed 2.2-2.7 GB of the game into swap and stalled area loads 0.4-1.2 s on major page faults (AYN Thor Max, build 473). Mesh and compute records
    // are all made (2,000, the slow compiles)
    { int rec = VKA_ENV("DM_VK_PREWARM_RECENT", 4096); uint32_t ng = 0;
      for (size_t o = 0, j = 0; g_pw_load && j < g_pw_load_n; j++) { pwrec r; memcpy(&r, g_pw_load + o, sizeof r); if (r.kind != VKA_PW_CS && r.kind != VKA_PW_MESH) ng++; o += pw_size(&r); }
      g_pw_skip = rec > 0 && ng > (uint32_t)rec ? ng - (uint32_t)rec : 0; }
#ifdef DM_VK_BUILD_RECIPES
    g_pw_history_len = g_pw_load_len;   // (after the DM_VK_PREWARM_RECENT count: the recipes, appended after this device's own records, do not push its recent ones to the frame path)
    if (g_pw_load && VKA_ENV("DM_VK_PREWARM_SEED", 1) && VKA_ENV("DM_VK_PREWARM", V.qcom_old ? 0 : 4) > 0) pw_build_recipes();
#endif
    st_load();
    pthread_mutex_unlock(&g_pw_mu);
    if (compute_seed) VLOG("prewarm: %d priority mesh compute pipelines from the game profile", compute_seed);
    VLOG("prewarm list %s: %u pipeline keys (%d of earlier runs on this device, %u from the profile's seed)%s",
         g_pw_path, g_pw_load_n, own > 0 ? own : 0, g_pw_seed_n,
         g_pw_skip ? "; the oldest-used vertex records left to the frame path from the pipeline cache:" : "");
    if (g_pw_skip) VLOG("prewarm: %u vertex pipeline records made ahead (the most recently used, DM_VK_PREWARM_RECENT), %u left to the frame path; the file's pipeline cache kept for the run", g_pw_load_n - g_pw_skip, g_pw_skip);
}
static int pw_save(void) {   // the saver thread or a forced save: the list when it changed; -1 = not written
    if (!g_pw_path[0]) return 0;
    pthread_mutex_lock(&g_pw_mu);
    if (!g_pw_dirty) { pthread_mutex_unlock(&g_pw_mu); return 0; }
    // Records the prewarm threads found broken (a shader not in the library any more) are left out
    size_t len = 0; uint32_t n = 0; uint8_t *out = malloc(sizeof(pwhdr2) + g_pw_len);
    if (!out) { pthread_mutex_unlock(&g_pw_mu); return -1; }
    // At most DM_VK_PREWARM_KEEP records, the newest: the oldest loaded ones go first (a key no run has needed for a while)
    uint32_t good = 0; for (size_t o = 0; o < g_pw_len;) { pwrec r; memcpy(&r, g_pw_buf + o, sizeof r); if (!r.bad) good++; o += pw_size(&r); }
    int keep = VKA_ENV("DM_VK_PREWARM_KEEP", 16384); uint32_t drop = keep > 0 && good > (uint32_t)keep ? good - (uint32_t)keep : 0;
    // The records this run's draws did not use first (the oldest dropped first), then those they used, each in the list's order: the list runs from the longest unused
    // to the most recently used (pw_mark_used)
    for (int pass = 0; pass < 2; pass++)
        for (size_t o = 0; o < g_pw_len;) { pwrec r; memcpy(&r, g_pw_buf + o, sizeof r); size_t sz = pw_size(&r);
            if (!r.bad) { pwrec h = r; h.bad = 0; int used = hset_has(g_pw_uset, g_pw_usetcap, vka_pw_hash(&h, g_pw_buf + o + sizeof r));
                if (used == pass) { if (drop) drop--; else { memcpy(out + sizeof(pwhdr2) + len, g_pw_buf + o, sz); len += sz; n++; } } }
            o += sz; }
    g_pw_dirty = 0;
    pthread_mutex_unlock(&g_pw_mu);
    pwhdr2 h; memset(&h, 0, sizeof h); memcpy(h.magic, VKA_PW_MAGIC2, 8); h.gkey_size = sizeof(vka_gkey); h.n = n; h.layout = vka_pw_layout(); memcpy(out, &h, sizeof h);
    char tmp[1200]; snprintf(tmp, sizeof tmp, "%s.tmp", g_pw_path);
    int ok = pc_write_atomic(g_pw_path, tmp, out, sizeof h + len);
    if (!ok) { static _Atomic int k; if (atomic_fetch_add(&k, 1) < 2) VRED("prewarm list not written to %s", g_pw_path); pthread_mutex_lock(&g_pw_mu); g_pw_dirty = 1; pthread_mutex_unlock(&g_pw_mu); }
    free(out);
    return ok ? (int)n : -1;
}
static void pw_mark_bad(size_t off) {   // the record at off of the loaded list: dropped at the next save (the loaded records are the first ones of g_pw_buf, in the same order)
#ifdef DM_VK_BUILD_RECIPES
    if (off >= g_pw_history_len) return;   // never mark a later frame-path record at a transient recipe's offset
#endif
    pthread_mutex_lock(&g_pw_mu);
    if (off + sizeof(pwrec) <= g_pw_len) { g_pw_buf[off + offsetof(pwrec, bad)] = 1; g_pw_dirty = 1; }
    pthread_mutex_unlock(&g_pw_mu);
}
// Why a pipeline the frame path made was not made ahead (the first DM_VK_PREWARM_WHY of them, 64; 0 = none): the loaded list's records with the same shaders, and the
// fields in which the nearest of them differs from the key asked for. "no record with these shaders" = new to the list (an area or effect no earlier run reached: prewarm
// cannot help, only GPL or a faster compile); fields named = the list held a pipeline of the same shaders in another state (a state the key keeps that earlier runs did
// not meet, or a field the key should not keep because the pipeline does not depend on it)
// where: " on the frame path", or " in the background" for an asynchronous one (DM_VK_PSO_ASYNC; ms then counts from the miss)
static void disk_mark_drop(void);
static void pw_explain(int kind, vka_shader *const sh[5], const vka_gkey *k, uint32_t klen, double ms, int linked, const char *where) {
    if (ms < 5) return;   // (a cache hit: 2.0.751 spent all of its lines on hits of 0.0 ms and said nothing of the compiles of half a second)
    static _Atomic int nlog; int lim = VKA_ENV("DM_VK_PREWARM_WHY", 64);
    if (!g_pw_load || atomic_load(&nlog) >= lim || atomic_fetch_add(&nlog, 1) >= lim) return;
    static const struct { const char *name; size_t lo, hi; } F[] = {
        {"colour formats", offsetof(vka_gkey, cfmt), offsetof(vka_gkey, dfmt)}, {"depth format", offsetof(vka_gkey, dfmt), offsetof(vka_gkey, sfmt)},
        {"stencil format", offsetof(vka_gkey, sfmt), offsetof(vka_gkey, ncolor)}, {"colour count", offsetof(vka_gkey, ncolor), offsetof(vka_gkey, samples)},
        {"samples", offsetof(vka_gkey, samples), offsetof(vka_gkey, topo)}, {"topology", offsetof(vka_gkey, topo), offsetof(vka_gkey, poly_mode)},
        {"polygon mode", offsetof(vka_gkey, poly_mode), offsetof(vka_gkey, depth_clamp)}, {"depth clamp", offsetof(vka_gkey, depth_clamp), offsetof(vka_gkey, a2c)},
        {"alpha to coverage", offsetof(vka_gkey, a2c), offsetof(vka_gkey, logic_en)}, {"logic op", offsetof(vka_gkey, logic_en), offsetof(vka_gkey, gl_depth)},
        {"GL depth", offsetof(vka_gkey, gl_depth), offsetof(vka_gkey, fs_variant)}, {"fragment variant", offsetof(vka_gkey, fs_variant), offsetof(vka_gkey, alpha_func)},
        {"alpha func", offsetof(vka_gkey, alpha_func), offsetof(vka_gkey, gs_fx)}, {"geometry claim", offsetof(vka_gkey, gs_fx), offsetof(vka_gkey, vin_u)},
        {"vertex input retype", offsetof(vka_gkey, vin_u), offsetof(vka_gkey, tex_u)}, {"texture retype", offsetof(vka_gkey, tex_u), offsetof(vka_gkey, att)}, {"blend", offsetof(vka_gkey, att), offsetof(vka_gkey, vin_static)},
        {"static vertex input", offsetof(vka_gkey, vin_static), sizeof(vka_gkey)}};
    enum { NF = sizeof F / sizeof F[0] };
    uint64_t want[5]; for (int i = 0; i < 5; i++) want[i] = sh[i] ? sh[i]->key : 0;
    int same_sh = 0, best = -1; unsigned bestmask = 0;
    for (size_t o = 0; o + sizeof(pwrec) <= g_pw_load_len;) {
        pwrec r; memcpy(&r, g_pw_load + o, sizeof r); const uint8_t *kb = g_pw_load + o + sizeof r; o += pw_size(&r);
        if (r.kind != kind || memcmp(r.key, want, sizeof want)) continue;
        same_sh++;
        vka_gkey rk; memset(&rk, 0, sizeof rk); memcpy(&rk, kb, r.klen < sizeof rk ? r.klen : sizeof rk);
        const uint8_t *a = (const uint8_t *)&rk, *b = (const uint8_t *)k; int nd = 0; unsigned mask = 0;
        for (int f = 0; f < NF; f++) { size_t hi = F[f].hi < klen ? F[f].hi : klen; if (F[f].lo < hi && memcmp(a + F[f].lo, b + F[f].lo, hi - F[f].lo)) { nd++; mask |= 1u << f; } }
        if (best < 0 || nd < best) { best = nd; bestmask = mask; }
    }
    if (same_sh && !best && ms > 50) disk_mark_drop();   // (listed, and compiled in play all the same: the next start looks through the whole list again)
    char d[256] = ""; size_t q = 0;
    for (int f = 0; f < NF && q < sizeof d; f++) if (bestmask >> f & 1) q += (size_t)snprintf(d + q, sizeof d - q, "%s%s", q ? ", " : "", F[f].name);
    if (!same_sh) VLOG("pipeline made%s (%.1f ms%s), not in the prewarm list: no record with these shaders (%s %016llx fs %016llx; first met in this run)", where,
                       ms, linked ? ", linked" : "", kind == VKA_PW_MESH ? "mesh" : "vs", (unsigned long long)want[0], (unsigned long long)want[1]);
    else VLOG("pipeline made%s (%.1f ms%s), not in the prewarm list: %d records with these shaders, the nearest differs in %s", where,
              ms, linked ? ", linked" : "", same_sh, d[0] ? d : "nothing: the same key (the prewarm threads had not reached it yet)");
}
static gval *gfx_obtain(const gkey_full *fk, uint64_t h, size_t len, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k, int prewarm, int *made);
static VkPipeline cs_obtain(vka_shader *cs, const vka_layout *lay, int prewarm, int *made, uint64_t umask, uint64_t smask, int frame);
// MemAvailable in MiB (/proc/meminfo; 0 = not known)
static uint64_t mem_avail_mb(void) {
    FILE *f = fopen("/proc/meminfo", "r"); char line[128]; uint64_t kb = 0;
    while (f && fgets(line, sizeof line, f)) if (!strncmp(line, "MemAvailable:", 13)) { kb = strtoull(line + 13, NULL, 10); break; }
    if (f) fclose(f);
    return vka_mc_avail(kb, 10) >> 10;   // (DM_MEM_CLASS_GB)
}
// This process's memory in swap (VmSwap), MiB. (Build 497-500 read the whole phone's, SwapTotal - SwapFree: zram holds other apps' pages too, about 1.1 GB on the AYN
// Thor Max as build 500's hold ended, so its after-hold prewarm thread waited from the start and made nothing in a 21-minute run; build 487's freezes came with the
// game's own swap near 1 GB, the memory trail's "swap")
static uint64_t swap_used_mb(void) {
    FILE *f = fopen("/proc/self/status", "r"); char line[128]; uint64_t kb = 0;
    while (f && fgets(line, sizeof line, f)) if (!strncmp(line, "VmSwap:", 7)) { kb = strtoull(line + 7, NULL, 10); break; }
    if (f) fclose(f);
    return kb >> 10;
}
static _Atomic uint64_t g_pw_memwait_ns, g_pw_heavywait_ns;
// A cold pipeline cache (build 497): a driver change (build 495's patched Turnip), DM_VK_PCACHE_KEEP's reset or a new device starts it empty, and the prewarm list's records
// are compiles, not cache hits: Ocarina of Time on the AYN Thor Max (2026-12-05, build 496) had 16,320 records and a 147 MB cache, each record 0.4-0.6 s on its one
// prewarm thread (Alpine's DM_VK_PREWARM=1), 2,360 of them in the 90 s boot hold, and what the hold left the frame path compiled as the game met it (164 long frames with
// new pipelines in 9 minutes). The records' build times say which it is (g_pw_cold: 0 until it is cold, then 1): cold once PW_COLD_N of the records the prewarm made
// took over PW_COLD_MS and they are at least one in ten of those it made, at any point of the hold. (Build 497 decided on the first 16 alone, and they are the kinds
// made first, compute and the most recently used, which the cache had: "warm", while 275 vertex records after them took 100-560 ms each, AYN Thor Max, 2026-12-05.)
// Then DM_VK_PREWARM_COLD (default 1) more threads join it in the hold, and after the hold one thread goes on
// with what is left at nice 19 (DM_VK_PREWARM_COLD_BG, default 1), waiting while the phone has less than DM_VK_PREWARM_BG_MEM_MB (3072) available, more than
// DM_VK_PREWARM_BG_SWAP_MB (1024) in swap, or Android warns: the freezes build 487's after-hold prewarm was in came with swap near 1 GB. A warm cache: as before
#define PW_COLD_N 32
#define PW_COLD_MS 30
static _Atomic int g_as_depth;   // (the asynchronous queue's depth, below: the after-hold prewarm waits while it has jobs)
static _Atomic int g_pw_cold; static _Atomic uint32_t g_pw_timed, g_pw_slow; static int g_pw_base; static _Atomic uint64_t g_pw_timed_ns, g_pw_slow_ns;
// With a cold cache the prewarm makes each record as the frame path makes a miss (build 499, DM_VK_PREWARM_LINK, default 1): the whole pipeline from the cache when it
// has it, else linked from stage libraries (each shader compiled once, in its library, then a link of about a millisecond), its whole pipeline queued for the optimizer.
// Before, each record was its whole pipeline, a compile of both its shaders for that pair: 552 slow records of three runs (AYN Thor Max, 2026-12-05) compiled 402
// vertex and 478 fragment shaders in 131 s that once each would have taken 96 s, and one fragment shader 87 ms in each of at least five records. A linked pipeline draws
// a little slower until its whole one is in; the whole ones are the optimizer's, paced (opt_main)
// Default 0 from build 500: on the AYN Thor Max (2026-12-05) a stage library cost about what a whole pipeline does (788 libraries in 115 s, about 146 ms each, against
// 100-170 ms for a whole one in the prewarm), and the list's 14,162 vertex records use 8,864 vertex and 8,329 fragment shaders (1.7 records a fragment shader): linking
// would have compiled more, not less. 1: link with a cold cache, as build 499 (it never ran there: the cache was not found cold)
static int pw_link_now(void) { static int on = -1; if (on < 0) on = VKA_ENV("DM_VK_PREWARM_LINK", 0) != 0; return on && atomic_load(&g_pw_cold); }   // (g_pw_base: the threads DM_VK_PREWARM asked for)
// (build 500) Or once those slow records take half the prewarm's build time: 499's run made 4,170 records in the hold, about 7 % of them compiles, which took about
// 60 % of it (54 s of 90 in 200 of them alone), and the count rule never said cold
static void pw_cold_note(uint64_t ns) {
    if (atomic_load(&g_pw_cold)) return;
    int slow = ns > (uint64_t)PW_COLD_MS * 1000000ull;
    uint32_t sl = slow ? atomic_fetch_add(&g_pw_slow, 1) + 1 : atomic_load(&g_pw_slow), n = atomic_fetch_add(&g_pw_timed, 1) + 1;
    uint64_t sns = slow ? atomic_fetch_add(&g_pw_slow_ns, ns) + ns : atomic_load(&g_pw_slow_ns), tns = atomic_fetch_add(&g_pw_timed_ns, ns) + ns;
    if (sl < PW_COLD_N || (sl * 10 < n && sns * 2 < tns)) return;
    int was = 0;
    if (atomic_compare_exchange_strong(&g_pw_cold, &was, 1))
        VLOG("prewarm: the pipeline cache is cold (%u of the %u records the prewarm made took over %d ms, %.0f %% of its build time, %.0f s into it); more prewarm threads in the boot hold "
             "(DM_VK_PREWARM_COLD) and one after it at the lowest priority (DM_VK_PREWARM_COLD_BG)", sl, n, PW_COLD_MS, tns ? 100.0 * sns / tns : 0.0, (now_ns() - g_pw_t0) / 1e9);
}
// A record of a run that drew mesh draws through compute (vka_memu.c): a compute form or a vertex shader of a task / mesh shader, whose keys are no library keys
static int pw_memu_rec(const pwrec *r) {
    if (r->kind == VKA_PW_MESH) return 0;
    for (int s = 0; s < (r->kind == VKA_PW_CS ? 1 : 5); s++) if (r->key[s] && vka_shader_memu_key(r->key[s])) return 1;
    return 0;
}
// ---------- The boot hold (DM_VK_PREPARE) ----------
// DM_VK_PREPARE (restart; default 1; 0 off): the prewarm list (the device's keys and the profile's seed) is made before the game goes on. pw_start turns the hold on
// when it starts the prewarm threads, at the first pipeline the game needs (its first logo, before any 3D frame); the frame path's next pipeline call waits in
// prep_wait (the replay thread holds no pipeline lock there, and the game waits for its frame) until the last prewarm thread is done, the player skips
// (nxhost_pso_prepare_skip), or DM_VK_PREPARE_MAX_S (90, was 300; 0 none) passes. Meanwhile the gate admits DM_VK_PREPARE_SLOTS compiles at once, Turnip its own cap (gate_cap). With the
// pipeline cache warm a key costs milliseconds and the hold is over in a second or two; the launcher shows its screen only from DM_VK_PREPARE_SHOW_MS (1000) into the
// hold (nxhost_pso_prepare_status). Without the hold the keys were made beside the game: on Turnip, one compile at a time, a cold Donkey Kong Bananza reached its
// level about 50 s in with most of its 1,875 keys still to make, and the level's first frame made 85 pipelines on the frame path (3.3-5.0 s)
static _Atomic uint32_t g_pw_seen;   // records the prewarm threads have taken (the hold's progress)
static pthread_mutex_t g_prep_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_prep_cv = PTHREAD_COND_INITIALIZER;
static uint64_t g_prep_t0;
// The most records a run makes (DM_VK_PREWARM_MAX). With the file's cache let go after the prewarm (pc_split), every record: a record left out was made on the frame
// path from the file's cache before, and then had no cache to hit (build 433, Ocarina of Time on the AYN Thor Max, 2026-11-28: 8,192 of 8,607 records made ahead, the
// other 415 the newest, and the frame path's 75 pipelines took 10.6 s against 1.2 s with one cache for the run, 24 frames over 500 ms against 4)
static int pw_cache_all_now(void) {
    static int on = -1;
    if (on < 0) on = VKA_ENV("DM_VK_PREPARE_CACHE_ALL", 0) != 0;
    return on && atomic_load(&g_pw_cold) == 1 && atomic_load(&g_prep) != 0;
}
static uint32_t pw_max(void) { return (uint32_t)VKA_ENV("DM_VK_PREWARM_MAX", g_pc_read ? 0xffffffffu : 8192); }
static uint32_t g_st_todo; static _Atomic uint32_t g_st_done; static _Atomic uint64_t g_st_t0;   // the starter list's records this start makes (st_load), and those taken
static uint32_t prep_total(void) {
    uint32_t mx = pw_max(), skip = pw_cache_all_now() ? 0 : g_pw_skip;
    uint32_t n = g_pw_load_n > skip ? g_pw_load_n - skip : 0;
    return (n < mx ? n : mx) + g_st_todo;
}
// The guest clock stands still while the hold runs (hle_os.c reason 3, the host's prepare step; upstream nxnative 8d888054f): the game's frame waits in the replay, but its
// other threads go on, and one that bounds its wait for the render thread by the frame's budget (nn::os::GetSystemTick) skipped hundreds of frames over a long prepare
// and moved on to tearing down what frame 1 still drew (Vanillaware's frame loop: 13 Sentinels: Aegis Rim, a SIGSEGV on the Mac). Guest reads of the clock wait until the
// hold ends. Weak: the unit tests that link this file have no guest clock
void guest_clock_freeze_for(int reason, int on) __attribute__((weak));
static void prep_clock(int on) { if (guest_clock_freeze_for && VKA_ENV("DM_VK_PREPARE_CLOCK", 1)) guest_clock_freeze_for(3, on); }
static void prep_end(const char *why) {
    pthread_mutex_lock(&g_prep_mu);
    int was = atomic_exchange(&g_prep, 0);
    pthread_cond_broadcast(&g_prep_cv);
    pthread_mutex_unlock(&g_prep_mu);
    if (!was) return;
    atomic_store(&g_prep_over_ns, now_ns());
    prep_clock(0);
    atomic_store(&g_gate_t, 0);   // the slots read again at the next compile: gate_cap's own from now on
    VLOG("prepare: the game goes on (%s) after %.1f s: %u of %u pipeline keys taken, %u made, %u already in the pipeline cache, %u dropped%s",
         why, (now_ns() - g_prep_t0) / 1e9, (unsigned)atomic_load(&g_pw_seen), prep_total(), (unsigned)atomic_load(&g_pw_made), (unsigned)atomic_load(&g_pw_had), (unsigned)atomic_load(&g_pw_bad),
         VKA_ENV("DM_VK_PREWARM_AFTER_HOLD", 0) ? "; the prewarm threads go on with what is left" : "; the prewarm stops (DM_VK_PREWARM_AFTER_HOLD=0)");
}
// The frame path's pipeline calls (vka_gfx_pipeline, vka_cs_pipeline*): wait while the hold runs. The prewarm threads make their keys through gfx_obtain and cs_obtain,
// never through these, so they are not held
// The hold's limit (build 507): DM_VK_PREPARE_MAX_S (90) with a warm cache; with a cold one DM_VK_PREPARE_COLD_MAX_S (900, a safety bound: in effect until the list is
// done), the player's Skip ending it at any time. Build 506's cold hold (Ocarina of Time, AYN Thor Max, 2026-12-06, DM_VK_PCACHE_COLD) made 1,143 of 6,229 records in
// its 90 s, compute pipelines (the mesh draws' compute form, made first) at about 14 a second on 4 threads, and the game then met the rest with its draws skipped;
// the player chose to wait for the whole list (about 6-7 minutes there) over playing with effects missing. The cold flag can come during the hold (pw_cold_note)
// ---------- The boot hold's diagnostics and experiments (build 508) ----------
// Build 507's cold hold made the same compute pipelines in about 1.2 s each with 4 at once that build 506 made in 330-355 ms one at a time (da3fd741732fad5f, 438c30517f2be507,
// c8b6fad2b9573e97, e8ee3c0b3ba50330; AYN Thor Max, 2026-12-06): 4 threads made about as many a second as one. Turnip's compiler on the noop DRM shim (an x86 host, 2 cores)
// lost little to a second thread (139 -> 160 ms a compile), so the phone has a cost the host does not: the allocator (each 64 KiB-1 MiB block of a long compile is its own
// mapping, docs/reference/memory.md "Driver compiles leave memory maps behind"), the kernel's map lock and page faults, slower or throttled cores, or the long-compile holds.
// Every DM_VK_PREPARE_DIAG_S (10; 0 off) of the hold a line says which: records a second, the compiles the gate runs, each prewarm thread's share of the window on a core,
// runnable but waiting for one, and neither (blocked: a lock, a futex, a fault), its context switches and last core, the process's page faults, each clock policy's MHz, the
// memory maps and MemAvailable. Experiments, off by default: DM_MALLOC_CACHE=<entries>:<MiB> and DM_MALLOC_TSDS=<n> (mallopt M_CACHE_COUNT_MAX / M_CACHE_SIZE_MAX /
// M_TSDS_COUNT_MAX, scudo, Android 12+), DM_VK_PREWARM_CPUS=<hex mask> (the prewarm threads' cores)
#define PW_DIAG_MAX 8
static _Atomic int g_pw_tids[PW_DIAG_MAX], g_pw_ntid;
static void pw_pin_cpus(void) {
    const char *m = getenv("DM_VK_PREWARM_CPUS"); if (!m || !*m) return;
    unsigned long mask = strtoul(m, NULL, 16); if (!mask) return;
    cpu_set_t cs; CPU_ZERO(&cs); for (int c = 0; c < 64 && c < CPU_SETSIZE; c++) if (mask >> c & 1) CPU_SET(c, &cs);
    int r = sched_setaffinity(0, sizeof cs, &cs);
    static _Atomic int n; if (atomic_fetch_add(&n, 1) == 0) VLOG("prewarm threads on cores %s (DM_VK_PREWARM_CPUS): %s", m, r ? strerror(errno) : "set");
}
static void pw_malloc_tune(void) {   // (once, at pw_start: before the compiles)
    const char *c = getenv("DM_MALLOC_CACHE"), *t = getenv("DM_MALLOC_TSDS");
    if (c && *c) { int cnt = 0, mb = 0; sscanf(c, "%d:%d", &cnt, &mb);
        int a = cnt > 0 ? mallopt(-200 /* M_CACHE_COUNT_MAX */, cnt) : -1, b = mb > 0 ? mallopt(-201 /* M_CACHE_SIZE_MAX */, mb << 20) : -1;
        VLOG("allocator: the secondary cache %d entries (%s), entries up to %d MiB (%s) (DM_MALLOC_CACHE)", cnt, a == 1 ? "set" : "refused", mb, b == 1 ? "set" : "refused"); }
    if (t && *t) { int n = atoi(t); int a = n > 0 ? mallopt(-202 /* M_TSDS_COUNT_MAX */, n) : -1;
        VLOG("allocator: %d thread caches at most (%s) (DM_MALLOC_TSDS)", n, a == 1 ? "set" : "refused"); }
}
static void prep_diag(void) {
    static uint64_t t_last, tick_last; static uint32_t seen_last; static unsigned long minf_last, majf_last, cpu_last; static uint64_t hw_last;
    static vkpace_thr th_last[PW_DIAG_MAX]; static int th_tid[PW_DIAG_MAX];
    double every = VKA_ENV("DM_VK_PREPARE_DIAG_S", 10); if (every <= 0) return;
    uint64_t t = now_ns(); if (t_last && t - t_last < (uint64_t)(every * 1e9)) return;
    long hz = sysconf(_SC_CLK_TCK);
    unsigned long minf = 0, majf = 0, ut = 0, st = 0;
    { FILE *f = fopen("/proc/self/stat", "re"); char b[1024]; if (f) { size_t k = fread(b, 1, sizeof b - 1, f); b[k] = 0; fclose(f); char *q = strrchr(b, ')');
        if (q) sscanf(q + 2, "%*c %*d %*d %*d %*d %*d %*u %lu %*u %lu %*u %lu %lu", &minf, &majf, &ut, &st); } }
    uint32_t seen = atomic_load(&g_pw_seen); uint64_t hw = atomic_load(&g_pw_heavywait_ns), gw = atomic_load(&g_gate_spec_wait_ns); static uint64_t gw_last;
    char thr[700]; size_t o = 0; thr[0] = 0;
    int nt = atomic_load(&g_pw_ntid); if (nt > PW_DIAG_MAX) nt = PW_DIAG_MAX;
    for (int i = 0; i < nt; i++) {
        int tid = atomic_load(&g_pw_tids[i]); if (tid <= 0) continue;
        char p[64], b[2048]; FILE *f; vkpace_thr cur = {0}; int ok = 0, core = -1;
        snprintf(p, sizeof p, "/proc/self/task/%d/schedstat", tid); if ((f = fopen(p, "re"))) { size_t k = fread(b, 1, sizeof b - 1, f); b[k] = 0; fclose(f); ok = vkpace_schedstat(b, &cur); }
        if (!ok) continue;   // (a thread that ended)
        snprintf(p, sizeof p, "/proc/self/task/%d/status", tid); if ((f = fopen(p, "re"))) { size_t k = fread(b, 1, sizeof b - 1, f); b[k] = 0; fclose(f); vkpace_status(b, &cur); }
        snprintf(p, sizeof p, "/proc/self/task/%d/stat", tid); if ((f = fopen(p, "re"))) { size_t k = fread(b, 1, sizeof b - 1, f); b[k] = 0; fclose(f); char *q = strrchr(b, ')');
            if (q) { int fld = 3; for (char *c = q + 2; *c && fld < 39; c++) if (*c == ' ') { fld++; if (fld == 39) core = atoi(c + 1); } } }   // (field 39: the core it last ran on)
        if (t_last && th_tid[i] == tid) {
            vkpace_thr d = vkpace_thr_delta(&th_last[i], &cur); double w = (t - t_last) / 1e9, run = d.run_ns / 1e9 / w * 100, q = d.wait_ns / 1e9 / w * 100, blk = 100 - run - q;
            int k = snprintf(thr + o, sizeof thr - o, "%scpu%d %.0f/%.0f/%.0f %.0f/%.0f", o ? ", " : "", core, run, q, blk < 0 ? 0 : blk, d.vol / w, d.invol / w); if (k > 0 && (size_t)k < sizeof thr - o) o += (size_t)k;
        }
        th_last[i] = cur; th_tid[i] = tid;
    }
    if (t_last) {
        double w = (t - t_last) / 1e9;
        char mhz[200]; size_t mo = 0; mhz[0] = 0;
        for (int k = 0; k < 16 && mo < sizeof mhz; k++) { char p[96]; unsigned long cur = 0, mx = 0; FILE *f;
            snprintf(p, sizeof p, "/sys/devices/system/cpu/cpufreq/policy%d/scaling_cur_freq", k); if (!(f = fopen(p, "re"))) continue; if (fscanf(f, "%lu", &cur) != 1) cur = 0; fclose(f);
            snprintf(p, sizeof p, "/sys/devices/system/cpu/cpufreq/policy%d/scaling_max_freq", k); if ((f = fopen(p, "re"))) { if (fscanf(f, "%lu", &mx) != 1) mx = 0; fclose(f); }
            int z = snprintf(mhz + mo, sizeof mhz - mo, "%s%d:%lu/%lu", mo ? " " : "", k, cur / 1000, mx / 1000); if (z > 0) mo += (size_t)z; }
        int mx = 0, maps = plat_maps_count(&mx); vkpg_state g; pthread_mutex_lock(&g_gate_mu); g = g_gate; pthread_mutex_unlock(&g_gate_mu);
        VLOG("prepare diag at %.0f s: %u records taken (%.1f a second), %d compiles running (long ones: %d, %d allowed at once), waits at the gate %.1f s, long-compile holds %.1f s; process CPU %.2f cores, page faults "
             "%.0f a second (%.0f major); prewarm threads (last core, %% of the window on a core / waiting for one / blocked, voluntary / preempted switches a second): %s; "
             "CPU MHz now/cap by policy %s; memory maps %d of %d, MemAvailable %llu MiB (DM_VK_PREPARE_DIAG_S=0: off)",
             (t - g_prep_t0) / 1e9, seen, (seen - seen_last) / w, g.busy, g.heavy_busy, atomic_load(&g_gate_hs), (gw - gw_last) / 1e9, (hw - hw_last) / 1e9, hz > 0 ? (double)(ut + st - cpu_last) / hz / w : 0.0,
             (minf - minf_last) / w, (majf - majf_last) / w, thr[0] ? thr : "none", mhz[0] ? mhz : "not readable", maps, mx, (unsigned long long)mem_avail_mb());
    }
    t_last = t; seen_last = seen; minf_last = minf; majf_last = majf; cpu_last = ut + st; hw_last = hw; gw_last = gw; (void)tick_last;
}
#define ST_MAX_S 2400   // the longest a hold with the starter list lasts (it goes on at the next start; Skip ends it at any time)
#define ST_SLOW_S 600   // on one thread: a moto g84 made 2.6 a second of 13,657 and stood at Prepare for 40 minutes (2.0.825, 2026-12-26). Ten at a start, the rest at the next
static _Atomic int g_st_nt;   // the starter list's threads, once it runs
static double prep_lim_s(void) {
    if (g_st_todo) { uint64_t t0 = atomic_load(&g_st_t0); return t0 && atomic_load(&g_st_nt) == 1 ? (t0 > g_prep_t0 ? (t0 - g_prep_t0) / 1e9 : 0) + ST_SLOW_S : ST_MAX_S; } return atomic_load(&g_pw_cold) ? VKA_ENV("DM_VK_PREPARE_COLD_MAX_S", 900) : VKA_ENV("DM_VK_PREPARE_MAX_S", 90);
}
int vka_pso_holding(void) { return atomic_load_explicit(&g_prep, memory_order_acquire) != 0; }   // the boot hold runs (hle_nvn.c dm_gfx_suspend)
static void prep_wait(void) {
    if (!atomic_load_explicit(&g_prep, memory_order_acquire)) return;
    pthread_mutex_lock(&g_prep_mu);
    // A driver compiler that never returns on one shader would hold the start for the whole limit: DM_VK_PREPARE_STALL_S (default 180; 0: off) without one record more and the
    // game goes on. The shader is in the .busy file, so the next start leaves it out (unf_load)
    uint32_t got = UINT32_MAX; uint64_t got_ns = now_ns();
    while (atomic_load(&g_prep)) {
        if (atomic_load(&g_pso_paused)) {   // the app is away and the prewarm paused: time that is not the hold's (its limit, the launcher's estimate)
            uint64_t t = now_ns(); struct timespec w; clock_gettime(CLOCK_REALTIME, &w); w.tv_sec++;
            pthread_cond_timedwait(&g_prep_cv, &g_prep_mu, &w);
            uint64_t d = now_ns() - t; g_prep_t0 += d; if (atomic_load(&g_st_t0)) atomic_fetch_add(&g_st_t0, d);
            got_ns += d;
            continue;
        }
        prep_diag();
        uint32_t g = atomic_load(&g_pw_seen) + atomic_load(&g_st_done); int stall = VKA_ENV("DM_VK_PREPARE_STALL_S", 180);
        if (g != got) { got = g; got_ns = now_ns(); }
        else if (stall > 0 && now_ns() - got_ns >= (uint64_t)stall * 1000000000ull) {
            char b[VKPB_MAX * 17 + 1]; pthread_mutex_lock(&g_unf_mu); vkpb_format(&g_busy, b, sizeof b); pthread_mutex_unlock(&g_unf_mu);
            for (char *q = b; *q; q++) if (*q == '\n') *q = ' ';
            VRED("prepare: no shader finished for %d s at %u of %u (still compiling: %s): the game goes on without the rest (DM_VK_PREPARE_STALL_S)", stall, g, prep_total(), b[0] ? b : "none known");
            pthread_mutex_unlock(&g_prep_mu); prep_end("a compile that does not finish"); return;
        }
        uint64_t lim = (uint64_t)(prep_lim_s() * 1e9);
        if (lim && now_ns() - g_prep_t0 >= lim) { pthread_mutex_unlock(&g_prep_mu); prep_end(atomic_load(&g_pw_cold) ? "DM_VK_PREPARE_COLD_MAX_S passed" : "DM_VK_PREPARE_MAX_S passed"); return; }
        struct timespec ts; clock_gettime(CLOCK_REALTIME, &ts); ts.tv_sec++;
        pthread_cond_timedwait(&g_prep_cv, &g_prep_mu, &ts);
    }
    pthread_mutex_unlock(&g_prep_mu);
}
// For the launcher (Native.prepareStatus, PrepareScreen): "<taken> <total> <seconds left or -1>" while the hold runs and has run DM_VK_PREPARE_SHOW_MS, else ""
__attribute__((visibility("default"))) void nxhost_pso_prepare_status(char *buf, size_t n) {
    if (!n) return;
    buf[0] = 0;
    if (!atomic_load(&g_prep)) return;
    double s = (now_ns() - g_prep_t0) / 1e9;
    if (s * 1000.0 < VKA_ENV("DM_VK_PREPARE_SHOW_MS", 1000)) return;
    uint32_t tot = prep_total(), done = atomic_load(&g_pw_seen) + atomic_load(&g_st_done);
    if (done > tot) done = tot;
    int eta = done >= 16 && done < tot ? (int)(s * (tot - done) / done + 0.5) : -1;   // (from the rate so far; the slow kinds come first, so it falls faster than it counts)
    if (g_st_todo) {   // the starter list compiles, the records before it are mostly in the cache: its own rate, and no guess before it has one
        uint32_t sd = atomic_load(&g_st_done); double ss = (now_ns() - atomic_load(&g_st_t0)) / 1e9;
        eta = atomic_load(&g_st_t0) && sd >= 64 && sd < g_st_todo ? (int)(ss * (g_st_todo - sd) / sd + 0.5) : -1;
        double left = prep_lim_s() - s; if (eta > left) eta = left > 0 ? (int)(left + 0.5) : 0;   // (never more than the hold's limit)
    }
    else { double lim = prep_lim_s(); if (lim > 0 && (eta < 0 || s + eta > lim)) eta = (int)(lim - s + 0.5) > 0 ? (int)(lim - s + 0.5) : 0; }   // (the hold ends at DM_VK_PREPARE_MAX_S whatever is left: never promise more than that)
    snprintf(buf, n, "%u %u %d", (unsigned)done, (unsigned)tot, eta);
}
__attribute__((visibility("default"))) void nxhost_pso_prepare_skip(void) { prep_end("the player skipped the rest"); }

// (build 515) The catch-up's build of an older record: into the pipeline cache only, the pipeline itself destroyed, so nothing stays resident but what the cache holds
// (the frame path's map keeps the pipelines it makes; the records DM_VK_PREWARM_RECENT leaves out held 2.9 GB of the driver's memory when all were kept, build 473).
// 1 = a pipeline was made (a compile or a cache hit), 0 = not (the frame path has it already, or its state not made)
// (2026-12-12) With a warm cache the catch-up asks the cache first, cache-only as the frame path's kept-target try does (VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT):
// a hit is destroyed at once (0, counted as already there), and only a miss is compiled. Ocarina of Time's 32-minute run (AYN Thor Max, build 590, warm cache, 323 stale
// shaders) waited 5.4 s on the frame path for 48 kept-target pipelines the cache lacked (real compiles, 110 ms each on average: draws into lightmaps and cubemaps, which must
// not be skipped), 40 % of the replay's time in its frames of 66 ms and more; a later run in the same areas waited for 0-5. Those misses are pipelines whose shaders an update
// changed, or records the cache never held: the catch-up now builds them in the background before a draw needs one
static _Atomic uint32_t g_cu_hit, g_cu_miss;
static int pw_cache_only(const gkey_full *fk, uint64_t h, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k) {
    pthread_mutex_lock(&g_mu); int have = km_get(&g_gfx, fk, h) != NULL; pthread_mutex_unlock(&g_mu);
    if (have) return 0;
    pc_open();
    pstate *P = calloc(1, sizeof *P); int made = 0;
    if (P && pstate_fill(P, sh, lay, k)) {
        if (atomic_load(&g_pw_cold) != 1 && gpl_on()) {   // a warm cache: the cache-only try first (pipelineCreationCacheControl comes with GPL here, as gfx_obtain's)
            VkPipeline q = VK_NULL_HANDLE; VkPipelineCreateFlags f0 = P->ci.flags;
            P->ci.flags |= VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
            VkResult r = pc_cgp(&P->ci, &q);
            P->ci.flags = f0;
            if (r == VK_SUCCESS && q) { vk.vkDestroyPipeline(V.dev, q, NULL); atomic_fetch_add(&g_cu_hit, 1); pstate_free(P); return 0; }
            if (r < 0) { pstate_free(P); return 0; }   // (a refusal, not VK_PIPELINE_COMPILE_REQUIRED: left to the frame path as before)
            atomic_fetch_add(&g_cu_miss, 1);
        }
        VkPipeline p = full_pipeline(P, sh, " (catch-up)"); if (p) { vk.vkDestroyPipeline(V.dev, p, NULL); made = 1; }
    }
    pstate_free(P);
    return made;
}
// ---------- The starter list (2.0.723) ----------
// vk_starter.tsv: pipelines met in hours of play on one device, for a device that has none of them. A tester's Thor Pro had 3,147 records against 21,576 here, and compiled 90
// shaders in two minutes of play: frames of 890, 473 and 310 ms and 7,366 draws skipped; 83 of the 90 are in the list these records come from. Made in the boot hold, after the
// prewarm's records, on up to 4 threads (the game submits nothing then), each pipeline destroyed at once and built through a small cache of the thread's own, so the driver's
// disk cache (MESA_SHADER_CACHE_DIR) is all that keeps them: no memory in play. A draw that needs one finds it there with the cache-only try (gfx_obtain), as the driver looks
// there when the pipeline cache lacks an object. The marker beside the disk cache says how far it got: a skipped or killed start goes on at the next, a finished one costs nothing
#ifdef DM_VK_STARTER_LIST
static void cs_build(gval *g, vka_shader *cs, const vka_layout *lay, uint64_t umask, uint64_t smask, int prewarm, int async);
static stlist g_st; static uint32_t *g_st_ix; static _Atomic uint32_t g_st_next, g_st_made, g_st_fail; static char g_st_mark[1100]; static uint64_t g_st_id[3]; static _Atomic int g_st_stop;
static uint32_t g_st_cur[4];   // what each thread is making (an index in g_st_ix), under g_st_mu
static pthread_mutex_t g_st_mu = PTHREAD_MUTEX_INITIALIZER;
static void st_load(void) {   // pw_load, g_pw_mu held
    if (!dm_vk_starter_len || !VKA_ENV("DM_VK_STARTER", 1) || !VKA_ENV("DM_VK_PREPARE", 1) || VKA_ENV("DM_VK_PREWARM", 4) <= 0 || pc_cold_test()) return;
    const char *off = getenv("MESA_SHADER_CACHE_DISABLE"), *dir = getenv("MESA_SHADER_CACHE_DIR");
    if (V.driver_id != VK_DRIVER_ID_MESA_TURNIP || !V.vin_dyn || !V.cache_ctl || gpl_on() || !off || strcmp(off, "false") || !dir || !*dir) return;
    for (size_t i = 0; i < dm_vk_recipe_modules_n; i++) {
        int j = 0; while (j < g_nmod && strcmp(g_mod[j].name, dm_vk_recipe_modules[i].name)) j++;
        if (j == g_nmod || strcmp(g_mod[j].build_id, dm_vk_recipe_modules[i].id)) return;
    }
    if (!st_open(dm_vk_starter, dm_vk_starter_len, vka_pw_layout(), sizeof(vka_gkey), &g_st)) { VRED("starter list: not of this host's pipeline layout, not used"); return; }
    char d[1024]; snprintf(d, sizeof d, "%s/mesa_shader_cache", dir);
    struct stat sb; if (stat(d, &sb) || !S_ISDIR(sb.st_mode)) { VLOG("starter list: the driver has no disk cache in %s: left out", d); return; }
    snprintf(g_st_mark, sizeof g_st_mark, "%s/alpine_starter.txt", d);
    g_st_id[0] = vka_pw_fnv(dm_vk_starter, dm_vk_starter_len, VKA_PW_FNV0); g_st_id[1] = vka_shader_lib_id(); g_st_id[2] = vka_pw_fnv(V.props.pipelineCacheUUID, VK_UUID_SIZE, VKA_PW_FNV0);
    char b[200] = ""; FILE *f = fopen(g_st_mark, "re"); if (f) { size_t k = fread(b, 1, sizeof b - 1, f); b[k] = 0; fclose(f); }
    uint32_t from = st_mark_parse(b, g_st_id[0], g_st_id[1], g_st_id[2], g_st.nrec), had = 0;
    if (from >= g_st.nrec) { VLOG("starter list: all %u pipelines made by an earlier start", g_st.nrec); return; }
    if (!(g_st_ix = malloc((g_st.nrec - from) * sizeof *g_st_ix))) return;
    for (uint32_t i = from; i < g_st.nrec; i++) {
        strec r; const uint8_t *kb; if (!st_get(&g_st, i, &r, &kb)) continue;
        pwrec p; memset(&p, 0, sizeof p); p.kind = kb ? VKA_PW_GFX : VKA_PW_CS; p.klen = kb ? g_st.body : 0; memcpy(p.key, r.key, sizeof r.key);
        if (g_pw_setcap && hset_has(g_pw_set, g_pw_setcap, vka_pw_hash(&p, kb ? (const void *)kb : ""))) { had++; continue; }   // (this device's own list has it)
        g_st_ix[g_st_todo++] = i;
    }
    VLOG("starter list: %u of %u pipelines to make into the driver's disk cache in the boot hold (%u done by earlier starts, %u in this device's own list) (DM_VK_STARTER=0: off)", g_st_todo, g_st.nrec, from, had);
}
static void st_mark(uint32_t n) {   // the records before n (of the whole list) are done
    char s[200], t[1200]; int k = st_mark_print(s, sizeof s, g_st_id[0], g_st_id[1], g_st_id[2], n); snprintf(t, sizeof t, "%s.tmp", g_st_mark);
    pc_write_atomic(g_st_mark, t, s, (size_t)k);
}
static int st_make(uint32_t i) {   // 1 made (or found in the disk cache), 0 not
    strec r; const uint8_t *kb; if (!st_get(&g_st, i, &r, &kb)) return 0;
    vka_shader *sh[VKA_NSTAGE]; memset(sh, 0, sizeof sh); vka_layout lay; int cs = !kb;
    if (unf_has(r.key[0])) return 0;   // (a compile that did not finish in an earlier run)
    for (int s = 0; s < (cs ? 1 : 3); s++) if (r.key[s] && (!vka_shader_lib_has(r.key[s]) || !(sh[cs ? 5 : s] = vka_shader_by_key(r.key[s])))) return 0;
    if ((sh[2] && !V.geom) || !vka_layout_of(sh, cs, &lay)) return 0;
    VkPipeline p = VK_NULL_HANDLE;
    spec_begin(r.key[0]);
    if (cs) { gval g; memset(&g, 0, sizeof g); g.busy = 1; cs_build(&g, sh[5], &lay, 0, 0, 1, 0); p = g.p; }
    else {
        vka_gkey k; memset(&k, 0, sizeof k); memcpy(&k, kb, g_st.body);
        pstate *P = calloc(1, sizeof *P);
        if (P && pstate_fill(P, sh, &lay, &k)) p = full_pipeline(P, sh, " (starter list)");
        pstate_free(P);
    }
    spec_end(r.key[0]);
    if (p) vk.vkDestroyPipeline(V.dev, p, NULL);
    return p != VK_NULL_HANDLE;
}
static void *st_main(void *a) {
    int me = (int)(intptr_t)a; pthread_setname_np(pthread_self(), "vk-starter"); vka_fp_host("vk-starter"); setpriority(PRIO_PROCESS, 0, 0); vka_compiler_place(1);
    vka_shader_rel_force = 1;
    for (uint32_t n = 0; ; n++) {
        if (!(n % 64)) {   // the small cache let go: what it held is the disk cache's
            if (tl_pc) vk.vkDestroyPipelineCache(V.dev, tl_pc, NULL);
            VkPipelineCacheCreateInfo ci = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO}; tl_pc = VK_NULL_HANDLE;
            if (vk.vkCreatePipelineCache(V.dev, &ci, NULL, &tl_pc)) { tl_pc = VK_NULL_HANDLE; atomic_store(&g_st_stop, 1); }
        }
        pause_point();
        if (!(n % 8)) {
            uint64_t av = mem_avail_mb(); int mx = 0, maps = plat_maps_count(&mx);
            if (me && av && av < 2000) break;   // (the others go on)
            if ((av && av < 1200) || (mx > 0 && maps > mx / 100 * 60)) {
                if (!atomic_exchange(&g_st_stop, 1)) VLOG("starter list: stopped for memory (MemAvailable %llu MiB, %d of %d memory maps); it goes on at the next start", (unsigned long long)av, maps, mx);
            }
        }
        if (atomic_load(&g_st_stop) || !atomic_load(&g_prep)) break;
        pthread_mutex_lock(&g_st_mu);
        uint32_t q = atomic_fetch_add(&g_st_next, 1); g_st_cur[me] = q < g_st_todo ? q : g_st_todo;
        uint32_t lo = g_st_todo; for (int t = 0; t < 4; t++) if (g_st_cur[t] < lo) lo = g_st_cur[t];
        if (q && q < g_st_todo && !(q % 128)) st_mark(g_st_ix[lo]);
        pthread_mutex_unlock(&g_st_mu);
        if (q >= g_st_todo) break;
        atomic_fetch_add(st_make(g_st_ix[q]) ? &g_st_made : &g_st_fail, 1); atomic_fetch_add(&g_st_done, 1);
    }
    pthread_mutex_lock(&g_st_mu); g_st_cur[me] = UINT32_MAX; pthread_mutex_unlock(&g_st_mu);
    if (tl_pc) { vk.vkDestroyPipelineCache(V.dev, tl_pc, NULL); tl_pc = VK_NULL_HANDLE; }
    vka_shader_rel_force = 0;
    return NULL;
}
static void st_run(void) {   // the last prewarm thread, before the hold ends
    if (!g_st_todo || !atomic_load(&g_prep)) return;
    for (int t = 0; t < 4; t++) g_st_cur[t] = UINT32_MAX;
    uint64_t av = mem_avail_mb(); int nt = st_threads(av, pw_perf_cores()), up = 0; pthread_t th[4];
    atomic_store(&g_st_nt, nt); atomic_store(&g_st_t0, now_ns());
    VLOG("starter list: %u pipelines on %d threads (MemAvailable %llu MiB)", g_st_todo, nt, (unsigned long long)av);
    for (int t = 1; t < nt; t++) if (!vka_compiler_thread(&th[up], st_main, (void *)(intptr_t)t)) up++;
    st_main((void *)0); pthread_setname_np(pthread_self(), "vk-prewarm");
    for (int t = 0; t < up; t++) pthread_join(th[t], NULL);
    uint32_t done = atomic_load(&g_st_done), end = done >= g_st_todo ? g_st.nrec : g_st_ix[done];   // (every thread has ended: the records taken are the first ones)
    st_mark(end);
    VLOG("starter list: %u of %u pipelines in %.0f s (%u made, %u not usable here)%s; MemAvailable %llu -> %llu MiB", done, g_st_todo, (now_ns() - atomic_load(&g_st_t0)) / 1e9, (unsigned)atomic_load(&g_st_made), (unsigned)atomic_load(&g_st_fail),
         done >= g_st_todo ? "" : ", the rest at the next start", (unsigned long long)av, (unsigned long long)mem_avail_mb());
}
#else
static void st_load(void) {}
static void st_run(void) {}
#endif
// DM_VK_PCACHE_SPLIT_SKIP=1 (restart, default 0; Ocarina of Time's bundle on phones of 12 GiB and less; 2.0.728): the file's cache is let go after the prewarm also when records were
// left to the frame path (DM_VK_PREWARM_RECENT), once the driver's disk cache is seen to hold them: 48 of them, spread over the list, asked of an empty pipeline cache, cache only.
// Build 489 let it go with no disk cache behind it, and those records were compiled again at area changes. On a Thor of 8 GB the file's cache was 234 of the 360 MiB of malloc in use
// while an area load ran the phone out of memory (2.0.720, 2026-12-22: 12 frames of 0.2-1.1 s on 40,000-70,000 major faults each; the run before was killed there)
// DM_VK_DISK_FILL=1 (restart, default 0; Ocarina of Time's bundle; 2.0.730): the disk cache filled the same way with the file's cache kept. On a Thor of 16 GB the file is at its 512 MiB
// and drops entries, and 12,802 of the starter list's 14,685 were left out as this device's own: in 31 minutes of 2.0.727 (2026-12-22) 74 pipelines compiled in play, 50 s in all, half of
// them of shaders the list has, 14 frames of 0.3-2.3 s
static int disk_split(void) { return VKA_ENV("DM_VK_PCACHE_SPLIT_SKIP", 0) != 0; }
typedef struct { vka_shader *sh[VKA_NSTAGE]; pstate *P; uint64_t key; } diskrec;
static int disk_rec(size_t o, diskrec *d) {   // the vertex record at o of the loaded list as a pipeline to ask for or make: 0 = not one this host can make
    pwrec r; memcpy(&r, g_pw_load + o, sizeof r); const uint8_t *kb = g_pw_load + o + sizeof r; memset(d, 0, sizeof *d);
    int ok = vka_pw_rec_ok(&r, kb) && !r.inst[0] && !r.inst[1]; d->key = r.key[0];
    for (int s = 0; s < 5 && ok; s++) if (r.key[s]) ok = vka_shader_lib_has(r.key[s]) && (d->sh[s] = vka_shader_by_key(r.key[s])) != NULL;
    vka_layout lay; if (!ok || !vka_layout_of(d->sh, 0, &lay)) return 0;
    vka_gkey k; memset(&k, 0, sizeof k); memcpy(&k, kb, r.klen < sizeof k ? r.klen : sizeof k);
    if (k.vin_static != (uint32_t)!V.vin_dyn || !(d->P = calloc(1, sizeof *d->P))) return 0;
    if (pstate_fill(d->P, d->sh, &lay, &k)) return 1;
    pstate_free(d->P); return 0;
}
static int disk_try(diskrec *d) {   // 1 = the caches hold it (tl_pc, else the driver's disk cache), without a compile
    VkPipeline p = VK_NULL_HANDLE; VkPipelineCreateFlags f0 = d->P->ci.flags; d->P->ci.flags |= VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
    int hit = pc_cgp(&d->P->ci, &p) == VK_SUCCESS && p; d->P->ci.flags = f0;
    if (hit) vk.vkDestroyPipeline(V.dev, p, NULL);
    return hit;
}
static int disk_pc(void) {   // an empty pipeline cache of this thread's own, so an answer is the disk cache's
    if (tl_pc) vk.vkDestroyPipelineCache(V.dev, tl_pc, NULL);
    VkPipelineCacheCreateInfo ci = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO}; tl_pc = VK_NULL_HANDLE;
    if (vk.vkCreatePipelineCache(V.dev, &ci, NULL, &tl_pc)) { tl_pc = VK_NULL_HANDLE; return 0; }
    return 1;
}
#ifdef DM_VK_STARTER_LIST
// (2.0.729) The records the disk cache lacks are made into it, once, in the boot hold. The starter list leaves out what this device's own list has, and a record found in the file's
// cache is never written to the disk cache, so on a phone that had played before 2.0.723 the disk cache lacked a third of them (an 8 GB Thor, 2.0.728: 30 of 44) and the file's
// cache stayed. Threads, memory rules, Skip and the progress as for the starter list; a pass cut short goes on at the next start (what is there answers in 1-3 ms a record)
static size_t *g_own_off; static uint32_t g_own_n; static _Atomic uint32_t g_own_next, g_own_hit, g_own_made, g_own_bad;
static void *own_main(void *a) {
    int me = (int)(intptr_t)a; pthread_setname_np(pthread_self(), "vk-starter"); vka_fp_host("vk-starter"); setpriority(PRIO_PROCESS, 0, 0); vka_compiler_place(1);
    vka_shader_rel_force = 1;
    for (uint32_t n = 0; ; n++) {
        if (!(n % 64) && !disk_pc()) atomic_store(&g_st_stop, 1);
        pause_point();
        if (!(n % 8)) { uint64_t av = mem_avail_mb(); int mx = 0, maps = plat_maps_count(&mx);
            if (me && av && av < 2000) break;
            if ((av && av < 1200) || (mx > 0 && maps > mx / 100 * 60)) atomic_store(&g_st_stop, 1); }
        if (atomic_load(&g_st_stop) || !atomic_load(&g_prep)) break;
        uint32_t q = atomic_fetch_add(&g_own_next, 1); if (q >= g_own_n) break;
        diskrec d;
        if (!disk_rec(g_own_off[q], &d)) atomic_fetch_add(&g_own_bad, 1);
        else {
            if (disk_try(&d)) atomic_fetch_add(&g_own_hit, 1);
            else if (unf_has(d.key)) atomic_fetch_add(&g_own_bad, 1);   // (a compile that did not finish in an earlier run)
            else { spec_begin(d.key); VkPipeline p = full_pipeline(d.P, d.sh, " (disk cache)"); spec_end(d.key); if (p) vk.vkDestroyPipeline(V.dev, p, NULL); atomic_fetch_add(p ? &g_own_made : &g_own_bad, 1); }
            pstate_free(d.P);
        }
        atomic_fetch_add(&g_st_done, 1);
    }
    if (tl_pc) { vk.vkDestroyPipelineCache(V.dev, tl_pc, NULL); tl_pc = VK_NULL_HANDLE; }
    vka_shader_rel_force = 0;
    return NULL;
}
static int own_run(void) {   // the last prewarm thread, before the hold ends: 1 = every record left to the frame path that this host can make is in the disk cache
    if (!atomic_load(&g_prep) || atomic_load(&g_st_stop) || !(g_own_off = malloc(g_pw_skip * sizeof *g_own_off))) return 0;
    for (size_t o = 0, j = 0; j < g_pw_load_n && g_own_n < g_pw_skip; j++) { pwrec r; memcpy(&r, g_pw_load + o, sizeof r); if (r.kind == VKA_PW_GFX) g_own_off[g_own_n++] = o; o += pw_size(&r); }
    uint64_t av = mem_avail_mb(), t0 = now_ns(); int nt = st_threads(av, pw_perf_cores()), up = 0; pthread_t th[4];
    if (!atomic_load(&g_st_t0)) atomic_store(&g_st_t0, t0);
    g_st_todo += g_own_n;   // (the progress; the starter list's threads have ended)
    for (int t = 1; t < nt; t++) if (!vka_compiler_thread(&th[up], own_main, (void *)(intptr_t)t)) up++;
    own_main((void *)0); pthread_setname_np(pthread_self(), "vk-prewarm");
    for (int t = 0; t < up; t++) pthread_join(th[t], NULL);
    uint32_t hit = atomic_load(&g_own_hit), made = atomic_load(&g_own_made), bad = atomic_load(&g_own_bad); int all = hit + made + bad >= g_own_n;
    VLOG("pipeline cache: this device's own %u older records into the driver's disk cache on %d threads: %u there already, %u made, %u not usable here, in %.0f s%s; MemAvailable %llu -> %llu MiB", g_own_n, up + 1, hit, made, bad,
         (now_ns() - t0) / 1e9, all ? "" : ", the rest at the next start", (unsigned long long)av, (unsigned long long)mem_avail_mb());
    free(g_own_off); g_own_off = NULL;
    return all;
}
#else
static int own_run(void) { return 0; }
#endif
// DM_VK_DISK_FILL=2 (2.0.752): all of the records left to the frame path are asked of the disk cache, not 48 of them, and what it lacks is made into it, once: 95 % of 48 lets hundreds
// of 14,432 through. In 2.0.751 (2026-12-23, 46 of 46) 8 of the 21 compiles in play, 0.5-1.5 s each, were of shaders the starter list has: the game stood for the 500 ms of
// DM_VK_PSO_SYNC_MS, drew without them, and Zora's River's mist came in at once a frame later. A pass that got through leaves <cache file>.filled; a listed pipeline compiled in play
// all the same takes it away (pw_explain), so the next start looks again
static void disk_mark_path(char *o, size_t n) { snprintf(o, n, "%s.filled", g_pc_path); }
static void disk_mark_drop(void) {
    if (!g_pc_path[0] || VKA_ENV("DM_VK_DISK_FILL", 0) < 2) return;
    char p[1100]; disk_mark_path(p, sizeof p);
    if (!unlink(p)) VLOG("pipeline cache: a pipeline of the list was compiled in play: the next start looks through the whole list again (DM_VK_DISK_FILL=2)");
}
static void disk_fill_all(void) {
    if (!g_pc_path[0] || VKA_ENV("DM_VK_DISK_FILL", 0) < 2) return;
    char p[1100]; disk_mark_path(p, sizeof p);
    if (!access(p, F_OK) || !own_run()) return;
    FILE *f = fopen(p, "we"); if (f) { fprintf(f, "%u\n", g_pw_skip); fclose(f); }
}
static int disk_has_skipped(void) {
    const char *off = getenv("MESA_SHADER_CACHE_DISABLE"), *dir = getenv("MESA_SHADER_CACHE_DIR");
    if ((!disk_split() && !VKA_ENV("DM_VK_DISK_FILL", 0)) || V.driver_id != VK_DRIVER_ID_MESA_TURNIP || !V.cache_ctl || gpl_on() || !off || strcmp(off, "false") || !dir || !*dir) return 0;
    if (!disk_pc()) return 0;
    vka_shader_rel_force = 1; uint64_t t0 = now_ns();
    uint32_t step = g_pw_skip / 48 ? g_pw_skip / 48 : 1, seen = 0, asked = 0, hit = 0;
    for (size_t o = 0, j = 0; j < g_pw_load_n && seen < g_pw_skip; j++) {
        pwrec r; memcpy(&r, g_pw_load + o, sizeof r); size_t at = o; o += pw_size(&r); diskrec d;
        if (r.kind != VKA_PW_GFX || seen++ % step || !disk_rec(at, &d)) continue;
        asked++; hit += (uint32_t)disk_try(&d); pstate_free(d.P);
    }
    vk.vkDestroyPipelineCache(V.dev, tl_pc, NULL); tl_pc = VK_NULL_HANDLE; vka_shader_rel_force = 0;
    int yes = asked >= 16 && hit * 20 >= asked * 19;
    VLOG("pipeline cache: the driver's disk cache holds %u of %u records asked for of the %u left to the frame path (%.0f ms)%s", hit, asked, g_pw_skip, (now_ns() - t0) / 1e6, yes ? "" : ": what it lacks is made into it now");
    if (!yes) yes = asked && own_run(); else disk_fill_all();
    VLOG("pipeline cache: the file's cache is %s (DM_VK_PCACHE_SPLIT_SKIP, DM_VK_DISK_FILL)", yes && disk_split() ? "let go after the prewarm" : "kept for the run");
    return yes && disk_split();
}
// A prewarm thread done with the hold's part of the list (at its end, or before it goes on as the background thread's catch-up, build 516): the last one ends the hold
static void pw_thread_done(uint32_t n) {
    if (atomic_fetch_add(&g_pw_done, 1) + 1 == (uint32_t)g_pw_threads) {
        st_run();
        int disk = g_split_mode == 2 && g_pw_skip && g_pc_read && !atomic_load(&g_pw_cut) && disk_has_skipped();   // (before the hold ends: nothing else builds)
        prep_end("every key taken");
        atomic_store(&g_pw_over, 1);
        if ((g_split_mode == 2 && (!g_pw_skip || disk) && !atomic_load(&g_pw_cut)) || atomic_load(&g_split_req)) pc_split();   // (a memory warning during the prewarm: now; records left to the frame path: the cache kept until one)
#ifdef M_PURGE
        if (VKA_ENV("DM_VK_PREWARM_PURGE", 1)) mallopt(M_PURGE, 0);   // return freed compiler heap pages from the prewarm threads back to Android immediately
#endif
        VLOG("prewarm: %u of %u pipeline keys in %.1f s on %d threads: %u made, %u already there, %u dropped (shaders no longer in the library, another device's keys); the frame path waited %.0f ms for them; "
             "threads waited %.1f s for memory (DM_VK_PREWARM_MEM_MB), %.1f s for a long compile (DM_VK_PREWARM_HEAVY_MS); %u left out (a compile that did not finish before)",
             (unsigned)(atomic_load(&g_pw_made) + atomic_load(&g_pw_had) + atomic_load(&g_pw_bad)), n, (now_ns() - g_pw_t0) / 1e9, g_pw_threads, (unsigned)atomic_load(&g_pw_made),
             (unsigned)atomic_load(&g_pw_had), (unsigned)atomic_load(&g_pw_bad), atomic_load(&g_pw_wait_ns) / 1e6, atomic_load(&g_pw_memwait_ns) / 1e9,
             atomic_load(&g_pw_heavywait_ns) / 1e9, (unsigned)atomic_load(&g_pw_unf));
        if (atomic_load(&g_prep_over_ns)) { atomic_store(&g_save_soon, 1); vka_pso_save(2); }   // (build 503: what the prewarm made after the hold, written now, not kept for the run's end)
    }
}
static void *pw_main(void *a) {
    (void)a; pthread_setname_np(pthread_self(), "vk-prewarm"); vka_fp_host("vk-prewarm");
    // this thread (Linux: per-thread nice) under the game's threads, except in the boot hold (build 507), where the game waits for it: nice 0 then. A thread that goes
    // on after the hold takes nice 19 (bg below); the others end with the hold
    setpriority(PRIO_PROCESS, 0, atomic_load(&g_prep) ? 0 : 10);
    { int k = atomic_fetch_add(&g_pw_ntid, 1); if (k < PW_DIAG_MAX) atomic_store(&g_pw_tids[k], (int)gettid()); }
    vka_compiler_place(atomic_load(&g_prep) != 0);   // (build 509) every core in the boot hold, else the replay thread's left to it
    pw_pin_cpus();   // DM_VK_PREWARM_CPUS (build 508, an experiment)
    uint32_t max = pw_max();
    size_t *offs = NULL;   // walked once by each thread to find the record of index i: built here (the list is small)
    // The order: mesh pipelines, then compute, then vertex pipelines, each kind in the list's order (the order earlier runs first needed them). A cold mesh pipeline took
    // 3-17 s on Qualcomm's compiler and a compute one 1-3 s, a vertex one about 0.1 s: Ocarina of Time's first 3D frame needs all of them at once, and the frame path makes
    // the cheap ones itself in less time than one slow one takes, so the slow kinds go first (seed v1 in list order left 33 mesh pipelines to the frame path: 102 s).
    // Mesh pipelines are made by one prewarm thread at a time (the first; it joins the others when they are done): four at once took the compiler's memory with them
    // (std::bad_alloc thrown in the driver, the game process aborted 30 s after launch, MemAvailable 6.0 → 2.4 GB in 10 s; run t-sys1c, 2026-11-08)
    uint32_t n = g_pw_load_n, nm = 0, ng = 0, me = atomic_fetch_add(&g_pw_tix, 1); offs = malloc((n ? n : 1) * sizeof *offs);   // ng: the vertex records, last
    if (offs) { static const uint8_t rank[3] = {VKA_PW_MESH, VKA_PW_CS, VKA_PW_GFX}; uint32_t i = 0;
        for (int k = 0; k < 3; k++) for (size_t o = 0, j = 0; j < n; j++) { pwrec r; memcpy(&r, g_pw_load + o, sizeof r); if (r.kind == rank[k] || (k == 2 && r.kind > VKA_PW_MESH)) offs[i++] = o; o += pw_size(&r); }
        for (uint32_t j = 0; j < n; j++) { pwrec r; memcpy(&r, g_pw_load + offs[j], sizeof r); if (r.kind != VKA_PW_MESH) break; nm++; }
        for (uint32_t j = 0; j < n; j++) { pwrec r; memcpy(&r, g_pw_load + offs[j], sizeof r); if (r.kind != VKA_PW_CS && r.kind != VKA_PW_MESH) ng++; } }
    // Every thread but the first waits while the phone has less than DM_VK_PREWARM_MEM_MB (default 2048) available: compiles take the driver hundreds of MB each, and
    // with the game's first 3D scene loaded the phone had 1.1-1.9 GB left; four threads then ran it out (Turnip run t-tur1c: MemAvailable 0.38 GB, mprotect failing with
    // ENOMEM, a crash at 83 s). The first thread goes on as the frame path would make the same pipelines one at a time anyway
    uint32_t mem_mb = (uint32_t)VKA_ENV("DM_VK_PREWARM_MEM_MB", 2048);
    // Each build goes through the gate (gate_enter: the frame's compiles first, as many at once as memory allows, a known long one alone) and holds while another build
    // of the same shader runs (gate_hold); with DM_VK_PREWARM_OVERLAP=1 each thread builds on its own and holds while any long compile runs (DM_VK_PREWARM_HEAVY_MS)
    // DM_VK_PREWARM_AFTER_HOLD (read once; default 0, build 489): the prewarm stops when the boot hold ends; what is left goes to the frame path, which makes a record's
    // pipeline from the file's pipeline cache (kept for the run then, as for DM_VK_PREWARM_RECENT's records) when a draw needs it. 1: the threads go on with what is left,
    // as before: in Ocarina of Time (AYN Thor Max, build 487) the hold ended at its 90 s limit with 2,445 vertex records and the slow kinds left, and the prewarm thread was the
    // busiest in freezes of 0.5-0.9 s three minutes into play, with swap near 1 GB
    static int after_hold = -1; if (after_hold < 0) after_hold = VKA_ENV("DM_VK_PREWARM_AFTER_HOLD", 0) != 0;
    // A thread past DM_VK_PREWARM's count (DM_VK_PREWARM_COLD, pw_start) joins only a cold cache: it waits until the records say so, or the hold or the list ends
    if (me >= (uint32_t)g_pw_base) {
        while (!atomic_load(&g_pw_cold) && !atomic_load(&g_prep_over_ns) && atomic_load(&g_pw_next) < n) { usleep(100000); pause_point(); }
    }
    int quit = me >= (uint32_t)g_pw_base && !atomic_load(&g_pw_cold);   // (warm through the hold: takes nothing, counted done below)
    int bg = 0;   // this thread goes on after the hold (a cold cache, DM_VK_PREWARM_COLD_BG)
    // (build 515) The catch-up: with the list done, the background thread goes on with the older vertex records DM_VK_PREWARM_RECENT left to the frame path, the newest
    // first, into the pipeline cache only (pw_cache_only), under the same memory, swap, warning and queue rules. They are left out because the file's cache holds them;
    // a cold cache does not: after build 513's driver change Ocarina of Time's 10,015 older records were built when a draw met them, and the pause menus skipped 46 of
    // 168 draws into kept targets while theirs were made (black bars, AYN Thor Max, 2026-12-06). DM_VK_PREWARM_CATCHUP=0: off
    uint32_t cu_next = 0; int cu_on = me == 0 && g_pw_skip && VKA_ENV("DM_VK_PREWARM_CATCHUP", 1) && !VKA_ENV("DM_VK_PREPARE_CACHE_ALL", 0);
    // (2026-12-12, build 594: default 0, see below) DM_VK_PREWARM_CATCHUP_WARM: with a warm cache the catch-up runs too, after the hold at nice 19 under the same rules, each older record asked of
    // the cache first (pw_cache_only): a hit costs about a millisecond (the hold's 5,154 records took 6.2 s on one thread, build 590) and only the records the cache lacks are
    // compiled. Before, a warm cache left them all to the frame path, and a draw into a kept target (a lightmap, a cubemap) waits for its whole pipeline: 48 waits, 5.4 s, in
    // a 32-minute run, the first five minutes in. 0: a warm cache stops the prewarm with the hold, as before.
    // (build 594) Off by default: each hit leaves the shaders it deserialized in the driver's in-memory pipeline cache, which keeps them after the pipeline is destroyed.
    // Build 593 on the AYN Thor Max (two Ocarina of Time runs, 2026-12-12): the process's anonymous memory 4.3-5.2 GB in play against 3.4-4.0 GB in builds 590 and 591
    // at the same events, RSS 9.1-10.1 GB against 7.2-8.6, more swap and major faults (15,134 in one 224 ms frame), and the player saw busy areas run worse
    int cu_warm = cu_on && VKA_ENV("DM_VK_PREWARM_CATCHUP_WARM", 0);
    #define PW_GO_BG() (atomic_load(&g_pw_cold) == 1 ? VKA_ENV("DM_VK_PREWARM_COLD_BG", 1) : cu_warm)   /* this thread goes on after the hold */
    int counted = 0;   // this thread counted itself done for the hold (pw_thread_done) before going on with the catch-up
    uint32_t bg_mem = (uint32_t)VKA_ENV("DM_VK_PREWARM_BG_MEM_MB", 3072), bg_swap = (uint32_t)VKA_ENV("DM_VK_PREWARM_BG_SWAP_MB", 1024);
    for (;;) {
        if (quit) break;
        pause_point();
        if (!after_hold && !bg && atomic_load(&g_prep_over_ns) && me == 0 && PW_GO_BG()) {
            bg = 1; setpriority(PRIO_PROCESS, 0, 19); atomic_store(&g_bg_tid[0], gettid()); vka_compiler_place(0);   // (off the replay thread's cores in play)
            if (atomic_load(&g_pw_cold) != 1)
                VLOG("prewarm: the boot hold is over with the pipeline cache warm: this thread goes on at nice 19 with the catch-up of %u older records, the cache asked first (DM_VK_PREWARM_CATCHUP_WARM=0: stop with the hold)", g_pw_skip);
            else VLOG("prewarm: the boot hold is over and the pipeline cache cold: this thread goes on with %u records at nice 19 (DM_VK_PREWARM_COLD_BG=0: stop with the hold)",
                 n > atomic_load(&g_pw_seen) + g_pw_skip ? n - atomic_load(&g_pw_seen) - g_pw_skip : 0);
        }
        if (bg) {   // after the hold: only while the phone has room (the memory and swap a frame's own compiles and the game need), and (build 500) while the frame's own
                    // misses wait in the asynchronous queue (their draws are skipped until made: 499's run had one wait 34.6 s, the queue 79 deep), not beside them
            uint64_t t0 = 0, av = 0, sw = 0; const char *why = NULL;
            for (;;) {
                if (atomic_load(&g_pw_next) >= n && !(cu_on && cu_next < g_pw_skip)) break;
                if (vka_mem_trim_active()) why = "Android's memory warning";
                else if (atomic_load(&g_as_depth) > 0) why = "the frame's misses in the asynchronous queue";
                else if ((av = mem_avail_mb()) && av < bg_mem) why = "MemAvailable under DM_VK_PREWARM_BG_MEM_MB";
                else if ((sw = swap_used_mb()) > bg_swap) why = "the game's swap over DM_VK_PREWARM_BG_SWAP_MB";
                else break;
                if (!t0) t0 = now_ns();
                usleep(500000); pause_point();
            }
            if (t0) {   // (build 501) a wait of 10 s or more is logged, at most one line a minute: 500's run showed nothing of why its thread made nothing
                uint64_t w = now_ns() - t0; static uint64_t last_log;
                atomic_fetch_add(&g_pw_memwait_ns, w);
                if (w >= 10000000000ull && now_ns() - last_log >= 60000000000ull) {
                    last_log = now_ns();
                    VLOG("prewarm (after the hold): went on after %.0f s waiting, last for %s (MemAvailable %llu MiB, the game's swap %llu MiB); %u of %u records taken",
                         w / 1e9, why ? why : "?", (unsigned long long)av, (unsigned long long)sw, atomic_load(&g_pw_seen), n);
                }
            }
        }
        else if (!after_hold && atomic_load(&g_prep_over_ns)) {
            if (atomic_load(&g_pw_cold) == 1 && VKA_ENV("DM_VK_PREWARM_COLD_BG", 1)) break;   // (the first thread goes on alone: no stopped-with-the-hold line)
            if (!atomic_exchange(&g_pw_cut, 1)) VLOG("prewarm: stopped with the boot hold, %u of %u records left to the frame path and the file's pipeline cache (DM_VK_PREWARM_AFTER_HOLD=1: go on)",
                                                     n > atomic_load(&g_pw_seen) + g_pw_skip ? n - atomic_load(&g_pw_seen) - g_pw_skip : 0, n);
            break;
        }
        if (me > 0 && mem_mb) { uint64_t t0 = 0, av; while ((av = mem_avail_mb()) && av < mem_mb && atomic_load(&g_pw_next) < n) { if (!t0) t0 = now_ns(); usleep(250000); pause_point(); }
                                if (t0) atomic_fetch_add(&g_pw_memwait_ns, now_ns() - t0); }
        uint32_t i = me == 0 ? atomic_fetch_add(&g_pw_next_mesh, 1) : nm;   // the mesh thread: the next mesh record while there is one
        if (i >= nm) { uint32_t q = atomic_fetch_add(&g_pw_next, 1); i = nm + q; }
        int cu = 0;   // this record is the catch-up's (an older one, into the cache only)
        if (!offs || i >= n || (uint64_t)i >= (uint64_t)max + g_pw_skip) {
            // (build 516) The list done inside the hold: the hold ends when every prewarm thread is done, and this thread used to be one of them here, so it left
            // before it could go on as the background one and the catch-up never ran (515's run, AYN Thor Max, 2026-12-06: the list's 6,163 records in 13 s, then
            // no catch-up line, and 310 of 898 long frames drew with fast-linked pipelines in new areas). It now counts itself done for the hold, waits for the hold's
            // end (the other threads' last records, the skip or DM_VK_PREPARE_MAX_S) and goes on as the background thread
            if (offs && !bg && !counted && cu_on && cu_next < g_pw_skip && !after_hold && PW_GO_BG()) {
                counted = 1; pw_thread_done(n);
                while (!atomic_load(&g_prep_over_ns)) { usleep(100000); pause_point(); }
                continue;
            }
            if (!offs || !bg || !cu_on || cu_next >= g_pw_skip) {
                if (bg && cu_on && cu_next) {   // the catch-up's end: its compiles written now
                    VLOG("prewarm (after the hold): the catch-up is done: %u older records, %u already in the pipeline cache, %u compiled into it (a warm cache asked first), %.0f s since the hold's end",
                         cu_next, atomic_load(&g_cu_hit), atomic_load(&g_cu_miss), (now_ns() - atomic_load(&g_prep_over_ns)) / 1e9);
                    atomic_store(&g_save_soon, 1); vka_pso_save(2);
                }
                break;
            }
            if (!cu_next) VLOG("prewarm (after the hold): the list is done; the catch-up goes on with the %u older vertex records left to the frame path, the most recently used first, into the pipeline cache only (DM_VK_PREWARM_CATCHUP=0: off)", g_pw_skip);
            i = n - ng + g_pw_skip - 1 - cu_next++; cu = 1;
        }
        else if (i >= n - ng && i < n - ng + g_pw_skip) {
            if (pw_cache_all_now()) cu = 1;   // cold boot-hold cache-all: compile into VkPipelineCache and destroy handle immediately (0 MB resident RAM)
            else continue;   // the oldest-used vertex records: left to the frame path (DM_VK_PREWARM_RECENT)
        }
        atomic_fetch_add(&g_pw_seen, 1);
        pwrec r; memcpy(&r, g_pw_load + offs[i], sizeof r);
        const uint8_t *kb = g_pw_load + offs[i] + sizeof r;
        vka_shader *sh[VKA_NSTAGE]; memset(sh, 0, sizeof sh); int bad = !vka_pw_rec_ok(&r, kb);
        if (bad) {}
        else if (!V.memu && pw_memu_rec(&r)) continue;   // (mesh draws native here: a run through compute's compute forms and vertex pipelines are not made, the record kept)
        else if (r.kind == VKA_PW_CS) { if (!(sh[5] = vka_shader_by_key(r.key[0]))) bad = 1; }
        else if (r.kind == VKA_PW_MESH && V.memu) continue;   // (mesh draws through compute: no mesh pipeline, the record kept; their compute forms and vertex pipelines have records of their own)
        else if (r.kind == VKA_PW_MESH) {   // the frame path's stages of a mesh draw (vka_draw.c): task 6, mesh 7, fragment 1
            if (!(sh[7] = vka_shader_by_key(r.key[0])) || !(sh[1] = vka_shader_by_key(r.key[1])) || (r.key[2] && !(sh[6] = vka_shader_by_key(r.key[2])))) bad = 1;
        }
        else {
            for (int s = 0; s < 5; s++) if (r.key[s] && vka_shader_variant_key(r.key[s])) bad = 2;   // an older list's instanced variant: dropped quietly
            for (int s = 0; s < 5 && !bad; s++) if (r.key[s] && !(sh[s] = vka_shader_by_key(r.key[s]))) bad = 1;
            // A mesh shader's generated vertex shader with a pixel shader whose inputs it does not write: no draw pairs them, so a record of an older host (before
            // 73ed0b5c a draw met twice in a look-ahead took its first meeting's vertex shader: docs/reference/rendering.md "Mesh draws through compute matched to the
            // wrong meeting of a record"), which Qualcomm's driver refuses with -13 at every start. Dropped
            if (!bad && sh[0] && sh[0]->memu == 2 && !vka_memu_vs_feeds(sh[0], sh[1])) {
                bad = 3; static _Atomic int n; if (atomic_fetch_add(&n, 1) < 4) VLOG("prewarm: record of vertex %016llx and pixel %016llx dropped: the mesh shader's vertex shader does not write the pixel shader's inputs (a record of an older host)",
                                                                                (unsigned long long)sh[0]->key, (unsigned long long)sh[1]->key);
            }
        }
        vka_layout lay;
        if (!bad && !vka_layout_of(sh, r.kind == VKA_PW_CS, &lay)) bad = 1;
        int skip = 0;   // an instanced run's pipeline with instancing off: not made, kept in the list
        for (int s = 0; s < 2 && !bad && !skip && r.kind == VKA_PW_GFX; s++) if (r.inst[s] && !(sh[s] = vka_inst_variant(sh[s], sh[s]->e->stage * DMSH_VK_STAGE_BINDINGS + r.inst[s] - 1u))) skip = 1;
        if (skip) continue;
        int tok = -1; uint64_t key = 0;
        if (!bad) {   // through the gate after the frame's compiles (gate_enter), then held while another build of this shader runs (gate_hold)
            const vka_shader *pre = r.kind == VKA_PW_CS ? sh[5] : r.kind == VKA_PW_MESH ? sh[7] : sh[0];
            key = pre ? pre->key : 0;
            if (unf_has(key)) {   // its compile did not finish in an earlier run on this driver (unf_load): left out, the record kept
                if (atomic_fetch_add(&g_pw_unf, 1) < 4) VLOG("prewarm leaves out %s pipeline of shader %016llx: its compile did not finish in an earlier run on this driver",
                                                              r.kind == VKA_PW_CS ? "a compute" : r.kind == VKA_PW_MESH ? "a mesh" : "a graphics", (unsigned long long)key);
                continue;
            }
            tok = gate_enter(0, gate_heavy(pre, r.kind == VKA_PW_CS ? NULL : sh[1]));
            // (build 512) Not held for another build of its vertex shader on Turnip: a whole pipeline compiles its vertex shader again for each pixel shader there (linked
            // across the stages), so waiting saves nothing. Ocarina of Time's cold hold, build 511: 0c427d421d301e7c 867 ms then 1006 ms, 80ed58074c8e908e 949 then 861,
            // b1f06157308e3b22 795 then 787, and the holds were 72 of the 840 thread-seconds from 100 s to 300 s. DM_VK_PREWARM_SAME_HOLD=1: held, as other drivers are
            uint64_t hk = r.kind == VKA_PW_GFX && V.driver_id == VK_DRIVER_ID_MESA_TURNIP && !VKA_ENV("DM_VK_PREWARM_SAME_HOLD", 0) ? 0 : key;
            atomic_fetch_add(&g_pw_heavywait_ns, gate_hold(tok, hk));
            spec_begin(key);
        }
        int made = 0, other = 0;   // other: a key of a device with the other vertex input, dropped here (counted once, as dropped, not also as already there)
        uint64_t kt0 = now_ns();
        if (bad) { atomic_fetch_add(&g_pw_bad, 1); pw_mark_bad(offs[i]); }
        else if (r.kind == VKA_PW_CS) {   // (with its retype masks: the module its dispatches use)
            uint64_t m[2] = {0, 0}; if (r.klen == VKA_PW_CS_MASKS) memcpy(m, kb, sizeof m);
            cs_obtain(sh[5], &lay, 1, &made, m[0], m[1], 0);
        }
        else {
            vka_gkey k; memset(&k, 0, sizeof k); memcpy(&k, kb, r.klen < sizeof k ? r.klen : sizeof k);
            if (k.vin_static != (uint32_t)!V.vin_dyn) { atomic_fetch_add(&g_pw_bad, 1); other = 1; }   // a list from a device with the other vertex input (not this one's keys)
            else {
                gkey_full fk; memset(&fk, 0, sizeof fk); memcpy(fk.sh, sh, sizeof fk.sh); fk.layout = lay.layout; fk.k = k;
                size_t len = k.vin_static ? sizeof fk : offsetof(gkey_full, k.va);
                if (cu) { made = pw_cache_only(&fk, fnv(&fk, len, 1469598103934665603ull), sh, &lay, &k);
                    if (bg && cu_next && cu_next % 2000 == 0)   // (2026-12-12: build 593's first run ended with no catch-up line, and its hits log nothing: how far it got was a guess)
                        VLOG("prewarm (after the hold): catch-up %u of %u older records, %u already in the pipeline cache, %u compiled into it, %.0f s since the hold's end",
                             cu_next, g_pw_skip, atomic_load(&g_cu_hit), atomic_load(&g_cu_miss), (now_ns() - atomic_load(&g_prep_over_ns)) / 1e9); }
                else {
                    pwrec h = r; h.bad = 0; tl_pwh = vka_pw_hash(&h, kb);   // (kept in its gval: its first draw marks the record used)
                    gfx_obtain(&fk, fnv(&fk, len, 1469598103934665603ull), len, sh, &lay, &k, 1, &made);
                    tl_pwh = 0;
                }
            }
        }
        if (!bad) spec_end(key);
        gate_leave(tok);
        if (made) { atomic_fetch_add(&g_pw_made, 1); if (!cu) pw_cold_note(now_ns() - kt0); }   // (the catch-up's builds are compiles by choice: they say nothing of the cache) else if (!bad && !other) atomic_fetch_add(&g_pw_had, 1);
        // Saves come from the replay thread's submissions (vka_pso_save), and the boot hold keeps the game from submitting: a run stopped or killed in the hold kept
        // none of its compiles, and the next run made them again (Ocarina of Time on Turnip, 2026-11-22: runs stopped at 90 s and 200 s of a 204 s hold saved nothing).
        // While the hold runs, the prewarm threads ask for the save themselves, due on the same DM_VK_PCACHE_SAVE_S schedule, on the saver thread
        if (made && atomic_load(&g_prep)) vka_pso_save(0);
        setpriority(PRIO_PROCESS, 0, bg ? 19 : 10);   // back under the game's threads if a waiting frame path raised it (busy_wait)
        if (bg && made) { static _Atomic uint32_t bgn; uint32_t c = atomic_fetch_add(&bgn, 1) + 1;   // (build 501: its progress, every 500 records it made)
            if (c % 500 == 0) VLOG("prewarm (after the hold): %u records made, %u of %u taken, %u of %u older ones in the catch-up, %.0f s waited in all", c, atomic_load(&g_pw_seen), n, cu_next, g_pw_skip, atomic_load(&g_pw_memwait_ns) / 1e9);
            if (cu && c % 500 == 0) { atomic_store(&g_save_soon, 1); vka_pso_save(2); } }   // (the catch-up's pipelines written as it goes, not kept for the run's end)
        if (bg && made) {   // (build 500) the optimizer's heat rule: with the CPU at DM_VK_OPT_HOT_C or more, rest as long as the build took (91-94 C in 499's run)
            extern _Atomic int vka_cpu_c; int hot = VKA_ENV("DM_VK_OPT_HOT_C", 90); uint64_t kns = now_ns() - kt0;
            if (hot > 0 && atomic_load(&vka_cpu_c) >= hot) { struct timespec rs = {(time_t)(kns / 1000000000ull), (long)(kns % 1000000000ull)}; nanosleep(&rs, NULL); }
        }
    }
    free(offs);
    if (!counted) pw_thread_done(n);
    #undef PW_GO_BG
    return NULL;
}
// DM_VK_PREWARM threads (default 4, at most 4; 2 before 2026-11-08). With the pipeline cache warm a key costs a few milliseconds (297 in 0.1 s on 2 threads); with it
// cold each is a compile of 60-100 ms, some vertex and mesh ones 2-9 s on Qualcomm's compiler, and Ocarina of Time's title scene alone needs about 130, so the list is
// done before the game's first 3D frame only on more threads. They run at nice 10, under the game's threads, during logos and menus that leave most cores idle.
// Default off on Qualcomm's driver before 512.800 (V.qcom_old): 512.676 appears to keep about 6 MB of memory outside the process per pipeline (MemAvailable against the pipeline count), and the list's ~650 pipelines
// took MemAvailable from 3.3 GB to 1.1-1.6 GB in Fire Emblem Fortune's Weave's opening (321 made without it); the low-memory killer then ended the game in the class showcase. DM_VK_PREWARM=<n> wins
// The performance cores: those outside the slowest cluster by cpuinfo_max_freq (5 of the Snapdragon 8 Gen 2's 8); 0 when not readable or all alike (build 512)
static int pw_perf_cores(void) {
    long nc = sysconf(_SC_NPROCESSORS_CONF); if (nc < 1 || nc > 64) return 0;
    unsigned long f[64], lo = 0; int n = 0;
    for (long c = 0; c < nc; c++) { char p[96]; snprintf(p, sizeof p, "/sys/devices/system/cpu/cpu%ld/cpufreq/cpuinfo_max_freq", c); FILE *fp = fopen(p, "re"); f[c] = 0;
        if (fp) { if (fscanf(fp, "%lu", &f[c]) != 1) f[c] = 0; fclose(fp); } if (!f[c]) return 0; if (!lo || f[c] < lo) lo = f[c]; }
    for (long c = 0; c < nc; c++) if (f[c] > lo) n++;
    return n;
}
static void pw_start(void) {
    int nt = VKA_ENV("DM_VK_PREWARM", V.qcom_old ? 0 : 4);
    if (nt <= 0 || !g_pw_load_n) { atomic_store(&g_pw_over, 1); if (g_pw_load_n) VLOG("prewarm: off (%s): %u keys not made ahead", getenv("DM_VK_PREWARM") ? "DM_VK_PREWARM=0" : "default on Qualcomm's driver before 512.800; DM_VK_PREWARM=4 on", g_pw_load_n); return; }
    if (nt > 4) nt = 4;
    g_pw_base = nt;
    {   // (build 499) how often the list's vertex records share their shaders: what linking from per-shader libraries saves with a cold cache (pw_link_now)
        uint32_t cap = 1; while (cap < 4 * g_pw_load_n + 4) cap <<= 1;
        uint64_t *set = calloc(cap, sizeof *set); uint32_t nv = 0, nf = 0, ng = 0;
        for (size_t o = 0, j = 0; set && j < g_pw_load_n; j++) {
            pwrec r; memcpy(&r, g_pw_load + o, sizeof r); o += pw_size(&r);
            if (r.kind == VKA_PW_CS || r.kind == VKA_PW_MESH) continue;
            ng++;
            for (int st = 0; st < 2; st++) { uint64_t kk = r.key[st] ^ (st ? 0x9E3779B97F4A7C15ull : 0); if (!kk) continue;
                uint32_t q = (uint32_t)((kk * 0x9E3779B97F4A7C15ull) >> 32) & (cap - 1);
                while (set[q] && set[q] != kk) q = (q + 1) & (cap - 1);
                if (!set[q]) { set[q] = kk; if (st) nf++; else nv++; } }
        }
        free(set);
        if (ng) VLOG("prewarm list: %u vertex pipeline records use %u distinct vertex and %u distinct fragment shaders (%.1f records per fragment shader)", ng, nv, nf, nf ? (double)ng / nf : 0.0);
    }
    // (they join a cold cache only: pw_main) Build 506: 3 by default (1 before), as many as the hold's compile slots (DM_VK_PREPARE_SLOTS, 4), at most 4 threads in all
    // and half the CPUs. Build 512: by default as many as the performance cores (pw_perf_cores: all but the slowest cluster, at most 6), and the hold's slots follow
    // (gate_cap): build 511's cold hold kept 4 threads 91 % busy on the Snapdragon 8 Gen 2's 5 (3.63 cores of 4 from 100 s to 300 s)
    { long nc = sysconf(_SC_NPROCESSORS_ONLN); int pc = pw_perf_cores(), lim = pc > 0 ? pc : nc >= 4 ? (int)(nc / 2) : 2; if (lim > 6) lim = 6; if (lim < nt) lim = nt;
      int ex = VKA_ENV("DM_VK_PREWARM_COLD", lim - nt);
      if (ex > 0 && g_pw_load_n >= 4 * PW_COLD_N) { nt = nt + ex > lim ? lim : nt + ex; atomic_store(&g_pw_hold_threads, nt); } }
    pw_malloc_tune();   // DM_MALLOC_CACHE, DM_MALLOC_TSDS (build 508, experiments)
    heavy_load();   // the shaders earlier runs found long on this driver (build_end)
    // (build 507) A pipeline cache that started empty (no file, another driver's or shader library's, DM_VK_PCACHE_COLD) with a list to make is cold from the first record:
    // the threads DM_VK_PREWARM_COLD adds start at once instead of after the 32 slow records pw_cold_note waits for (build 506's cold test: 99 records, 15 s, on one thread)
    if (!g_main_n && !g_pc_read && g_pw_load_n >= 4 * PW_COLD_N && !atomic_load(&g_pw_cold)) {
        atomic_store(&g_pw_cold, 1);
        VLOG("prewarm: the pipeline cache started empty with %u records to make: cold from the start, %d prewarm threads in the boot hold, which goes on until they are done "
             "(DM_VK_PREPARE_COLD_MAX_S, the player's Skip) and one after it at the lowest priority", g_pw_load_n, nt);
    }
    g_pw_t0 = now_ns();
    // The boot hold (prep_wait) starts with the threads, so their first compiles already have its slots. g_pw_threads is the count before any thread runs: a thread
    // that finished its share while later ones were still being made counted itself the last (the done line early, and with the hold, the hold over too soon)
    if (VKA_ENV("DM_VK_PREPARE", 1)) { g_prep_t0 = now_ns(); atomic_store(&g_prep, 1); atomic_store(&g_gate_t, 0); prep_clock(1); }
    g_pw_threads = nt;
    int made = 0;
    for (int i = 0; i < nt; i++) { pthread_t th; if (!vka_compiler_thread(&th, pw_main, NULL)) { pthread_detach(th); made++; } }
    if (made < nt) {   // (a thread not made: the count the others compare with comes down; if that leaves the last one done already, the hold ends here)
        uint32_t done = atomic_load(&g_pw_done); g_pw_threads = made;
        if (!made || done >= (uint32_t)made) { prep_end("no prewarm thread left to wait for"); atomic_store(&g_pw_over, 1); }
    }
    VLOG("prewarm: %u pipeline keys of earlier runs made ahead on %d background threads (DM_VK_PREWARM=0 off; %d more if the pipeline cache is cold, DM_VK_PREWARM_COLD)%s", g_pw_load_n, g_pw_base,
         g_pw_threads > g_pw_base ? g_pw_threads - g_pw_base : 0,
         atomic_load(&g_prep) ? "; the game waits until they are done (the boot hold, DM_VK_PREPARE=0 off)" : "");
}

// ---------- Graphics pipelines: the lookup ----------
// The entry of a key, made by this thread when no one has it (made = 1). A key another thread is making (busy): the frame path waits for it (the time goes to the [longframe]
// line's prewarm wait), a prewarm thread goes on to its next key
// The frame path waits for another thread making the same key (caller holds g_mu). A prewarm thread runs at nice 10, under the game's threads, so the frame waited for a
// low-priority build (a priority inversion, worse than making it itself): that thread is raised to the waiter's priority for the rest of its build (pw_main puts itself back
// at nice 10 before its next key)
static void busy_wait(gval *g) {
    uint64_t t0 = now_ns();
    if (g->pw && g->tid > 0) { errno = 0; int me = getpriority(PRIO_PROCESS, 0); if (!(me == -1 && errno)) setpriority(PRIO_PROCESS, (id_t)g->tid, me); }
    while (g->busy) pthread_cond_wait(&g_busy_cv, &g_mu);
    atomic_fetch_add(&g_pw_wait_ns, now_ns() - t0);
}
// (build 502) The same for a kept target, at most ms (DM_VK_PSO_KEPT_WAIT_MS, as a kept target's own new compile, kw_wait): 1 made, 0 still busy (its draws skipped until
// made, the kept rule's risk). The prewarm thread that goes on after the boot hold (DM_VK_PREWARM_COLD_BG) builds at nice 19 a key a kept target then asks for, and
// busy_wait waited for all of that build: 5.4 s in build 501's run (AYN Thor Max, 2026-12-05), part of 25 of its frames of 250 ms or more
static _Atomic uint64_t g_kb_n, g_kb_late;
static int busy_wait_for(gval *g, int ms) {
    uint64_t t0 = now_ns();
    if (g->pw && g->tid > 0) { errno = 0; int me = getpriority(PRIO_PROCESS, 0); if (!(me == -1 && errno)) setpriority(PRIO_PROCESS, (id_t)g->tid, me); }
    struct timespec dl; clock_gettime(CLOCK_REALTIME, &dl);
    dl.tv_sec += ms / 1000; dl.tv_nsec += (long)(ms % 1000) * 1000000L; if (dl.tv_nsec >= 1000000000L) { dl.tv_sec++; dl.tv_nsec -= 1000000000L; }
    while (g->busy) if (pthread_cond_timedwait(&g_busy_cv, &g_mu, &dl) == ETIMEDOUT) break;
    atomic_fetch_add(&g_pw_wait_ns, now_ns() - t0);
    atomic_fetch_add(&g_kb_n, 1); if (g->busy) atomic_fetch_add(&g_kb_late, 1);
    return !g->busy;
}
// DM_VK_PSO_ASYNC=N (restart; default 0 = off): a stopgap for frame-path pipelines on slow compilers (Turnip on the Adreno 740 made Donkey Kong Bananza's fragment shader
// libraries in 77-213 ms, 96 pipelines and 13.7 s of frame waits in 40 s of wall punching). The frame path still makes the cache-only try (a fraction of a millisecond when
// the pipeline cache has it); on a miss the entry is made on one of N background threads (at most 4) and its draws are skipped until it is there, as Eden's asynchronous
// shaders do. A skipped draw is missing from that frame only where the game draws its targets again every frame; a pass into a target the game drew in neither of the two
// frames before (one it draws once and keeps: Unreal Engine 5's colour grading volume, whose skipped draw left Orbitals' menus black) waits for its pipeline instead
// (vka_pso_redrawn, vka_draw.c pass_redrawn; counted as "waited"). Mesh pipelines are still made on the frame path; compute pipelines go through the same queue
// (DM_VK_CS_ASYNC, cs_obtain). Open: the cause, slow library compiles on Turnip, is not addressed. cs: a compute job (sh[5] its shader, g an entry of g_cs; len, k unused)
int vka_pso_redrawn = 1;
static _Atomic uint64_t g_kept_ns, g_kept_over; static _Atomic uint32_t g_kept_frame;   // DM_VK_PSO_KEPT_MS (kept_over)
static _Atomic uint64_t g_as_kept;   // frame-path builds for passes whose targets are not drawn every frame
static _Atomic uint64_t g_kept_hits;   // ... of them found in the cache before the gate (build 491)
typedef struct as_job { struct as_job *next; gval *g; size_t len; vka_shader *sh[VKA_NSTAGE]; vka_layout lay; vka_gkey k; uint64_t t0, cost; int cs; uint64_t umask, smask; } as_job;   // umask, smask: a compute job's retyped images (cs_obtain)
static as_job *g_as_head, **g_as_tail = &g_as_head; static pthread_mutex_t g_as_mu = PTHREAD_MUTEX_INITIALIZER; static pthread_cond_t g_as_cv = PTHREAD_COND_INITIALIZER;
static _Atomic uint64_t g_as_queued, g_as_made, g_as_skips, g_as_ns, g_as_lat_max_ns; static _Atomic int g_as_depth, g_as_depth_max;
static _Atomic int g_csw_busy;   // a compute compile a dispatch waits for, running on its own thread (DM_VK_CS_WAIT_MS, csw_wait)
static _Atomic uint64_t g_csw_n, g_csw_late, g_csw_ns;   // dispatches that waited, those whose pipeline was not made in time, the frame's time waiting
static _Atomic int g_kw_busy; static _Atomic uint64_t g_kw_n, g_kw_late, g_kw_queued, g_kw_ns;   // kept-target compiles the frame waited for (DM_VK_PSO_KEPT_WAIT_MS, kw_wait): waits, those not made in time, those queued as another ran, the frame's time
// The queue's order (vka_psogate.h vkpg_take_oldest): the job of least predicted cost first, the oldest in its turn. DM_VK_PSO_ORDER=0 (restart): arrival order, as
// before 2026-11-11. DM_VK_PSO_FAIR_MS (restart, 2000; 0 never): how long the oldest job waits before it takes turns with the cheapest. Under g_as_mu: g_as_credit (ns)
static int g_as_order = -1; static uint64_t g_as_fair_ns; static int64_t g_as_credit; static uint64_t g_as_cheap_n, g_as_old_n, g_as_lat_cheap_ns, g_as_lat_old_ns;
// A job's predicted cost: the SPIR-V bytes of its stages (a library part's compile on Turnip grew with them: ~25-170 ms under 70 KB, 1.6-3.8 s for the market's
// shaders of 88-130 KB), a shader in the .heavy list (it took DM_VK_PREWARM_HEAVY_MS or more before) counted as 64 MiB more, so after every unknown one
static uint64_t as_cost(vka_shader *const sh[VKA_NSTAGE]) {
    uint64_t c = 0;
    for (int i = 0; i < VKA_NSTAGE; i++) {   // every stage: a mesh pipeline's task and mesh shaders (6, 7) too
        const vka_shader *s = sh[i]; if (!s) continue;
        const dmsh_vk_module *m = s->lib && s->e ? vka_shlib_module(s->lib, s->e, DMSH_VK_MOD_BASE) : NULL;
        c += m ? m->size : 65536;
        if (heavy_has(s->key)) c += 64ull << 20;
    }
    return c;
}
static void gfx_build(gval *g, size_t len, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k, int prewarm, int async, uint64_t t_make);
static void cs_build(gval *g, vka_shader *cs, const vka_layout *lay, uint64_t umask, uint64_t smask, int prewarm, int async);
static void as_compile(as_job *j, int mode, uint64_t *cost, uint64_t *latency) {
    const vka_shader *pre = j->cs ? j->sh[5] : j->sh[7] ? j->sh[7] : j->sh[0];
    uint64_t key = pre ? pre->key : (j->sh[1] ? j->sh[1]->key : 0);
    int tok = gate_enter(mode, gate_heavy(pre, j->cs ? NULL : j->sh[1]));
    gate_hold(tok, key);
    uint64_t t0 = now_ns();
    if (j->cs) cs_build(j->g, j->sh[5], &j->lay, j->umask, j->smask, 0, 1);   // (cs_build takes its module under a hold of its own: DM_VK_MOD_RELEASE)
    else gfx_build(j->g, j->len, j->sh, &j->lay, &j->k, 0, mode == VKPG_FRAME, j->t0);
    gate_leave(tok);
    uint64_t t1 = now_ns(), lat = t1 - j->t0, cur = atomic_load(&g_as_lat_max_ns);
    while (lat > cur && !atomic_compare_exchange_weak(&g_as_lat_max_ns, &cur, lat)) {}
    if (cost) *cost = t1 - t0;
    if (latency) *latency = lat;
    atomic_fetch_add(&g_as_ns, t1 - t0); atomic_fetch_add(&g_as_made, 1); atomic_fetch_sub(&g_as_depth, 1);
    free(j);
}
static void as_promote(gval *g) {
    pthread_mutex_lock(&g_as_mu);
    as_job **p = &g_as_head;
    while (*p && (*p)->g != g) p = &(*p)->next;
    as_job *j = *p;
    if (j) {
        *p = j->next;
        if (g_as_tail == &j->next) g_as_tail = p;
    }
    pthread_mutex_unlock(&g_as_mu);
    if (j) as_compile(j, VKPG_REQUIRED, NULL, NULL);
}
static void *as_main(void *a) {
    (void)a; pthread_setname_np(pthread_self(), "vk-psoasync"); vka_fp_host("vk-psoasync"); vka_compiler_place(0);
    setpriority(PRIO_PROCESS, 0, 10);   // under the game's threads, as the prewarm threads: no frame waits for these builds (their draws are skipped instead)
    for (;;) {
        pause_point();
        pthread_mutex_lock(&g_as_mu);
        while (!g_as_head) pthread_cond_wait(&g_as_cv, &g_as_mu);
        // The oldest (the head) in its turn, else the cheapest (the first of least cost: arrival order among equals)
        as_job **pp = &g_as_head; int oldest = 1;
        if (g_as_order && !vkpg_take_oldest(now_ns() - g_as_head->t0, g_as_fair_ns, g_as_credit)) {
            for (as_job **q = &g_as_head; *q; q = &(*q)->next) if ((*q)->cost < (*pp)->cost) pp = q;
            oldest = pp == &g_as_head;   // (the cheapest is the oldest: counted as an oldest pick)
        }
        as_job *j = *pp; *pp = j->next;
        if (g_as_tail == &j->next) g_as_tail = pp;
        pthread_mutex_unlock(&g_as_mu);
        uint64_t cost, lat;
        as_compile(j, VKPG_FRAME, &cost, &lat);
        pthread_mutex_lock(&g_as_mu);
        if (oldest) { g_as_credit -= (int64_t)cost; g_as_old_n++; g_as_lat_old_ns += lat; } else { g_as_credit += (int64_t)cost; g_as_cheap_n++; g_as_lat_cheap_ns += lat; }
        if (g_as_credit > (int64_t)g_as_fair_ns) g_as_credit = (int64_t)g_as_fair_ns;   // (cheap time saved up while nothing was old does not buy a run of oldest picks later)
        pthread_mutex_unlock(&g_as_mu);
    }
    return NULL;
}
static int g_as_n;
static void as_start(void) {
    int v = VKA_ENV("DM_VK_PSO_ASYNC", 0); v = v < 0 ? 0 : v > 4 ? 4 : v;
    g_as_order = VKA_ENV("DM_VK_PSO_ORDER", 1) != 0; { int f = VKA_ENV("DM_VK_PSO_FAIR_MS", 2000); g_as_fair_ns = f > 0 ? (uint64_t)f * 1000000ull : (uint64_t)INT64_MAX; }   // (0: the oldest never takes a turn)
    for (int i = 0; i < v; i++) { pthread_t th; if (!vka_compiler_thread(&th, as_main, NULL)) { pthread_detach(th); g_as_n++; } }
    if (v) VLOG("asynchronous pipelines: %d of %d background threads (DM_VK_PSO_ASYNC): a pipeline the cache lacks is made off the frame path and its draws are skipped until then", g_as_n, v);
}
static int as_threads(void) { static pthread_once_t once = PTHREAD_ONCE_INIT; pthread_once(&once, as_start); return g_as_n; }
static void as_queue(gval *g, size_t len, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k, uint64_t t0) {
    as_job *j = malloc(sizeof *j);
    if (!j) { gfx_build(g, len, sh, lay, k, 0, 0, t0); return; }
    j->next = NULL; j->g = g; j->len = len; memcpy(j->sh, sh, sizeof j->sh); j->lay = *lay; j->k = *k; j->t0 = t0; j->cost = as_cost(sh); j->cs = 0;
    int d = atomic_fetch_add(&g_as_depth, 1) + 1, m = atomic_load(&g_as_depth_max);
    while (d > m && !atomic_compare_exchange_weak(&g_as_depth_max, &m, d)) {}
    atomic_fetch_add(&g_as_queued, 1);
    pthread_mutex_lock(&g_as_mu); *g_as_tail = j; g_as_tail = &j->next; pthread_cond_signal(&g_as_cv); pthread_mutex_unlock(&g_as_mu);
}
void vka_pso_async_line(char *out, size_t n) {
    if (!n) return;
    out[0] = 0;
    if (as_threads() <= 0) return;
    pthread_mutex_lock(&g_as_mu);
    uint64_t cn = g_as_cheap_n, on = g_as_old_n; double cl = cn ? g_as_lat_cheap_ns / 1e6 / cn : 0.0, ol = on ? g_as_lat_old_ns / 1e6 / on : 0.0;
    pthread_mutex_unlock(&g_as_mu);
    snprintf(out, n, "asynchronous: %llu queued, %llu made (%.0f ms in all, longest wait from the miss %.0f ms), deepest queue %d, draws skipped waiting %llu, "
             "%llu made on the frame path for targets not drawn every frame (%llu from the cache without the gate; %llu more sent to the background past DM_VK_PSO_KEPT_MS); "
             "background compiles %d at once (%s), their gate held the frame's %.0f ms and the speculative ones %.0f ms; "
             "taken %s: %llu cheapest (mean wait %.0f ms), %llu oldest (mean wait %.0f ms); "
             "compute dispatches that waited for their pipeline %llu, %llu of them not made in time, %.0f ms in all (DM_VK_CS_WAIT_MS)",
             (unsigned long long)atomic_load(&g_as_queued), (unsigned long long)atomic_load(&g_as_made), atomic_load(&g_as_ns) / 1e6, atomic_load(&g_as_lat_max_ns) / 1e6,
             atomic_load(&g_as_depth_max), (unsigned long long)atomic_load(&g_as_skips), (unsigned long long)atomic_load(&g_as_kept), (unsigned long long)atomic_load(&g_kept_hits), (unsigned long long)atomic_load(&g_kept_over), atomic_load(&g_gate_slots), pso_overlap() ? "ungated: DM_VK_PREWARM_OVERLAP=1" : "by memory, DM_VK_PSO_SLOTS",
             atomic_load(&g_gate_frame_wait_ns) / 1e6, atomic_load(&g_gate_spec_wait_ns) / 1e6,
             g_as_order ? "least cost first, the oldest in turn (DM_VK_PSO_ORDER)" : "in arrival order (DM_VK_PSO_ORDER=0)",
             (unsigned long long)cn, cl, (unsigned long long)on, ol,
             (unsigned long long)atomic_load(&g_csw_n), (unsigned long long)atomic_load(&g_csw_late), atomic_load(&g_csw_ns) / 1e6);
    static _Atomic uint64_t kw_said;   // (printed when it changed: this line is made with each pipelines line)
    uint64_t kw_now = atomic_load(&g_kw_n) + atomic_load(&g_kw_queued) + atomic_load(&g_kb_n);
    if (kw_now != atomic_exchange(&kw_said, kw_now))
        VLOG("kept-target compiles: %llu waited for, %llu of them not made in time (their draws skipped until made), %llu queued as another ran, the frame's time %.0f ms; "
             "%llu waits for a build already running (prewarm or background), %llu of them past the limit (DM_VK_PSO_KEPT_WAIT_MS)",
             (unsigned long long)atomic_load(&g_kw_n), (unsigned long long)atomic_load(&g_kw_late), (unsigned long long)atomic_load(&g_kw_queued), atomic_load(&g_kw_ns) / 1e6,
             (unsigned long long)atomic_load(&g_kb_n), (unsigned long long)atomic_load(&g_kb_late));
}
// DM_VK_PSO_KEPT_MS=<ms> (live; default 0 = no budget): the frame path's time a frame for the pipelines it makes itself because their pass's targets were drawn in
// neither of the two frames before (the kept targets, vka_pso_redrawn). Past it, the frame's further misses go to the asynchronous threads like any other, their
// draws skipped until made. At a scene change every target is new, so the rule made the frame path build them all: Ocarina of Time entering an area on Turnip (AYN Thor
// Max, 2026-11-25) built 110 pipelines in one frame (26.3 s) and 268 in that run, against 43 before it. The risk is the rule's reason: a target drawn once and kept
// (Unreal Engine 5's colour grading volume) misses that draw until the game draws it again
static int kept_over(void) {
    int ms = VKA_ENV("DM_VK_PSO_KEPT_MS", 0);
    if (ms <= 0) return 0;
    uint32_t f = (uint32_t)vka_frame();
    if (atomic_load(&g_kept_frame) != f) { atomic_store(&g_kept_frame, f); atomic_store(&g_kept_ns, 0); }
    return atomic_load(&g_kept_ns) >= (uint64_t)ms * 1000000ull;
}
// DM_VK_PSO_SYNC_MS=<ms> (live; default 0): with DM_VK_PSO_ASYNC threads, how long a frame may wait in all for pipelines that are really compiled before the draws of its
// further misses are skipped until made: a single new shader is waited for and never pops, eleven in one frame no longer stop the game for all of them in a row (Ocarina of
// Time's Zero-Pop, 2.0.720: 11 pipelines of 0.36-0.54 s each on the frame path, a 4.0 s frame; 1.9, 1.7 and 1.5 s others). The replay thread's alone
static uint64_t g_sync_ns; static uint64_t g_sync_n, g_sync_late;
static void sync_wait(gval *g);
static int sync_left(void) {   // ms
    int ms = VKA_ENV("DM_VK_PSO_SYNC_MS", 0);
    if (ms <= 0) return 0;
    // (2.0.727) A budget that fills again at a tenth of the time that passes, not each frame's own: seven frames in a row had each waited their 500 ms (3.6 s at one place)
    static uint64_t at; uint64_t t = now_ns(), back = at ? (t - at) / 10 : 0; at = t;
    g_sync_ns = g_sync_ns > back ? g_sync_ns - back : 0;
    int used = (int)(g_sync_ns / 1000000ull);
    return ms - used < 20 ? 0 : ms - used;
}
static void kept_spent(uint64_t t0) { atomic_fetch_add(&g_kept_ns, now_ns() - t0); }
// DM_VK_PSO_KEPT_WAIT_MS (live; default 0 = the frame makes it, however long; build 492): a kept target's pipeline that the cache lacks (its cache-only try
// missed, so a real compile) starts at once on a thread of its own, and the frame waits up to this long for it; past that its draws are skipped until it is made,
// like an asynchronous miss's. On Turnip such a compile takes 0.3-3.5 s, all of it the frame's before: an AYN Odin 2 Pro (12 GB) on build 490 with a cold cache
// had frames of 1-3.5 s, one or two kept compiles each, through a new area (and with another driver's 23 MB cache, 15 frames of a second or more in 70 s of play).
// The risk is the kept rule's (kept_over above): a target drawn only once misses that draw. One at a time, like DM_VK_CS_WAIT_MS's compute waits: while one runs
// past its wait, a further kept miss goes to the background queue. late and refs as csw_job's
typedef struct { as_job *j; int late; _Atomic int refs; } kw_job;
static void kw_put(kw_job *w) { if (atomic_fetch_sub(&w->refs, 1) == 1) free(w); }
static void *kw_main(void *a) {
    kw_job *w = a;
    pthread_setname_np(pthread_self(), "vk-keptwait"); vka_fp_host("vk-keptwait"); vka_compiler_place(0);
    as_compile(w->j, VKPG_FRAME, NULL, NULL);   // (frees the job: as a background miss, through the gate, linked from parts; its time not the frame's)
    pthread_mutex_lock(&g_mu); int late = w->late; pthread_mutex_unlock(&g_mu);
    if (late) atomic_store(&g_kw_busy, 0);
    kw_put(w);
    return NULL;
}
static as_job *as_job_new(gval *g, size_t len, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k, uint64_t t0) {
    as_job *j = malloc(sizeof *j);
    if (!j) return NULL;
    j->next = NULL; j->g = g; j->len = len; memcpy(j->sh, sh, sizeof j->sh); j->lay = *lay; j->k = *k; j->t0 = t0; j->cost = as_cost(sh); j->cs = 0;
    atomic_fetch_add(&g_as_depth, 1);   // (as_compile counts it down)
    return j;
}
// g (busy, just put in the map) made on its own thread, waited for up to ms: 1 made in time, 0 still being made (its draws skipped), -1 not started (another waited
// compile still runs, or no thread or memory): the caller queues it
static int kw_wait(gval *g, size_t len, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k, uint64_t t0, int ms) {
    int z = 0;
    if (!atomic_compare_exchange_strong(&g_kw_busy, &z, 1)) return -1;
    kw_job *w = malloc(sizeof *w);
    as_job *j = w ? as_job_new(g, len, sh, lay, k, t0) : NULL;
    if (!j) { free(w); atomic_store(&g_kw_busy, 0); return -1; }
    w->j = j; w->late = 0; atomic_init(&w->refs, 2);
    uint64_t tw = now_ns();
    pthread_t th;
    if (vka_compiler_thread(&th, kw_main, w)) { free(j); free(w); atomic_fetch_sub(&g_as_depth, 1); atomic_store(&g_kw_busy, 0); return -1; }
    pthread_detach(th);
    struct timespec dl; clock_gettime(CLOCK_REALTIME, &dl);
    uint64_t ns = (uint64_t)dl.tv_nsec + (uint64_t)ms * 1000000ull;
    dl.tv_sec += (time_t)(ns / 1000000000ull); dl.tv_nsec = (long)(ns % 1000000000ull);
    pthread_mutex_lock(&g_mu);
    while (__atomic_load_n(&g->busy, __ATOMIC_ACQUIRE)) if (pthread_cond_timedwait(&g_busy_cv, &g_mu, &dl)) break;
    int done = !__atomic_load_n(&g->busy, __ATOMIC_ACQUIRE);
    if (!done) w->late = 1;   // (under g_mu: the thread reads it after g is published)
    uint64_t dt = now_ns() - tw;
    g_create_ns += dt;   // (the frame's time: the [longframe] line's pipelines)
    pthread_mutex_unlock(&g_mu);
    if (done) atomic_store(&g_kw_busy, 0);
    kw_put(w);
    atomic_fetch_add(&g_kw_n, 1); atomic_fetch_add(&g_kw_ns, dt);
    if (!done) {
        atomic_fetch_add(&g_kw_late, 1);
        static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16) VLOG("kept-target pipeline not made in %d ms (DM_VK_PSO_KEPT_WAIT_MS): made on its own thread, its draws skipped until then", ms);
    }
    return done;
}
static gval *gfx_obtain(const gkey_full *fk, uint64_t h, size_t len, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k, int prewarm, int *made) {
    *made = 0;
    int async = !prewarm && !sh[7] && as_threads() > 0, kept = async && !vka_pso_redrawn;
    if (kept && kept_over()) { kept = 0; atomic_fetch_add(&g_kept_over, 1); }   // this frame's budget for them spent (DM_VK_PSO_KEPT_MS): to the background
    if (kept) async = 0;   // a pass into a target the game keeps: its draws must not be skipped (vka_draw.c pass_redrawn)
    uint64_t t_kept = kept ? now_ns() : 0;
    pthread_mutex_lock(&g_mu);
    gval *g = km_get(&g_gfx, fk, h);
    if (g) {
        if (g->busy && (prewarm || async)) { pthread_mutex_unlock(&g_mu); if (async) sync_wait(g); return prewarm ? NULL : g; }
        int kwb = 0;
        if (g->busy && kept) {
            atomic_fetch_add(&g_as_kept, 1);
            pthread_mutex_unlock(&g_mu);
            as_promote(g);
            pthread_mutex_lock(&g_mu);
            kwb = VKA_ENV("DM_VK_PSO_KEPT_WAIT_MS", 0);
        }
        if (g->busy && kwb > 0) busy_wait_for(g, kwb);   // (build 502: bounded; still busy: returned busy, its draws skipped until made)
        else if (g->busy) busy_wait(g);
        pthread_mutex_unlock(&g_mu);
        if (t_kept) kept_spent(t_kept);
        return g;
    }
    g = calloc(1, sizeof *g); g->busy = 1; g->pw = (uint8_t)(prewarm != 0); g->tid = prewarm ? gettid() : 0; g->pwh = prewarm ? tl_pwh : 0; km_put(&g_gfx, fk, h, g);
    pthread_mutex_unlock(&g_mu);
    uint64_t t_make = now_ns();
    // A kept target's pipeline tries the cache too before the gate (build 491): the gate holds one compile while memory is low, and the frame waited there for a
    // background compile (the optimizer's or an asynchronous one, 0.4-1 s on Turnip) only to find its pipeline in the cache in a fraction of a millisecond.
    // Ocarina of Time (AYN Thor Max, build 490): 606 kept builds in a run, 27 of its 47 frames of 250 ms or more with 'vk-psopt' or 'vk-psoasync' the busiest
    // thread, the frame's GPU work 35 ms, its own pipeline time under 1 ms
    if (async || kept) {
        pc_open();
        VkPipeline p = VK_NULL_HANDLE;
        pstate *P = calloc(1, sizeof *P);
        // The cache-only try needs pipelineCreationCacheControl. Without GPL too on Turnip, which answers from its cache (2.0.722): until then every pipeline an earlier run
        // had made went through the background there, its draws skipped for nothing (Ocarina of Time, DM_VK_GPL=0: 430 of 1.7 ms each and 910 draws skipped in 2,100 frames)
        if (P && (gpl_on() || (V.cache_ctl && V.driver_id == VK_DRIVER_ID_MESA_TURNIP)) && pstate_fill(P, sh, lay, k)) {
            P->ci.flags |= VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
            uint64_t t0 = now_ns();
            VkResult r = pc_cgp(&P->ci, &p);
            uint64_t dns = now_ns() - t0;
            if (r != VK_SUCCESS) p = VK_NULL_HANDLE;
            if (r < 0) vka_rp_refused(P->ci.renderPass, r);   // (a refusal, not VK_PIPELINE_COMPILE_REQUIRED)
            pthread_mutex_lock(&g_mu);
            if (p) { g_ngfx++; g_made++; g_frame_made++; g_probe_hit++; g_create_ms += dns / 1e6; } else { g_probe_miss++; g_probe_miss_ns += dns; }
            g_create_ns += dns;
            pthread_mutex_unlock(&g_mu);
        }
        pstate_free(P);
        if (p) {
            pw_note(VKA_PW_GFX, sh, k, (uint32_t)(len - offsetof(gkey_full, k))); pw_explain(VKA_PW_GFX, sh, k, (uint32_t)(len - offsetof(gkey_full, k)), (now_ns() - t_make) / 1e6, 0, " on the frame path");
            pthread_mutex_lock(&g_mu); __atomic_store_n(&g->p, p, __ATOMIC_RELEASE); __atomic_store_n(&g->busy, 0, __ATOMIC_RELEASE); pthread_cond_broadcast(&g_busy_cv); pthread_mutex_unlock(&g_mu);
            if (kept) { atomic_fetch_add(&g_as_kept, 1); atomic_fetch_add(&g_kept_hits, 1); kept_spent(t_kept); }
            *made = 1;
            return g;
        }
        if (!kept) {
            as_queue(g, len, sh, lay, k, t_make); sync_wait(g);
            *made = 1;
            return g;
        }
        int kwms = VKA_ENV("DM_VK_PSO_KEPT_WAIT_MS", 0);
        if (kwms > 0) {   // a real compile for a kept target: waited for up to kwms, then its draws skipped (kw_wait); another still running: the background queue
            if (kw_wait(g, len, sh, lay, k, t_make, kwms) < 0) { as_queue(g, len, sh, lay, k, t_make); atomic_fetch_add(&g_kw_queued, 1); }
            atomic_fetch_add(&g_as_kept, 1); kept_spent(t_kept);
            *made = 1;
            return g;
        }
    }
    int tok = -1;
    if (kept) {
        atomic_fetch_add(&g_as_kept, 1);
        const vka_shader *pre = sh[7] ? sh[7] : sh[0];
        tok = gate_enter(VKPG_REQUIRED, gate_heavy(pre, sh[1]));
        gate_hold(tok, pre ? pre->key : sh[1] ? sh[1]->key : 0);
    }
    gfx_build(g, len, sh, lay, k, prewarm, 0, t_make);
    gate_leave(tok);
    if (t_kept) kept_spent(t_kept);
    *made = 1;
    return g;
}
static void sync_wait(gval *g) {   // g is being made: waited for within the frame's budget
    int left = sync_left();
    if (!left) return;
    uint64_t t0 = now_ns();
    pthread_mutex_lock(&g_mu); int ok = !g->busy || busy_wait_for(g, left); uint64_t dt = now_ns() - t0; g_create_ns += dt; pthread_mutex_unlock(&g_mu);   // (the frame's time: the [longframe] line)
    g_sync_ns += dt; g_sync_n++; if (!ok) g_sync_late++;
    if (!ok && (g_sync_late <= 8 || !(g_sync_late & (g_sync_late - 1))))
        VLOG("new pipelines: the frame waited %d ms for them in all (DM_VK_PSO_SYNC_MS), the rest are made in the background, their draws skipped until then (%llu waits so far, %llu not made in time)",
             (int)(g_sync_ns / 1000000ull), (unsigned long long)g_sync_n, (unsigned long long)g_sync_late);
}
// A new entry g (busy) made and published. async: a frame-path miss made on a background thread (as_main): linked from parts like the frame path, its time not the frame's
static void gfx_build(gval *g, size_t len, vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k, int prewarm, int async, uint64_t t_make) {
    pc_open();
    VkPipeline p = VK_NULL_HANDLE; int linked = 0;
    pstate *P = calloc(1, sizeof *P);
    if (P && pstate_fill(P, sh, lay, k)) {   // (else logged by vka_shader_module)
        if (async && gpl_on() && !P->mesh) {
            uint64_t t1 = now_ns();
            p = gpl_link(P, k);
            if (p) { linked = 1; pthread_mutex_lock(&g_mu); g_ngfx++; g_create_ms += (now_ns() - t1) / 1e6; pthread_mutex_unlock(&g_mu); }
        }
        else if ((!prewarm || pw_link_now()) && !async && gpl_on() && !P->mesh) {   // (a mesh pipeline is made whole: the libraries here are cut for vertex input pipelines)
            // The pipeline cache may already hold the optimized one (made in an earlier run): then it is made at once (a fraction of a millisecond), else linked from parts
            P->ci.flags |= VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
            uint64_t t0 = now_ns();
            int bs = build_begin("graphics pipeline (cache probe)", 0, 0);
            VkResult r = pc_cgp(&P->ci, &p);
            build_end(bs);
            P->ci.flags &= ~VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT;
            if (r < 0) vka_rp_refused(P->ci.renderPass, r);   // (a refusal, not VK_PIPELINE_COMPILE_REQUIRED)
            uint64_t dns = now_ns() - t0;
            if (r == VK_SUCCESS && p) { pthread_mutex_lock(&g_mu); g_ngfx++; g_made++; if (!prewarm) g_frame_made++; g_probe_hit++; g_create_ms += dns / 1e6; if (!prewarm) g_create_ns += dns; pthread_mutex_unlock(&g_mu); }
            else {
                // A miss that took long: the driver compiled before answering COMPILE_REQUIRED (the try then costs a compile and saves nothing)
                pthread_mutex_lock(&g_mu); g_probe_miss++; g_probe_miss_ns += dns; if (!prewarm) g_create_ns += dns; pthread_mutex_unlock(&g_mu);
                p = VK_NULL_HANDLE;
                uint64_t t1 = now_ns();
                p = gpl_link(P, k);
                if (p) { uint64_t d2 = now_ns() - t1; linked = 1; pthread_mutex_lock(&g_mu); g_ngfx++; if (!prewarm) { g_frame_made++; g_create_ns += d2; } g_create_ms += d2 / 1e6; pthread_mutex_unlock(&g_mu); }
                else { uint64_t d2 = now_ns() - t1; pthread_mutex_lock(&g_mu); if (!prewarm) g_create_ns += d2; pthread_mutex_unlock(&g_mu); }   // the refused parts' time is the frame's too
            }
        }
        if (!p && !linked) p = full_pipeline(P, sh, prewarm ? " (prewarm)" : async ? " in the background (asynchronous)" : NULL);
    }
    pstate_free(P);
    if (!prewarm) { int kind; vka_shader *s5[5]; pw_slots(sh, s5, &kind); pw_note(kind, s5, k, (uint32_t)(len - offsetof(gkey_full, k)));
                    pw_explain(kind, s5, k, (uint32_t)(len - offsetof(gkey_full, k)), (now_ns() - t_make) / 1e6, linked, async ? " in the background" : " on the frame path"); }
    pthread_mutex_lock(&g_mu);
    __atomic_store_n(&g->linked, (uint8_t)linked, __ATOMIC_RELEASE); __atomic_store_n(&g->p, p, __ATOMIC_RELEASE); __atomic_store_n(&g->busy, 0, __ATOMIC_RELEASE);
    pthread_cond_broadcast(&g_busy_cv);
    pthread_mutex_unlock(&g_mu);
    if (linked) opt_queue(g, sh, lay, k);
}
_Thread_local int vka_pso_wait;   // set by the pipeline calls of a draw or dispatch: the NULL they return is a pipeline still being made on the asynchronous threads (not a refusal), vka.h
static inline VkPipeline gval_use(gval *g) {
    vka_pso_wait = 0;
    if (!g) return VK_NULL_HANDLE;
    if (g->pwh && !__atomic_load_n(&g->used, __ATOMIC_RELAXED) && !__atomic_exchange_n(&g->used, 1, __ATOMIC_RELAXED)) pw_mark_used(g->pwh);   // (its first draw: the record used this run)
    if (__atomic_load_n(&g->linked, __ATOMIC_ACQUIRE)) atomic_fetch_add_explicit(&g_hy_draws, 1, memory_order_relaxed);
    VkPipeline p = __atomic_load_n(&g->p, __ATOMIC_ACQUIRE);
    if (!p && __atomic_load_n(&g->busy, __ATOMIC_ACQUIRE)) { atomic_fetch_add_explicit(&g_as_skips, 1, memory_order_relaxed); vka_pso_wait = 1; }
    return p;
}
VkPipeline vka_gfx_pipeline(vka_shader *const sh[VKA_NSTAGE], const vka_layout *lay, const vka_gkey *k) {
    static gkey_full fk, last; static gval *last_g;
    prep_wait();   // (the boot hold: one atomic load when it is not running)
    // With vertex input dynamic state the key's static vertex input (va, vb: two thirds of it) stays zero: only what comes before it is hashed and compared with the
    // previous draw's key (draws in a row often share their pipeline). The entry's pipeline is read at each draw: the optimized one replaces a linked one in place
    size_t len = k->vin_static ? sizeof fk : offsetof(gkey_full, k.va);
    memset(&fk, 0, len);   // (the rest stays zero: vin_static is the device's, the same for every key)
    memcpy(fk.sh, sh, sizeof fk.sh); fk.layout = lay->layout; memcpy(&fk.k, k, len - offsetof(gkey_full, k));
    if (last_g && !memcmp(&fk, &last, len) &&
        (vka_pso_redrawn || !__atomic_load_n(&last_g->busy, __ATOMIC_ACQUIRE))) return gval_use(last_g);
    int made;
    gval *g = gfx_obtain(&fk, fnv(&fk, len, 1469598103934665603ull), len, sh, lay, k, 0, &made);
    memcpy(&last, &fk, len); last_g = g;
    return gval_use(g);
}

// ---------- Compute pipelines ----------
typedef struct { vka_shader *cs; VkPipelineLayout layout; uint64_t umask, smask; } ckey;   // masks: storage images retyped for integer textures (vka_shader_img_module)
static kmap g_cs = {.klen = sizeof(ckey)};
// DM_VK_CS_ASYNC (live; default 1, effective only with DM_VK_PSO_ASYNC threads; 0 = the frame waits): a compute pipeline a dispatch needs and the map lacks is made on the
// asynchronous threads (as_main, the graphics misses' queue and its order: least predicted cost first, a .heavy shader last, DM_VK_PSO_ORDER), its dispatches skipped until
// it is there, as the graphics misses' draws are (unless it is made within DM_VK_CS_WAIT_MS, csw_wait below). With pipelineCreationCacheControl the frame path first asks the pipeline cache alone (FAIL_ON_PIPELINE_COMPILE_REQUIRED):
// a pipeline an earlier run made costs no skip. Until 2026-11-15 compute pipelines were always made on the frame path: Ocarina of Time's effect shaders (3,587 compute
// programs in cs_effect.bin, too many to prewarm them all) took 3.5-4.4 s each on Qualcomm's driver the first time an effect appeared (9e52219432f52a98, the Deku Seed
// shot: a 3.7 s frame mid-play). A skipped dispatch leaves its outputs as they were: a particle effect is missing or frozen for those frames; work the game keeps (a
// buffer written once, indirect arguments) stays stale until dispatched again. Pipelines with retyped images (umask / smask, vka_draw.c cs_pipe) go the same way: their
// dispatches are skipped until they are made, never run with the base pipeline (which would read the integer texels as floats). Until 2026-11-18 they were made on the
// frame path, and the base pipeline that prewarm or this queue had made was never dispatched: Pokémon Pokopia's particle and light compute shaders (6bef3d23a8ddeafd,
// af8f64d9f5542ef2 and others, 1-2.5 s each on Turnip) froze the game for about 5 s twice in its first minutes, every run (their records now carry the masks: pw_note_cs)
static int cs_async_on(void) { return VKA_ENV("DM_VK_CS_ASYNC", 1) && as_threads() > 0; }
static void cs_queue(gval *g, vka_shader *cs, const vka_layout *lay, uint64_t umask, uint64_t smask) {
    as_job *j = calloc(1, sizeof *j);
    if (!j) { cs_build(g, cs, lay, umask, smask, 0, 0); return; }
    j->g = g; j->sh[5] = cs; j->lay = *lay; j->t0 = now_ns(); j->cost = as_cost(j->sh); j->cs = 1; j->umask = umask; j->smask = smask;
    int d = atomic_fetch_add(&g_as_depth, 1) + 1, m = atomic_load(&g_as_depth_max);
    while (d > m && !atomic_compare_exchange_weak(&g_as_depth_max, &m, d)) {}
    atomic_fetch_add(&g_as_queued, 1);
    pthread_mutex_lock(&g_as_mu); *g_as_tail = j; g_as_tail = &j->next; pthread_cond_signal(&g_as_cv); pthread_mutex_unlock(&g_as_mu);
}
// DM_VK_CS_WAIT_MS (live; default 150; 0 = no wait: the dispatch is skipped at once, as before 2026-11-19): with DM_VK_CS_ASYNC, a dispatch whose compute
// pipeline neither the map nor the pipeline cache has waits up to this long for it before it is skipped. A skipped dispatch is lost for good when the game keeps what it
// wrote: Fire Emblem Fortune's Weave does compute work once as a scene loads, and on a cold start (no pipeline cache) the first dialogue scene's sky stayed black, with the
// far hills and trees, until a restart with the cache warm (Thor, Turnip, 2026-11-18; DM_VK_CS_ASYNC=0 drew it right in the same cold start). The compiles there took
// 50-70 ms, while the slow ones the queue is for take seconds (Ocarina of Time's effects 3.5-4.4 s on Qualcomm's driver, Pokopia's 1-2.5 s on Turnip): those still cost
// the frame no more than the wait, then their dispatches are skipped until made, as before. The compile starts at once on a thread of its own, outside the queue and the gate
// (a queued job could wait behind a graphics compile of seconds on Turnip's one slot): the same one-beside-the-background compiles that compute misses on the frame path
// were before 2026-11-15. One at a time: while one runs past its wait, a further miss goes to the queue and its dispatches are skipped
// late: set under g_mu by a waiter that gave up while g was still busy (the thread then frees the slot); refs: the waiter's and the thread's
typedef struct { gval *g; vka_shader *cs; vka_layout lay; uint64_t umask, smask; int late; _Atomic int refs; } csw_job;
static void csw_put(csw_job *j) { if (atomic_fetch_sub(&j->refs, 1) == 1) free(j); }
static void *csw_main(void *a) {
    csw_job *j = a;
    pthread_setname_np(pthread_self(), "vk-cswait"); vka_fp_host("vk-cswait"); vka_compiler_place(0);
    cs_build(j->g, j->cs, &j->lay, j->umask, j->smask, 0, 1);   // (async: its time is not the frame's; the wait counts it, csw_wait)
    // The slot is freed by whoever learns last that the compile is over: a waiter that saw g made frees it at once, so its next miss can start a compile (until
    // 2026-11-19's phone run this thread freed it after publishing g, and a miss right after an in-time compile found the slot taken and was skipped); a waiter that gave
    // up (late, set under g_mu before this publish could take it) leaves it to this thread
    pthread_mutex_lock(&g_mu); int late = j->late; pthread_mutex_unlock(&g_mu);
    if (late) atomic_store(&g_csw_busy, 0);
    csw_put(j);
    return NULL;
}
// The compile of g (busy, just put in the map) on its own thread, and the wait of up to ms for it: 1 made (or refused) in time, 0 still being made (the dispatch is
// skipped), -1 not started (another waited compile still runs, or no thread): the caller queues it
static int csw_wait(gval *g, vka_shader *cs, const vka_layout *lay, uint64_t umask, uint64_t smask, int ms) {
    int z = 0;
    if (!atomic_compare_exchange_strong(&g_csw_busy, &z, 1)) return -1;
    csw_job *j = malloc(sizeof *j);
    if (!j) { atomic_store(&g_csw_busy, 0); return -1; }
    *j = (csw_job){g, cs, *lay, umask, smask, 0, 2};
    uint64_t t0 = now_ns();
    pthread_t th;
    if (vka_compiler_thread(&th, csw_main, j)) { free(j); atomic_store(&g_csw_busy, 0); return -1; }
    pthread_detach(th);
    struct timespec dl; clock_gettime(CLOCK_REALTIME, &dl);
    uint64_t ns = (uint64_t)dl.tv_nsec + (uint64_t)ms * 1000000ull;
    dl.tv_sec += (time_t)(ns / 1000000000ull); dl.tv_nsec = (long)(ns % 1000000000ull);
    pthread_mutex_lock(&g_mu);
    while (__atomic_load_n(&g->busy, __ATOMIC_ACQUIRE)) if (pthread_cond_timedwait(&g_busy_cv, &g_mu, &dl)) break;
    int done = !__atomic_load_n(&g->busy, __ATOMIC_ACQUIRE);
    if (!done) j->late = 1;   // (under g_mu: the thread reads it after it publishes g)
    uint64_t dt = now_ns() - t0;
    g_create_ns += dt;   // (the frame's time: the [longframe] line's pipelines)
    pthread_mutex_unlock(&g_mu);
    if (done) atomic_store(&g_csw_busy, 0);
    csw_put(j);
    atomic_fetch_add(&g_csw_n, 1); atomic_fetch_add(&g_csw_ns, dt);
    if (done) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16) VLOG("compute pipeline %016llx made in %.0f ms while its dispatch waited (DM_VK_CS_WAIT_MS)", (unsigned long long)cs->key, dt / 1e6); }
    else {
        atomic_fetch_add(&g_csw_late, 1);
        static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16) VLOG("compute pipeline %016llx not made in %d ms (DM_VK_CS_WAIT_MS): its dispatches are skipped until it is", (unsigned long long)cs->key, ms);
    }
    return done;
}
static VkPipeline cs_obtain_(vka_shader *cs, const vka_layout *lay, int prewarm, int *made, uint64_t umask, uint64_t smask, int frame, VkShaderModule csm, const ckey *kp, uint64_t h);
// Every dispatch asks here. A made pipeline is answered from the map before any module is asked for (each dispatch fetched its module first until build 613, which
// with DM_VK_MOD_RELEASE would make it again after each give-back); a miss holds the shader (vka_shader_pin) while its module is fetched and the cache-only try runs.
// The build itself (cs_build, maybe on another thread) takes the module again under a hold of its own
static VkPipeline cs_obtain(vka_shader *cs, const vka_layout *lay, int prewarm, int *made, uint64_t umask, uint64_t smask, int frame) {
    *made = 0; vka_pso_wait = 0;
    if (VKA_ENV("DM_VK_SKIP_NDVE", 1) && vka_is_ndve_key(cs->key)) return VK_NULL_HANDLE;
    ckey k; memset(&k, 0, sizeof k); k.cs = cs; k.layout = lay->layout; k.umask = umask; k.smask = smask;
    uint64_t h = fnv(&k, sizeof k, 1469598103934665603ull);
    pthread_mutex_lock(&g_mu);
    { gval *g0 = km_get(&g_cs, &k, h); if (g0 && !g0->busy) { VkPipeline p = g0->p; pthread_mutex_unlock(&g_mu); return p; } }
    pthread_mutex_unlock(&g_mu);
    vka_shader *one[1] = {cs}; vka_shader_pin(one, 1);
    VkShaderModule csm = umask | smask ? vka_shader_img_module(cs, umask, smask) : vka_shader_cs_module(cs);
    VkPipeline p = VK_NULL_HANDLE;
    if (csm) { vka_pstats_mod(csm, cs->key); p = cs_obtain_(cs, lay, prewarm, made, umask, smask, frame, csm, &k, h); }   // (DM_VK_PSO_STATS_KEYS)
    // (no csm: a retyped module that cannot be made: the caller takes the base pipeline)
    vka_shader_unpin(one, 1);
    return p;
}
static VkPipeline cs_obtain_(vka_shader *cs, const vka_layout *lay, int prewarm, int *made, uint64_t umask, uint64_t smask, int frame, VkShaderModule csm, const ckey *kp, uint64_t h) {
    ckey k = *kp;
    int async = frame && !prewarm && cs_async_on();
    pthread_mutex_lock(&g_mu);
    gval *g = km_get(&g_cs, &k, h);
    if (g) {
        if (g->busy && (prewarm || async)) {   // (a frame dispatch: skipped while another thread makes it)
            pthread_mutex_unlock(&g_mu);
            if (async) { atomic_fetch_add_explicit(&g_as_skips, 1, memory_order_relaxed); vka_pso_wait = 1; }
            return VK_NULL_HANDLE;
        }
        if (g->busy) busy_wait(g);
        VkPipeline p = g->p; pthread_mutex_unlock(&g_mu); return p;
    }
    g = calloc(1, sizeof *g); g->busy = 1; g->pw = (uint8_t)(prewarm != 0); g->tid = prewarm ? gettid() : 0; km_put(&g_cs, &k, h, g);
    pthread_mutex_unlock(&g_mu);
    *made = 1;
    if (async) {
        pc_open();
        uint32_t smax = V.props.limits.maxComputeSharedMemorySize;
        if (V.cache_ctl && !(smax && cs->e->shared > smax)) {   // the cache-only try (one over the shared memory limit: cs_build says why it is not made)
            uint32_t pin = (cs->e->flags & DMSH_VK_F_SUBGROUP) ? vka_shader_sg_pin(DMSH_VK_STAGE_CS) : 0;
            VkPipelineShaderStageRequiredSubgroupSizeCreateInfo rsg = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO, .requiredSubgroupSize = pin};
            int spill = 0; for (unsigned i = 0; i < cs->e->bind_count; i++) if (cs->b[i].kind == DMSH_VK_KIND_SHARED_SPILL) spill = 1;
            VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .flags = (spill ? VK_PIPELINE_CREATE_DISPATCH_BASE_BIT : 0) | VK_PIPELINE_CREATE_FAIL_ON_PIPELINE_COMPILE_REQUIRED_BIT,
                .layout = lay->layout, .stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .pNext = pin ? &rsg : NULL, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = csm, .pName = "main"}};
            VkPipeline p = VK_NULL_HANDLE; uint64_t t0 = now_ns();
            VkResult r = pc_ccp(&ci, &p);
            uint64_t dns = now_ns() - t0;
            if (r != VK_SUCCESS) p = VK_NULL_HANDLE;
            pthread_mutex_lock(&g_mu);
            g_create_ns += dns;
            if (p) { g_ncs++; g_made++; g_frame_made++; g_probe_hit++; g_create_ms += dns / 1e6; g->p = p; g->busy = 0; pthread_cond_broadcast(&g_busy_cv); }
            else { g_probe_miss++; g_probe_miss_ns += dns; }
            pthread_mutex_unlock(&g_mu);
            if (p) { pw_note_cs(cs, umask, smask); return p; }
        }
        int wms = VKA_ENV("DM_VK_CS_WAIT_MS", 150);
        int w = wms > 0 ? csw_wait(g, cs, lay, umask, smask, wms) : -1;
        if (w > 0) return __atomic_load_n(&g->p, __ATOMIC_ACQUIRE);   // (made in time; NULL: refused, cs_build logged it)
        if (w == 0) { atomic_fetch_add_explicit(&g_as_skips, 1, memory_order_relaxed); vka_pso_wait = 1; return VK_NULL_HANDLE; }   // still being made on its thread
        cs_queue(g, cs, lay, umask, smask);
        atomic_fetch_add_explicit(&g_as_skips, 1, memory_order_relaxed); vka_pso_wait = 1;
        return VK_NULL_HANDLE;
    }
    cs_build(g, cs, lay, umask, smask, prewarm, 0);
    return __atomic_load_n(&g->p, __ATOMIC_ACQUIRE);
}
// A new compute entry g (busy) made and published. async: a frame-path miss made on an asynchronous thread (cs_queue), its time not the frame's
static void cs_build(gval *g, vka_shader *cs, const vka_layout *lay, uint64_t umask, uint64_t smask, int prewarm, int async) {
    pc_open();
    uint64_t t0 = now_ns();
    vka_shader *one[1] = {cs}; vka_shader_pin(one, 1);   // (the module only while the pipeline is made: DM_VK_MOD_RELEASE)
    VkShaderModule csm = umask | smask ? vka_shader_img_module(cs, umask, smask) : vka_shader_cs_module(cs);
    uint32_t pin = (cs->e->flags & DMSH_VK_F_SUBGROUP) ? vka_shader_sg_pin(DMSH_VK_STAGE_CS) : 0;
    VkPipelineShaderStageRequiredSubgroupSizeCreateInfo rsg = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_REQUIRED_SUBGROUP_SIZE_CREATE_INFO, .requiredSubgroupSize = pin};
    int spill = 0;   // shared memory in the spill buffer (vka_draw.c spill_dispatch): dispatched in parts with a base workgroup
    for (unsigned i = 0; i < cs->e->bind_count; i++) if (cs->b[i].kind == DMSH_VK_KIND_SHARED_SPILL) spill = 1;
    VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO, .flags = spill ? VK_PIPELINE_CREATE_DISPATCH_BASE_BIT : 0, .layout = lay->layout,
        .stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, .pNext = pin ? &rsg : NULL, .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = csm, .pName = "main"}};
    VkPipeline p = VK_NULL_HANDLE; VkResult r; int over = 0;
    // Shared memory past the device's limit is invalid usage (the driver may refuse, crash or run it with less). The translator keeps a program's shared memory past
    // DMSH_VK_SHARED_MAX in a storage buffer (DMSH_VK_KIND_SHARED_SPILL), and e->shared is then what stays in workgroup memory; a program still over this device's
    // limit (a library built before the spill, or a device under DMSH_VK_SHARED_MAX) is not made and its dispatches are skipped. docs/reference/shaders.md "Compute
    // programs over the device's shared memory". DM_VK_CS_SHARED_OVER=1 makes them anyway (an A/B: what the driver does with them)
    uint32_t smax = V.props.limits.maxComputeSharedMemorySize;
    if (smax && cs->e->shared > smax && !VKA_ENV("DM_VK_CS_SHARED_OVER", 0)) {
        r = VK_ERROR_FEATURE_NOT_PRESENT; over = 1;
        static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16) VRED("compute program %016llx takes %u bytes of shared memory, the device at most %u: not made, its dispatches are skipped (the first 16 are logged; the count is in the pipeline line)", (unsigned long long)cs->key, cs->e->shared, smax);
    } else if (!csm) { r = VK_ERROR_INITIALIZATION_FAILED; }
    else { int bs = build_begin("compute pipeline", cs->key, 0); r = pc_ccp(&ci, &p); build_end(bs); }
    vka_shader_unpin(one, 1);
    pthread_mutex_lock(&g_mu);
    if (over) { p = VK_NULL_HANDLE; g_ncs_over++; } else if (r) { p = VK_NULL_HANDLE; g_nfail++; } else { g_ncs++; g_made++; if (!prewarm && !async) g_frame_made++; }
    { uint64_t dns = now_ns() - t0; g_create_ms += dns / 1e6; if (!prewarm && !async) g_create_ns += dns; }
    __atomic_store_n(&g->p, p, __ATOMIC_RELEASE); __atomic_store_n(&g->busy, 0, __ATOMIC_RELEASE); pthread_cond_broadcast(&g_busy_cv);
    pthread_mutex_unlock(&g_mu);
    if (r && !over) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16) VRED("compute pipeline %016llx: %d; its dispatches are skipped", (unsigned long long)cs->key, r); }
    { double ms_ = (now_ns() - t0) / 1e6; static _Atomic int n; if (!r && ms_ > 50 && !tl_pc && atomic_fetch_add(&n, 1) < 200) VLOG("compute pipeline %016llx took %.0f ms%s", (unsigned long long)cs->key, ms_, prewarm ? " (prewarm)" : async ? " in the background (asynchronous)" : "");
      // (noted before the save, so the save that follows a long one has its key: until 2026-11-15 the save came first and the key waited for the next one)
      if (!prewarm && !over) pw_note_cs(cs, umask, smask);   // (one not made stays out of the prewarm list)
      if (!prewarm && !r && ms_ > 1000) vka_pso_save(2); }
}
VkPipeline vka_cs_pipeline(vka_shader *cs, const vka_layout *lay) { int made; prep_wait(); return cs_obtain(cs, lay, 0, &made, 0, 0, 0); }
VkPipeline vka_cs_pipeline_frame(vka_shader *cs, const vka_layout *lay) { int made; prep_wait(); return cs_obtain(cs, lay, 0, &made, 0, 0, 1); }
VkPipeline vka_cs_pipeline_img(vka_shader *cs, const vka_layout *lay, uint64_t umask, uint64_t smask, int may_skip) { int made; prep_wait(); return cs_obtain(cs, lay, 0, &made, umask, smask, may_skip); }
#endif
