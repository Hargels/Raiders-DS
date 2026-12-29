// NVN textures as Vulkan images, and the texture / sampler pools as update-after-bind descriptor arrays.
// An image lives in its own device memory, not over the pool: Vulkan's optimal tiling is not the Tegra block-linear layout. A texture the CPU filled (packaged data, WriteTexels,
// a CPU write the dirty tracker saw: mtl_tex_cpu_written) is deswizzled from its pool storage (nvn_tex.c layout, tex/nvn_deswizzle.c) into scratch memory and copied in;
// every other texture starts cleared to zero and is GPU content from then on (render targets, copy destinations), as nvn_mtl.m's private textures are.
// Images are found by the texture's serial (the game copies texture objects by value). A texture over the same storage and shape as a live one shares its image, so a clear through
// one object and a present through another meet. Every image stays in VK_IMAGE_LAYOUT_GENERAL after its first use: no layout tracking until the draw path needs it
#if defined(__ANDROID__)
#include "vka_memclass.h"
#include "vka.h"
#include "vka_cubeview.h"
#include "vka_poolslot.h"
#include "vka_dsplanes.h"
#include "../nvn/nvn_mtl.h"
#include "../tex/nvn_deswizzle.h"
#include "../nvn/dmsh_abi_vk.h"
#include "../nvn/nvn_dirty.h"
#include <errno.h>
#include <fcntl.h>
#include <malloc.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "vka_zshare.h"
#include "vka_gml.h"
#include "vka_texlimit.h"
#include "vka_texseen.h"
#include "vka_lowram.h"
#include "vka_spvpatch.h"
#include "vka_texown.h"
#include "vka_wbfollow.h"
#include "vka_texaudit.h"
#include "vka_block_linear_spv.h"   // the block-linear write-back shader (tiled_wb_record)
#include "../nvn/nvn_tex.h"

__attribute__((weak)) int dm_codec_is_video_mem(const void *mem, uint64_t size, uint32_t *stride) { (void)mem; (void)size; (void)stride; return 0; }
__attribute__((weak)) uint64_t dm_codec_video_gen(const void *mem) { (void)mem; return 0; }
__attribute__((weak)) uint64_t dm_codec_video_epoch(void) { return 1; }    // (no codec: no video pool, ever)
__attribute__((weak)) uint64_t dm_codec_video_writes(void) { return 0; }
__attribute__((weak)) int dm_movie_playing(void) { return 0; }
uint64_t vka_frame(void);

// ---------- Formats ----------
typedef struct { VkFormat vk; uint8_t kind, srgb; } fmt_ent;
static fmt_ent fmt_ent_of(int f) {
#define C(v) (fmt_ent){VK_FORMAT_##v, 0, 0}
#define U(v) (fmt_ent){VK_FORMAT_##v, 1, 0}
#define S(v) (fmt_ent){VK_FORMAT_##v, 2, 0}
#define SRGB(v) (fmt_ent){VK_FORMAT_##v, 0, 1}
    if (f >= 0x79 && f <= 0x86) return (fmt_ent){(VkFormat)(VK_FORMAT_ASTC_4x4_UNORM_BLOCK + 2 * (f - 0x79)), 0, 0};   // the 14 ASTC block sizes are in the same order in both enums
    if (f >= 0x87 && f <= 0x94) return (fmt_ent){(VkFormat)(VK_FORMAT_ASTC_4x4_UNORM_BLOCK + 2 * (f - 0x87)), 0, 1};
    switch (f) {
    case 0x01: case 0x51: case 0x52: return f == 0x01 ? C(R8_UNORM) : f == 0x51 ? U(R8_UINT) : S(R8_SINT);
    case 0x02: return C(R8_SNORM); case 0x03: return U(R8_UINT); case 0x04: return S(R8_SINT);
    case 0x05: return C(R16_SFLOAT); case 0x06: return C(R16_UNORM); case 0x07: return C(R16_SNORM); case 0x08: case 0x53: return U(R16_UINT); case 0x09: case 0x54: return S(R16_SINT);
    case 0x0A: return C(R32_SFLOAT); case 0x0B: case 0x55: return U(R32_UINT); case 0x0C: case 0x56: return S(R32_SINT);
    case 0x0D: return C(R8G8_UNORM); case 0x0E: return C(R8G8_SNORM); case 0x0F: case 0x57: return U(R8G8_UINT); case 0x10: case 0x58: return S(R8G8_SINT);
    case 0x11: return C(R16G16_SFLOAT); case 0x12: return C(R16G16_UNORM); case 0x13: return C(R16G16_SNORM); case 0x14: case 0x59: return U(R16G16_UINT); case 0x15: case 0x5A: return S(R16G16_SINT);
    case 0x16: return C(R32G32_SFLOAT); case 0x17: case 0x5B: return U(R32G32_UINT); case 0x18: case 0x5C: return S(R32G32_SINT);
    case 0x22: return C(R32G32B32_SFLOAT); case 0x23: case 0x61: return U(R32G32B32_UINT); case 0x24: case 0x62: return S(R32G32B32_SINT);
    case 0x25: case 0x6D: return C(R8G8B8A8_UNORM); case 0x26: case 0x6E: return C(R8G8B8A8_SNORM); case 0x27: case 0x6F: case 0x63: return U(R8G8B8A8_UINT); case 0x28: case 0x70: case 0x64: return S(R8G8B8A8_SINT);
    case 0x29: case 0x71: return C(R16G16B16A16_SFLOAT); case 0x2A: case 0x72: return C(R16G16B16A16_UNORM); case 0x2B: case 0x73: return C(R16G16B16A16_SNORM);
    case 0x2C: case 0x74: case 0x65: return U(R16G16B16A16_UINT); case 0x2D: case 0x75: case 0x66: return S(R16G16B16A16_SINT);
    case 0x2E: case 0x76: return C(R32G32B32A32_SFLOAT); case 0x2F: case 0x77: case 0x67: return U(R32G32B32A32_UINT); case 0x30: case 0x78: case 0x68: return S(R32G32B32A32_SINT);
    case 0x31: return (fmt_ent){VK_FORMAT_S8_UINT, 4, 0};
    case 0x32: return (fmt_ent){VK_FORMAT_D16_UNORM, 3, 0};
    case 0x33: return (fmt_ent){VK_FORMAT_X8_D24_UNORM_PACK32, 3, 0};
    case 0x34: return (fmt_ent){VK_FORMAT_D32_SFLOAT, 3, 0};
    case 0x35: return (fmt_ent){VK_FORMAT_D24_UNORM_S8_UINT, 5, 0};
    case 0x36: return (fmt_ent){VK_FORMAT_D32_SFLOAT_S8_UINT, 5, 0};
    case 0x37: case 0x38: return SRGB(R8G8B8A8_UNORM);
    case 0x39: return C(A4B4G4R4_UNORM_PACK16);   // Maxwell's packed formats start with R in the low bits
    case 0x3A: case 0x3B: return C(A1B5G5R5_UNORM_PACK16);
    case 0x3C: return C(B5G6R5_UNORM_PACK16); case 0x95: return C(R5G6B5_UNORM_PACK16);
    case 0x3D: return C(A2B10G10R10_UNORM_PACK32); case 0x3E: case 0x6B: return U(A2B10G10R10_UINT_PACK32); case 0x69: return C(A2B10G10R10_SNORM_PACK32); case 0x6A: case 0x6C: return S(A2B10G10R10_SINT_PACK32);
    case 0x3F: return C(B10G11R11_UFLOAT_PACK32); case 0x40: return C(E5B9G9R9_UFLOAT_PACK32);
    case 0x41: return C(BC1_RGB_UNORM_BLOCK); case 0x42: return C(BC1_RGBA_UNORM_BLOCK); case 0x43: return C(BC2_UNORM_BLOCK); case 0x44: return C(BC3_UNORM_BLOCK);
    case 0x45: return SRGB(BC1_RGB_UNORM_BLOCK); case 0x46: return SRGB(BC1_RGBA_UNORM_BLOCK); case 0x47: return SRGB(BC2_UNORM_BLOCK); case 0x48: return SRGB(BC3_UNORM_BLOCK);
    case 0x49: return C(BC4_UNORM_BLOCK); case 0x4A: return C(BC4_SNORM_BLOCK); case 0x4B: return C(BC5_UNORM_BLOCK); case 0x4C: return C(BC5_SNORM_BLOCK);
    case 0x4D: return C(BC7_UNORM_BLOCK); case 0x4E: return SRGB(BC7_UNORM_BLOCK); case 0x4F: return C(BC6H_SFLOAT_BLOCK); case 0x50: return C(BC6H_UFLOAT_BLOCK);
    case 0x99: case 0x9A: return C(B8G8R8A8_UNORM); case 0x9B: case 0x9C: return SRGB(B8G8R8A8_UNORM);
    }
#undef C
#undef U
#undef S
#undef SRGB
    return (fmt_ent){VK_FORMAT_UNDEFINED, 0, 0};
}
static VkFormat srgb_twin(VkFormat f) {
    switch (f) {
    case VK_FORMAT_R8G8B8A8_UNORM: return VK_FORMAT_R8G8B8A8_SRGB; case VK_FORMAT_B8G8R8A8_UNORM: return VK_FORMAT_B8G8R8A8_SRGB;
    case VK_FORMAT_BC1_RGB_UNORM_BLOCK: return VK_FORMAT_BC1_RGB_SRGB_BLOCK; case VK_FORMAT_BC1_RGBA_UNORM_BLOCK: return VK_FORMAT_BC1_RGBA_SRGB_BLOCK;
    case VK_FORMAT_BC2_UNORM_BLOCK: return VK_FORMAT_BC2_SRGB_BLOCK; case VK_FORMAT_BC3_UNORM_BLOCK: return VK_FORMAT_BC3_SRGB_BLOCK; case VK_FORMAT_BC7_UNORM_BLOCK: return VK_FORMAT_BC7_SRGB_BLOCK;
    default: return f >= VK_FORMAT_ASTC_4x4_UNORM_BLOCK && f <= VK_FORMAT_ASTC_12x12_SRGB_BLOCK ? (VkFormat)(f + 1) : f;
    }
}
static VkFormat raw_unorm_twin(VkFormat f) {
    switch (f) {
    case VK_FORMAT_R8G8B8A8_SRGB: return VK_FORMAT_R8G8B8A8_UNORM;
    case VK_FORMAT_B8G8R8A8_SRGB: return VK_FORMAT_B8G8R8A8_UNORM;
    case VK_FORMAT_A8B8G8R8_SRGB_PACK32: return VK_FORMAT_A8B8G8R8_UNORM_PACK32;
    default: return f;
    }
}
static VkFormatFeatureFlags feats(VkFormat f) {
    static struct { VkFormat f; VkFormatFeatureFlags ff; } cache[128]; static int n; static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&mu);
    for (int i = 0; i < n; i++) if (cache[i].f == f) { VkFormatFeatureFlags ff = cache[i].ff; pthread_mutex_unlock(&mu); return ff; }
    VkFormatProperties p; vk.vkGetPhysicalDeviceFormatProperties(V.pd, f, &p);
    if (n < 128) cache[n++].f = f, cache[n - 1].ff = p.optimalTilingFeatures;
    pthread_mutex_unlock(&mu);
    return p.optimalTilingFeatures;
}
static int fmt_of_slow(int nf, vka_fmt *o);
// By NVN format, answered once (the draws ask for every target and texture view: ~3% of the replay thread in format lookups and the feature cache's lock)
int vka_fmt_of(int nf, vka_fmt *o) {
    static _Atomic uint8_t st[512]; static vka_fmt memo[512];   // st: 0 unknown, 1 has a format (memo), 2 none
    if (nf >= 0 && nf < 512) {
        int k = atomic_load_explicit(&st[nf], memory_order_acquire);
        if (k == 1) { *o = memo[nf]; return 1; }
        if (k == 2) return 0;
        vka_fmt f; int ok = fmt_of_slow(nf, &f);
        if (ok) { memo[nf] = f; *o = f; }
        atomic_store_explicit(&st[nf], ok ? 1 : 2, memory_order_release);
        return ok;
    }
    return fmt_of_slow(nf, o);
}
static int fmt_of_slow(int nf, vka_fmt *o) {
    fmt_ent e = fmt_ent_of(nf); int bw, bh, bpb = nvn_fmt_bpb(nf, &bw, &bh);
    if (e.vk == VK_FORMAT_D24_UNORM_S8_UINT && !(feats(e.vk) & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) e.vk = VK_FORMAT_D32_SFLOAT_S8_UINT;
    if (e.vk == VK_FORMAT_X8_D24_UNORM_PACK32 && !(feats(e.vk) & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)) e.vk = VK_FORMAT_D32_SFLOAT;
    if (e.vk == VK_FORMAT_UNDEFINED || !bpb || !(feats(e.vk) & (VK_FORMAT_FEATURE_TRANSFER_DST_BIT | VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT))) {
        static uint64_t logged[4]; unsigned b = (unsigned)nf & 255;
        if (!(__atomic_fetch_or(&logged[b >> 6], 1ull << (b & 63), __ATOMIC_RELAXED) >> (b & 63) & 1)) VRED("NVN format %#x has no Vulkan format on this device (VkFormat %d)", nf, e.vk);
        return 0;
    }
    *o = (vka_fmt){e.vk, e.srgb ? srgb_twin(e.vk) : e.vk, e.kind, e.srgb, (uint8_t)bpb, (uint8_t)bw, (uint8_t)bh};
    return 1;
}
static VkImageAspectFlags aspect_of(int kind) { return kind == 3 ? VK_IMAGE_ASPECT_DEPTH_BIT : kind == 4 ? VK_IMAGE_ASPECT_STENCIL_BIT : kind == 5 ? VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT : VK_IMAGE_ASPECT_COLOR_BIT; }
static int compressed(const vka_fmt *f) { return f->bw > 1 || f->bh > 1; }

uint64_t vka_n_bar;   // full barriers recorded (vka_exec.c replay statistics)
// DM_VK_XP_TS=mask (experiment, live): a bottom-of-pipe timestamp (Turnip: a wait for idle) at chosen sites, to find which one the Turnip LRZ hang needs
// (docs/reference/rendering.md "Turnip hangs in the first 3D frame of a cold run"): 1 after a pass end's barrier, 2 at an upload batch's end, 4 before a depth pass begins,
// 8 after every other full barrier
void vka_xp_ts(VkCommandBuffer cb, int site) {
    static PFN_vkCmdWriteTimestamp wr; static PFN_vkCmdResetQueryPool rs; static VkQueryPool qp; static int ok = -1; static _Atomic uint32_t qi;
    if (!(VKA_ENV("DM_VK_XP_TS", 0) & site) || !cb) return;
    if (ok < 0) {
        ok = 0; wr = (PFN_vkCmdWriteTimestamp)vk.vkGetDeviceProcAddr(V.dev, "vkCmdWriteTimestamp"); rs = (PFN_vkCmdResetQueryPool)vk.vkGetDeviceProcAddr(V.dev, "vkCmdResetQueryPool");
        PFN_vkCreateQueryPool cr = (PFN_vkCreateQueryPool)vk.vkGetDeviceProcAddr(V.dev, "vkCreateQueryPool");
        VkQueryPoolCreateInfo ci = {VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO, .queryType = VK_QUERY_TYPE_TIMESTAMP, .queryCount = 4096};
        if (wr && rs && cr && !cr(V.dev, &ci, NULL, &qp)) ok = 1; else VRED("DM_VK_XP_TS: no timestamp query pool");
    }
    if (!ok) return;
    uint32_t q = atomic_fetch_add(&qi, 1) % 4096;
    if (cb == vka_rp_cb()) vka_enc_sync();
    rs(cb, qp, q, 1); wr(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, qp, q);
}
void vka_barrier_at(VkCommandBuffer cb, const char *file, int line) {
    vka_n_bar++;
    { extern uint64_t vka_disp_cleared; VkCommandBuffer p = cb; if (cb && atomic_compare_exchange_strong(&vka_disp_pend, &p, VK_NULL_HANDLE)) vka_disp_cleared++; }   // this barrier also orders the dispatches before it (vka_disp_settle)
    VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT};
    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    if (vka_gp_active) vka_gp_mark(cb, file, line);
    vka_xp_ts(cb, 8);
}
void vka_img_barrier(VkCommandBuffer cb, VkImage img, VkImageAspectFlags aspect, VkImageLayout from, VkImageLayout to) {
    VkImageMemoryBarrier b = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT,
        .oldLayout = from, .newLayout = to, .srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED, .image = img,
        .subresourceRange = {aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS}};
    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0, NULL, 1, &b);
}

// ---------- Images by serial ----------
typedef struct view_ent { struct view_ent *next; VkImageView v; VkFormat f; VkImageViewType t; VkImageAspectFlags asp; uint32_t l0, nl, a0, na; VkComponentMapping swz; } view_ent;
#define VKA_SMAP_IM vka_img
#include "vka_smap.h"
static vksm g_smap;   // (under g_tmu) texture serial -> image; the entry's im NULL = a texture that has no image (format refused)
static vka_img **g_live; static int g_nlive, g_livecap; static uint64_t g_live_gen;   // g_live_gen: raised when an image joins or leaves g_live (vka_tex_prepare's sorted list)
// Live images (2026-11-10): the list (g_live), each image's place in it and chains by storage address (vka_livemap.h). A new texture looked for an image of its storage and
// shape (vka_tex_get, same_shape) and for a GPU-written image over its storage (gpu_image_over) by walking every live image, and an image that went was looked for in the list
// the same way: Mario Kart World's race starts make 750-1,100 textures in one frame beside 2,600 live images, 2-6 million image reads, in frames where the replay thread
// spent 160-217 ms of its own CPU time (phone, Adreno 840 at a heat-capped 2.2 GHz; the walks' share was not measured: the [longframe] line's "new images" says it now)
#define VKA_LIVE_T vka_img
#include "vka_livemap.h"
static vkl_index g_lvx;   // (under g_tmu)
static void live_add(vka_img *im) { if (vkl_add(&g_live, &g_nlive, &g_livecap, &g_lvx, im)) g_live_gen++; }   // caller holds g_tmu
static void live_del(vka_img *im) { if (vkl_del(g_live, &g_nlive, &g_lvx, im)) g_live_gen++; }                // caller holds g_tmu; nothing when im is not live
static vka_img *live_first(const uint8_t *mem, int *k) { return vkl_first(g_live, g_nlive, &g_lvx, mem, k); }   // the live images whose storage starts at mem: the first, then live_next
static vka_img *live_next(const vka_img *im, const uint8_t *mem, int *k) { return vkl_next(g_live, g_nlive, &g_lvx, im, mem, k); }
static vksm g_cpuw;   // (under g_tmu) serials the CPU wrote before their image existed (a set: vksm with no images)
static pthread_mutex_t g_tmu = PTHREAD_MUTEX_INITIALIZER;
static uint64_t g_img_bytes;
static uint64_t g_room_bytes, g_room_frame;   // room for a big render target (DM_VK_ROOM_MB, vka_tex_prune_locked); caller holds g_tmu
// Since start, for the diagnostics (`ctl stats`, the `image cache pressure` line): what the cache made and what it took back. An eviction a scene undoes by asking for the same
// texture again is the cost the whole limit exists to weigh, so both sides are counted
static uint64_t g_img_made_n, g_img_made_b, g_img_evict_n, g_img_evict_b;
static vksoft_set g_soft_hard; static uint64_t g_soft_n, g_soft_bytes, g_soft_made, g_soft_whole;   // (under g_tmu) soft textures ("Soft textures" below): live, the storage bytes left out, made, made whole
static int g_zwant;   // (under g_tmu) img_create_ may make a zero-shared image: vka_tex_get's new image whose content is ST_ZERO ("Zero-shared images" below)

// The images' memory for the stats line: all of it, and the part whose content the GPU wrote (render targets, copy and storage destinations); the rest was filled from the
// texture's storage in guest memory, which stays in its memory pool, so those bytes are held twice
uint64_t vka_tex_mem_nolock(int *n) { if (n) *n = g_nlive; return g_img_bytes + vka_imem_zbytes_nolock(); }   // (zero-shared allocations counted once each)
uint64_t vka_tex_mem(int *n, uint64_t *gpu_written) {
    pthread_mutex_lock(&g_tmu); uint64_t all = g_img_bytes + vka_imem_zbytes(), gw = 0;
    for (int i = 0; i < g_nlive; i++) if (g_live[i]->gpu_owned) gw += g_live[i]->bytes;
    if (n) *n = g_nlive; if (gpu_written) *gpu_written = gw;
    pthread_mutex_unlock(&g_tmu); return all;
}
// The images' bytes by where their content came from, and the part whose memory requirements would let it live on its texture's storage in the pool (the memory type the
// pools use, a size within the storage, the storage's offset aligned as the image needs): what binding images onto pool memory could give back. Only measured: an image over
// its storage would overwrite the guest's block-linear bytes with the driver's layout, so a texture the CPU rewrites in part (streamed mip levels) would re-upload garbage;
// only content no CPU write follows is a candidate (docs/reference/rendering.md "Images filled from pool storage hold texture bytes twice on the Vulkan replay")
void vka_tex_alias_stats(char *b, size_t n) {
    uint64_t by[3][2] = {{0}}, gw = 0; int cnt[3] = {0};
    pthread_mutex_lock(&g_tmu);
    for (int i = 0; i < g_nlive; i++) { const vka_img *im = g_live[i]; if (im->gpu_owned) { gw += im->bytes; continue; }
        int m = im->mode < 3 ? im->mode : 0; by[m][0] += im->bytes; cnt[m]++; if (im->pool_fit) by[m][1] += im->bytes; }
    pthread_mutex_unlock(&g_tmu);
    snprintf(b, n, "images not GPU-written: cleared %.0f MB (%d, %.0f MB would fit their storage), filled once %.0f MB (%d, %.0f MB fit), tracked %.0f MB (%d, %.0f MB fit); GPU-written %.0f MB",
             by[0][0] / 1e6, cnt[0], by[0][1] / 1e6, by[1][0] / 1e6, cnt[1], by[1][1] / 1e6, by[2][0] / 1e6, cnt[2], by[2][1] / 1e6, gw / 1e6);
}
static _Atomic uint32_t g_tgen, *g_tver, *g_sver;   // the recording thread's view memo: see unref_locked
static vksm_epochs g_map_epochs;   // per-serial-bucket epochs for DM_VK_TEX_SCOPED
static _Atomic uint8_t *g_tisbuf;                   // per texture ID: registered as a buffer texture (vka_tex_id_is_buffer)
static smap_ent *map_get(uint64_t s) { return vksm_get(&g_smap, s); }
static void map_put(uint64_t s, vka_img *im) { vksm_put(&g_smap, s, im); }   // (no memory for a new key: the texture has no entry, so its next lookup makes its image again; the old image goes when its refs do)
static void map_del(uint64_t s) {
    if (V.scoped_map) vksm_del_scoped(&g_smap, g_map_epochs, s);
    else if (vksm_del(&g_smap, s)) atomic_fetch_add_explicit(&g_tgen, 1, memory_order_release);
}   // a tombstone (never a valid serial)
static void map_del_im(vka_img *im) { if (im && vksm_del_im(&g_smap, im)) atomic_fetch_add_explicit(&g_tgen, 1, memory_order_release); }
static int cpuw_take(uint64_t s, int add) {   // add: insert; else: remove and say whether it was there
    if (add) { vksm_put(&g_cpuw, s, NULL); return 0; }
    return vksm_del(&g_cpuw, s);
}

static void img_destroy(void *arg) {
    vka_img *im = arg;
    if (im->par) {   // a level child: its views only (the image and its memory are its parent's)
        for (view_ent *v = im->views, *n; v; v = n) { n = v->next; vk.vkDestroyImageView(V.dev, v->v, NULL); free(v); }
        free(im->band_h); free(im->snap); free(im); return; }
    if (im->zold) { img_destroy(im->zold); im->zold = NULL; }   // (the zero-shared image it left: no holder is left either)
    for (view_ent *v = im->views, *n; v; v = n) { n = v->next; vk.vkDestroyImageView(V.dev, v->v, NULL); free(v); }
    if (im->rs) { vks_free(im->rs); vks_va_give(im->va); }   // (its binds dropped or run first)
    if (im->img) vk.vkDestroyImage(V.dev, im->img, NULL);
    vka_imem_free(&im->m);   // after the image: its run or allocation (vka_after: the GPU is done with it)
    free(im->band_h); free(im->snap); free(im);
}
static inline void img_band_clear(vka_img *im) { if (im && im->band_h) { free(im->band_h); im->band_h = NULL; im->nband_h = 0; } }
static inline void im_unhold_locked(vka_img *im) {
    if (!im) return;
    if (im->holds > 0) im->holds--;
    if (!im->holds && im->zold) {
        vka_after(vka_fence_last() + 1, img_destroy, im->zold);
        im->zold = NULL;
    }
}
#define VIEWS(im) (*(view_ent **)&(im)->views)

// The recording thread's memo of texture ID -> view (vka_tex_id_view_rec) and sampler ID -> sampler (vka_samp_id_rec): an entry holds while the ID was not registered
// again (g_tver / g_sver, per ID) and no texture mapping was dropped or image let go since (g_tgen). It saves the table lock and the lookups 3-4 times a texture binding
static vka_img *g_big[64]; static int g_nbig;   // large images (DM_VK_BIGIMG_MB), for the storage overlap check (big_note)
static vka_img *g_lrz_prev;   // the depth image of the last pass that had one (vka_lrz_touch), under g_tmu
// ---------- Zombie images (DM_VK_POOL_SWAP_LATE) ----------
// Ported from Asterwake (Link-248/asterwake, GPL: vka_tex.c, commits 7e0ee4bb, a9b4e681 and 8676f59e), adapted to this cache (2026-12-14). An image a pool slot named, let go
// (its texture finalized, or evicted): the parts on the GPU and those recorded until that slot is written again read it through the slot when they run, and nothing records
// which. With DM_VK_POOL_SWAP_LATE (live, default 1) it is destroyed ZOMB_FRAMES frames later, or once the slot write that waits for a new image's first content is done
// (slot_late_locked, zomb_poll_locked), not after its own last fence; it is out of the maps and the live list at once, so nothing uploads to it or shares it meanwhile.
// On NVN a finalized texture's descriptor in the pool still reads its storage. Caller holds g_tmu; 1 = kept

enum { ZOMB_FRAMES = 3, LATE_FRAMES = 4 };
typedef struct { vka_img *im; uint64_t frame; uint8_t named; } zomb_t;   // named: kept because a slot still names it (zomb_poll_locked)
static zomb_t *g_zomb; static int g_nzomb, g_zombcap; static uint64_t g_zomb_n;
static int zomb_keep_locked(vka_img *im) {
    if (!im->pool_named || !VKA_ENV("DM_VK_POOL_SWAP_LATE", 1)) return 0;
    if (g_nzomb == g_zombcap) { int n = g_zombcap ? g_zombcap * 2 : 256; zomb_t *a = realloc(g_zomb, (size_t)n * sizeof *a); if (!a) return 0; g_zomb = a; g_zombcap = n; }
    g_zomb[g_nzomb++] = (zomb_t){im, vka_frame(), 0}; g_zomb_n++;
    return 1;
}
// ---------- Parked images (DM_VK_IMG_PARK) ----------
// Ported from Asterwake 1.1.0 (Link-248/asterwake, GPL: its vka_tex.c "Parked images", commits 2b8b7d77 and 8a089c0c), adapted to this cache (2026-12-14). On the Switch a
// texture is its storage: when the game finalizes a texture object and later makes another over the same memory, the new one reads what the GPU last drew there. Here the
// GPU's drawing lives only in the first object's image, so letting the image go with its last texture object lost it: the new object got an image from the storage, which
// never holds GPU draws. Ocarina of Time paints the maps of its far terrain tiles at an area load and lets their texture objects go at once; the floor is drawn later through
// new texture objects over the same storage, and the game does not paint the maps again until the next area load. Made again from the storage, the ground drew stretched
// streaks and flat patches that stayed until Link left the area (the road at Lon Lon Ranch; Asterwake's finding, and this fork's known issue 1).
// With DM_VK_IMG_PARK=<frames> (live, default 0 = off) an image whose last texture object is finalized (mtl_tex_release: the only path that parks, g_park_ok) waits that many
// frames, unmapped but live (refs 0, still on the live list), and a texture object made over the same storage and shape in that time takes it again (vka_tex_get's live walk).
// Only images whose content is still right when taken again: GPU-written ones, and tracked ones (a CPU write since shows by their stamp; the prepare's scan lets such a parked
// one go). Not one uploaded once or cleared and never written, a level child, a parent with children, a held or a video image, or one of a finalized pool. A texture object the
// CPU wrote before its first use, or with a packaged layout, does not take a parked image: its storage is its content. An entry holds while refs is 0: a path that takes a
// reference ends the parking (park_expire), and an eviction or a pool's drop lets it go through unref_locked as before.
// DM_VK_IMG_PARK_DRAWN_ONCE (live, default 1): a parked GPU-written image whose content is nowhere else stays parked until a new image is made over its storage or its pool goes,
// not DM_VK_IMG_PARK frames: one the game read long after drawing it (vktl_park_keep), and one painted in one or two frames and at most 1 MiB, up to DM_VK_IMG_PARK_ONCE_MB
// (live, default 16, 4 with RAM saver Strong) of them (vktl_park_keep_once). Once such a one has been parked DM_VK_IMG_PARK frames its storage is protected, and a CPU write
// there since with data in the storage means the storage is another texture's now: a new texture object then does not take it (park_cpu_wrote)
enum { PARK_N = 256 };   // entries that are not kept (the cap on the ordinary window)
static struct park_ent { vka_img *im; uint64_t frame, stamp; int keep, prot; } *g_park;   // keep: 1 read after drawing (vktl_park_keep), 2 painted once and small (vktl_park_keep_once)
static int g_npark, g_parkcap, g_npark_keep, g_park_ok;
static uint64_t g_park_once_bytes, g_park_n, g_park_revived, g_park_expired, g_park_reused, g_park_dirty;   // (under g_tmu)
// Unset (-1; from 2.0.719, after Banana Native's default): GPU-written images alone, for two frames, which covers a texture object made again at once over the same storage
static int park_auto(void) { return VKA_ENV("DM_VK_IMG_PARK", -1) < 0; }
static int park_frames(void) { int n = VKA_ENV("DM_VK_IMG_PARK", -1); return n < 0 ? 2 : n; }
static int park_once_mb(void) { return vktl_park_once_mb(VKA_ENV("DM_VK_RAM_SAVER", 0), VKA_ENV("DM_VK_IMG_PARK_ONCE_MB", 16)); }
static int park_drawn_once(const vka_img *im) {   // 1 / 2: kept past the window (see above), 0: it goes after DM_VK_IMG_PARK frames
    if (park_auto() || !VKA_ENV("DM_VK_IMG_PARK_DRAWN_ONCE", 1) || !im->gpu_owned || !im->mem) return 0;
    if (vktl_park_keep(im->last_frame, im->wr_frame, VKTL_KEEP_FRAMES)) return 1;
    return vktl_park_keep_once(im->wr_frame, im->wr_run, im->bytes, g_park_once_bytes, (uint64_t)park_once_mb() << 20) ? 2 : 0;
}
// A render target or copy destination (made ST_ZERO) the replay has not drawn yet, used this frame or the last, is parked too (DM_VK_IMG_PARK_FRESH, live, default 1; after
// Peanuts Native 59bead14, GPL, its DM_VK_TEX_LINGER_FRESH): the game thread runs ahead of the replay, and a game that finalizes and initializes again a dynamic-resolution
// target in the frame that draws it (Cult of the Lamb there; Ocarina of Time makes about 50 scene targets a frame at its 797x448 scale) gave the texture made again a new,
// empty image, read before the replay's draws into the old one: one frame of the scene black or stale
static int park_fresh(const vka_img *im) {
    if (im->gpu_owned || im->mode != 0 /* ST_ZERO, below */ || !im->last_frame || !VKA_ENV("DM_VK_IMG_PARK_FRESH", 1)) return 0;
    uint64_t cur = vka_frame(); return cur <= im->last_frame + 1;
}
static int park_add(vka_img *im) {
    int keep = park_drawn_once(im);
    if (!keep && g_npark - g_npark_keep >= PARK_N) return 0;
    if (g_npark == g_parkcap) { int n = g_parkcap ? g_parkcap * 2 : PARK_N; struct park_ent *a = realloc(g_park, (size_t)n * sizeof *a); if (!a) return 0; g_park = a; g_parkcap = n; }
    g_park[g_npark++] = (struct park_ent){.im = im, .frame = vka_frame(), .keep = keep}; g_npark_keep += !!keep; g_park_n++;
    if (keep == 2) g_park_once_bytes += im->bytes;
    return 1;
}
static void park_take(int i) { g_npark_keep -= !!g_park[i].keep; if (g_park[i].keep == 2) g_park_once_bytes -= g_park[i].im->bytes; g_park[i] = g_park[--g_npark]; }   // entry i leaves the list
static int park_del(vka_img *im) { for (int i = 0; i < g_npark; i++) if (g_park[i].im == im) { park_take(i); return 1; } return 0; }
static int mem_any_mapped(const uint8_t *c, const tex_t *t);
uint64_t nvn_pool_live(const void *pool, unsigned *flags, int *sparse);
static int park_cpu_wrote(const vka_img *im, const tex_t *t) {   // a kept parked image whose storage the CPU wrote since it was protected, and that holds data: not taken again
    // Published mip chains were protected from upload: any CPU edit (including a zero-clear before delayed park protection) invalidates the parked copy.
    if (im->wb_fence && im->track && im->span && im->d.flags == NVN_TEXTURE_FLAGS_MINIMAL_LAYOUT && im->levels > 1)
        return im->pool != t->pool || nvn_pool_live(t->pool, NULL, NULL) != im->pgen || nvn_dirty_since_span(im->span, im->mem, im->L.size, im->stamp);
    for (int i = 0; i < g_npark; i++) if (g_park[i].im == im) {
        const struct park_ent *e = &g_park[i];
        return e->keep && e->prot && nvn_dirty_since(im->mem, im->L.size, e->stamp) && mem_any_mapped(t->mem, t);
    }
    return 0;
}
static void unref_locked(vka_img *im);
static int park_drop_locked(vka_img *im) {   // a parked image goes now (expired, its storage reused or written); 0 = not parked
    if (im->refs || !park_del(im)) return 0;
    g_park_expired++; im->refs = 1; unref_locked(im); return 1;
}
// A new image is to be made over the storage of kept parked images: that storage is another texture's now (on the console it would hold the new content), so they go. Called
// before the new image's mode is chosen: a parked GPU-written image over the storage would otherwise make storage_mode refuse the CPU's content there (gpu_image_over)
static void park_reused_locked(const uint8_t *mem, uint64_t size) {
    for (int i = g_npark - 1; i >= 0; i--) {
        vka_img *im = g_park[i].im;
        if (g_park[i].keep && vktl_ranges_overlap((uintptr_t)im->mem, im->L.size, (uintptr_t)mem, size) && park_drop_locked(im)) g_park_reused++;
    }
}
static void park_expire(uint64_t cur) {   // caller holds g_tmu: parked images past DM_VK_IMG_PARK frames (all of them once it is 0) go
    int pf = park_frames();
    for (int i = g_npark - 1; i >= 0; i--) {   // (from the end: park_take swaps the last entry, one already seen, into its slot)
        vka_img *im = g_park[i].im;
        if (im->refs) { park_take(i); g_park_revived++; continue; }   // (taken by another path: no longer parked)
        struct park_ent *e = &g_park[i];
        if (vktl_park_expired(cur, e->frame, pf, e->keep && VKA_ENV("DM_VK_IMG_PARK_DRAWN_ONCE", 1))) { park_drop_locked(im); continue; }
        if (e->keep && !e->prot && vktl_park_expired(cur, e->frame, pf, 0)) { e->stamp = nvn_dirty_now(); nvn_dirty_protect(im->mem, im->L.size); e->prot = 1; }   // (a CPU write from now on shows: park_cpu_wrote)
    }
    static uint64_t logged;
    if (pf && cur >= logged + 1800) {
        logged = cur; uint64_t kb = 0; for (int i = 0; i < g_npark; i++) if (g_park[i].keep) kb += g_park[i].im->bytes;
        VLOG("parked images (DM_VK_IMG_PARK %d frames) up to frame %llu: %d now (%d kept until their storage is reused, %.1f MiB, painted once %.1f of %d MiB), %llu parked, %llu taken again, "
             "%llu let go (%llu for a new image over their storage, %llu written by the CPU)", pf, (unsigned long long)cur, g_npark, g_npark_keep, kb / 1048576.0, g_park_once_bytes / 1048576.0,
             park_once_mb(), (unsigned long long)g_park_n, (unsigned long long)g_park_revived, (unsigned long long)g_park_expired, (unsigned long long)g_park_reused, (unsigned long long)g_park_dirty);
    }
}
static void unref_locked(vka_img *im) {
    if (--im->refs) return;
    atomic_fetch_add_explicit(&g_tgen, 1, memory_order_release);
    park_del(im);   // (parked before and taken by another path whose reference this was: it goes now, or is parked again below; never two entries)
    // A view being recorded (holds) is no reason to drop it (2.0.719; the finding is Banana Native's, bc569a07, GPL): Finalize runs on the game's thread while the replay binds the image,
    // and the GPU's drawing went with the last reference. The texture object made next over the storage read a new image: a surface without its texture for a frame
    if (g_park_ok && (im->gpu_owned || (im->track && !park_auto()) || park_fresh(im)) && !im->par && !im->nkids && !im->is_video && !im->pdead && !im->m.z && !im->mixed && park_frames() && park_add(im)) { map_del_im(im); return; }   // (parked: refs 0, still live)
    if (g_lrz_prev == im) g_lrz_prev = NULL;   // (vka_lrz_touch)
    map_del_im(im);
    if (im->par) {   // a level child: destroyed after its last use, then its reference on the parent let go (the parent's image outlives the child's views' use)
        vka_img *p = im->par; uint64_t f = im->last_fence ? im->last_fence : (vka_fence_last() + 1);
        p->nkids--; if (f > p->last_fence) p->last_fence = f;
        vka_after(f, img_destroy, im);
        unref_locked(p); return; }
    live_del(im);
    for (int i = 0; i < g_nbig; i++) if (g_big[i] == im) { g_big[i] = g_big[--g_nbig]; break; }
    g_img_bytes -= im->bytes;
    if (im->soft) { g_soft_n--; g_soft_bytes -= im->soft_saved; }
    if (zomb_keep_locked(im)) return;   // (a pool slot named it: destroyed a few frames on, zomb_poll_locked)
    // Not before the submission being recorded either (2.0.766), whatever last_fence says: a draw recorded since may have been given one of its views again from a memo. One of
    // the GPU page faults left in 2.0.765 came with a purple flash and no slot of its own to blame. It costs the memory for a frame or two
    uint64_t f = vka_fence_last() + 1; if (f < im->last_fence) f = im->last_fence;
    vka_after(f, img_destroy, im);
}

// Textures of one memory and shape share an image (one storage, many texture objects: a clear through one and a present through another meet), and so do ones of another
// uncompressed colour format of the same texel size whose formats (storage and view) the image's format list takes: they see the image through views in their own format.
// A texture whose format the list lacks gets its own image of its format, and the pair is learned (Learned view formats, below), so the images made from then on, and in
// the next runs from their first use, take it and are shared. Shared without the format, its views fell back to the image's format (vka_view): DKB's R11G11B10 HDR target
// over an RGBA8 texture's memory was drawn and sampled as RGBA8 UNORM, and a colour attachment view in another format than the pipeline's rendering format breaks a valid
// usage rule. The split loses a bit-for-bit reinterpretation between the two formats through the memory in that run, which the format list never allowed anyway; it stays
// for the run without DM_TEMP's file, once the table is full, or under DM_VK_VIEW_LEARN=0. Not compressed textures of another format: a view takes only a format of the image's own compatibility class (BC1 and BC4 blocks have one size, as BC3, BC5, BC7 and ASTC 4x4 blocks have, but no view
// reinterprets one as the other), and view learning takes uncompressed pairs only, so a BC4 texture over a BC1 image's memory was sampled through the BC1 view: garbage.
// Such a texture gets its own image, filled from its own storage; what it loses is GPU content passing between the two through the memory, which compressed textures
// (never render targets) do not have
static int img_lists(const vka_img *a, VkFormat v) {   // the image's format list takes views in v (img_create)
    return vkfl_has(&a->fl, a->f.vk, v);
}
static int vl_learn(VkFormat a, VkFormat b, uint32_t w, uint32_t h);
static pthread_mutex_t g_vlmu;
// The same storage laid out the same way: the image's re-uploads deswizzle the storage with the image's own descriptor (vka_tex_prepare: t.d = im->d, t.L = im->L), so a
// texture of the same size, levels and format but another layout (a packaged layout's block height, a linear stride, the block-linear GOB order) shared it and was shown
// unpacked with the first texture's layout: streaks and stretched texels (build 608; Ocarina of Time on the AYN Thor Max, 2026-12-14: terrain tiles drawn stretched, with a
// hard edge along the tile, riding through Hyrule Field near Lon Lon Ranch, where the game swaps tiles fast). Compared: the computed sizes and each level's block height and
// depth, linearity and stride, and the GOB order (not the raw flags: a render target and a sampled texture object of it differ in flags and share one layout)
static uint64_t g_layout_split;
static int same_layout(const vka_img *a, const tex_t *t) {
    const uint32_t lin = NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET;
    int la = (a->d.flags & lin) != 0, lt = (t->d.flags & lin) != 0;
    if (la != lt || (lt && a->d.stride != t->d.stride) || a->d.gob_order != t->d.gob_order) return 0;
    nvn_texlayout L; nvn_tex_layout(&t->d, &L);
    if (a->L.size != L.size || a->L.layer_size != L.layer_size || a->L.tileH != L.tileH || a->L.tileD != L.tileD) return 0;
    for (unsigned lv = 1; lv < t->d.levels && lv < 16; lv++) {
        unsigned ha, da, ht, dt; nvn_tex_level_tiles(&a->d, lv, &ha, &da); nvn_tex_level_tiles(&t->d, lv, &ht, &dt);
        if (ha != ht || da != dt || nvn_tex_level_offset(&a->d, lv) != nvn_tex_level_offset(&t->d, lv)) return 0;
    }
    return 1;
}
static int same_shape(const vka_img *a, const tex_t *t, const vka_fmt *f, int learn) {   // learn = 0: a diagnostic's question (vka_cap_shared), nothing learned or logged
    if (a->mem != t->mem || a->d.target != t->d.target || a->d.width != t->d.width || a->d.height != t->d.height || a->d.depth != t->d.depth || a->d.levels != t->d.levels || a->d.samples != t->d.samples) return 0;
    if (((a->d.flags | t->d.flags) & NVN_TEXTURE_FLAGS_MINIMAL_LAYOUT)
        && (a->d.flags != t->d.flags || a->d.pkg_layout != t->d.pkg_layout || a->L.size != t->L.size || a->L.tileH != t->L.tileH || a->L.tileD != t->L.tileD)) return 0;
    if (!same_layout(a, t)) {
        if (learn) { uint64_t k = ++g_layout_split; nvn_texlayout tl; nvn_tex_layout(&t->d, &tl);
            if (k <= 8 || !(k & (k - 1))) VLOG("texture serial %llu %ux%u format %#x over image serial %llu's storage, the same size and format but another layout (block height %u / %u, %llu / %llu bytes, "
                                               "layout %#x / %#x): a separate image (%llu so far)", (unsigned long long)t->serial, t->d.width, t->d.height, t->d.format, (unsigned long long)a->serial,
                                               a->L.tileH, tl.tileH, (unsigned long long)a->L.size, (unsigned long long)tl.size, a->d.pkg_layout, t->d.pkg_layout, (unsigned long long)k); }
        return 0;
    }
    if (a->f.vk == f->vk) return 1;
    if (!(a->f.kind <= 2 && f->kind <= 2 && a->f.bpb == f->bpb && !compressed(&a->f) && !compressed(f))) return 0;
    int lv = img_lists(a, f->vk), lw = img_lists(a, f->view);
    if (lv && lw) return 1;
    if (!learn) return 0;
    pthread_mutex_lock(&g_vlmu);   // (under g_tmu: the order vka_view takes them in)
    int learned = (!lv && vl_learn(a->f.vk, f->vk, a->w, a->h)) | (!lw && f->view != f->vk && vl_learn(a->f.vk, f->view, a->w, a->h));
    pthread_mutex_unlock(&g_vlmu);
    static struct { VkFormat a, b; } seen[16]; static int ns; int k = 0;   // (under g_tmu)
    while (k < ns && !(seen[k].a == a->f.vk && seen[k].b == f->vk)) k++;
    if (k == ns && ns < 16) { seen[ns].a = a->f.vk; seen[ns++].b = f->vk;
        VLOG("textures of VkFormat %d and %d over the same memory (%ux%u): separate images, the first's format list cannot take the second%s", a->f.vk, f->vk, a->w, a->h,
             learned ? " (learned: images of the first format and this size made from now on, and in the next runs, take it and are shared)" : ""); }
    return 0;
}

// ---------- Learned view formats ----------
// Textures of one memory and shape share one image (same_shape) when the image's format list takes their formats: content passes between them through it, whatever the
// operation (draws, copies, clears, presents, write-back). Images keep Adreno's compression with a short format list (own format, sRGB twin) instead of a bare
// MUTABLE_FORMAT, and an image cannot take a new format once made, so the formats are learned: a texture of another format over the memory (same_shape), or a view asked
// in a format outside the list (vka_view: a texture view's own format), records the pair (image format, other format, size), and every image made from then on with that
// format and size takes the other format in its list (MUTABLE_FORMAT; that image loses UBWC). The pairs are kept in $DM_TEMP/vk_view_formats.txt, so the next run makes
// the image right from its first use. Meanwhile the texture gets its own image (same_shape), and a view keeps the fallback to the image's own format ([RED]) for the life
// of an image made before the pair was learned (its views are in use; replacing it would mean rebinding every view and descriptor); so it stays in a run without DM_TEMP,
// once the table is full (64 pairs) or with 4 formats learned for that image format and size (VL_PER_IMAGE).
// A pair is taken (learned, or read from the file) only when both formats are uncompressed colour formats (kind 0) of one texel size: a format list may hold only formats
// compatible with the image's, and a bad pair in the file (an older build's, a hand edit) would break that rule on every image of its format in every run. The file is
// written whole (a temporary file renamed over it), so a run that ends while writing leaves the old one. DM_VK_VIEW_LEARN=0: nothing learned or read (views in the image's
// own format, as before)
typedef struct { VkFormat a, b; uint32_t w, h; } vlearn;
enum { NVL = 64 };
static vlearn g_vl[NVL]; static int g_nvl, g_vl_loaded; static char g_vl_path[1024]; static pthread_mutex_t g_vlmu = PTHREAD_MUTEX_INITIALIZER;
enum { VL_PER_IMAGE = VKFL_MAX };   // learned formats one image takes at most (vka_img.fl.x)   // under g_vlmu
static int vl_bytes(VkFormat v) {   // bytes per texel of an uncompressed colour (kind 0..2) format of the textures (an image's own format or its sRGB view format), else 0
    for (int nf = 1; nf < 0x100; nf++) {
        fmt_ent e = fmt_ent_of(nf); int bw = 0, bh = 0, bpb;
        if (e.vk == VK_FORMAT_UNDEFINED || !(e.vk == v || (e.srgb && srgb_twin(e.vk) == v) || raw_unorm_twin(e.vk) == v)) continue;
        return e.kind <= 2 && (bpb = nvn_fmt_bpb(nf, &bw, &bh)) && bw == 1 && bh == 1 ? bpb : 0;
    }
    return 0;
}
static int vl_pair_ok(VkFormat a, VkFormat b) { int n = vl_bytes(a); return n && a != b && n == vl_bytes(b); }
static void vl_save(void) {   // caller holds g_vlmu
    if (!g_vl_path[0]) return;
    char tmp[1100]; snprintf(tmp, sizeof tmp, "%s.%d.tmp", g_vl_path, (int)getpid());
    FILE *f = fopen(tmp, "we"); if (!f) { VRED("learned view formats: cannot write %s (errno %d): the pairs learned now are not kept", tmp, errno); return; }
    for (int i = 0; i < g_nvl; i++) fprintf(f, "%u %u %u %u\n", (unsigned)g_vl[i].a, (unsigned)g_vl[i].b, g_vl[i].w, g_vl[i].h);
    int bad = fflush(f) != 0 || ferror(f); bad |= fclose(f) != 0;
    if (bad || rename(tmp, g_vl_path)) { VRED("learned view formats: cannot write %s (errno %d): the pairs learned now are not kept", g_vl_path, errno); unlink(tmp); }
}
static void vl_load(void) {   // caller holds g_vlmu
    if (g_vl_loaded) return; g_vl_loaded = 1;
    const char *t = getenv("DM_TEMP"); if (!t || !*t) return;
    snprintf(g_vl_path, sizeof g_vl_path, "%s/vk_view_formats.txt", t);
    FILE *f = fopen(g_vl_path, "re"); if (!f) return;
    char ln[128]; int dropped = 0;
    while (g_nvl < NVL && fgets(ln, sizeof ln, f)) {
        unsigned a, b, w, h; char more;
        if (sscanf(ln, "%u %u %u %u %c", &a, &b, &w, &h, &more) != 4 || (!w) != (!h) || !vl_pair_ok((VkFormat)a, (VkFormat)b)) { dropped++; continue; }
        int dup = 0, same = 0;
        for (int i = 0; i < g_nvl; i++) { dup |= g_vl[i].a == (VkFormat)a && g_vl[i].b == (VkFormat)b && g_vl[i].w == w && g_vl[i].h == h; same += g_vl[i].a == (VkFormat)a && g_vl[i].w == w && g_vl[i].h == h; }
        if (dup || same >= VL_PER_IMAGE) { dropped++; continue; }
        g_vl[g_nvl++] = (vlearn){(VkFormat)a, (VkFormat)b, w, h};
    }
    fclose(f);
    if (g_nvl || dropped) VLOG("learned view formats %s: %d pairs (images of those formats and sizes take the second format in their format list)%s", g_vl_path, g_nvl,
                               dropped ? "; dropped lines that are not a pair of uncompressed colour formats of one texel size, duplicates and those past 4 for one format and size (the file is written again without them)" : "");
    if (dropped) vl_save();
}
// img: the texture has image intent (NVN_TEXTURE_FLAGS_IMAGE, or bound to an image slot): it also takes the pairs learned from shader-image views, which are kept for every
// size (w = h = 0 in the table). Those come from a texture view in another format of the same texel size that a compute pass binds as a storage image (Ocarina of Time binds
// its RGBA8, R11G11B10 and RGB9E5 targets as r32ui images for atomics and packed writes), and dynamic resolution gives the target a new size every few frames: a pair keyed
// by the size missed at each one, and the pass read and wrote through the target's own format (or nothing)
static int vl_formats(VkFormat a, uint32_t w, uint32_t h, int img, VkFormat *out, int max) {   // caller holds g_vlmu
    if (!VKA_ENV("DM_VK_VIEW_LEARN", 1)) return 0;
    vl_load(); int n = 0;
    for (int i = 0; i < g_nvl && n < max; i++) if (g_vl[i].a == a && ((g_vl[i].w == w && g_vl[i].h == h) || (img && !g_vl[i].w && !g_vl[i].h))) { int dup = 0; for (int k = 0; k < n; k++) dup |= out[k] == g_vl[i].b; if (!dup) out[n++] = g_vl[i].b; }   // (vl_learn and vl_load keep at most VL_PER_IMAGE a format and size)
    return n;
}
static int vl_learn(VkFormat a, VkFormat b, uint32_t w, uint32_t h) {   // caller holds g_vlmu; 1 = new
    if (!VKA_ENV("DM_VK_VIEW_LEARN", 1) || !vl_pair_ok(a, b)) return 0;
    vl_load();
    int same = 0;
    for (int i = 0; i < g_nvl; i++) { if (g_vl[i].a == a && g_vl[i].b == b && g_vl[i].w == w && g_vl[i].h == h) return 0; same += g_vl[i].a == a && g_vl[i].w == w && g_vl[i].h == h; }
    if (g_nvl == NVL || same >= VL_PER_IMAGE) {
        static int nr; if (nr++ < 4) VRED("learned view formats: VkFormat %d as a view of VkFormat %d (%ux%u) not learned: %s", b, a, w, h, same >= VL_PER_IMAGE ? "that image format and size has 4 already" : "the table is full (64 pairs)");
        return 0;
    }
    g_vl[g_nvl++] = (vlearn){a, b, w, h};
    vl_save();
    return 1;
}

// Learned storage-image intent (DM_VK_IMG_STORAGE_LEARN=1, default 1, live): transient render targets created without
// NVN_TEXTURE_FLAGS_IMAGE that are later bound as shader images (img_storage_upgrade) are remembered by (VkFormat, w, h)
// so future targets of that exact shape get VK_IMAGE_USAGE_STORAGE_BIT and learned shader-image view formats at creation,
// avoiding per-frame image remake + vkCmdCopyImage + full barrier + g_tgen view-memo invalidation. Guarded by g_vlmu.
typedef struct { VkFormat fmt; uint32_t w, h; } stlearn;
enum { NSTL = 32 };
static stlearn g_stl[NSTL]; static int g_nstl;
static int stl_has(VkFormat fmt, uint32_t w, uint32_t h) {
    if (!VKA_ENV("DM_VK_IMG_STORAGE_LEARN", 1)) return 0;
    for (int i = 0; i < g_nstl; i++) if (g_stl[i].fmt == fmt && g_stl[i].w == w && g_stl[i].h == h) return 1;
    // DM_VK_IMG_STORAGE_LEARN_ASPECT (live, default 1, 2.0.690): a learned shape covers the same format at the same aspect ratio (within 2 %), any size. Dynamic resolution
    // makes the same targets at new sizes (Ocarina of Time: 1280x720, 960x540, 797x448, 240x135, 200x112), and each new size was remade with storage use at its first bind, in
    // the frame of an area change (content copied, texture IDs rewritten); the player saw a cyan frame that turned the picture white at such a change (Lake Hylia to Hyrule Field)
    if (VKA_ENV("DM_VK_IMG_STORAGE_LEARN_ASPECT", 1))
        for (int i = 0; i < g_nstl; i++) {
            if (g_stl[i].fmt != fmt || !h || !g_stl[i].h) continue;
            uint64_t a = (uint64_t)w * g_stl[i].h, b = (uint64_t)g_stl[i].w * h, d = a > b ? a - b : b - a;
            if (d * 50 <= (a > b ? a : b)) return 1;
        }
    return 0;
}
static int stl_learn(VkFormat fmt, uint32_t w, uint32_t h) {
    if (!VKA_ENV("DM_VK_IMG_STORAGE_LEARN", 1)) return 0;
    for (int i = 0; i < g_nstl; i++) if (g_stl[i].fmt == fmt && g_stl[i].w == w && g_stl[i].h == h) return 0;
    if (g_nstl >= NSTL) return 0;
    g_stl[g_nstl++] = (stlearn){fmt, w, h};
    return 1;
}

static VkImageViewType view_type(int target, uint32_t layers) {
    switch (target) {
    case NVN_TEXTURE_TARGET_1D: return VK_IMAGE_VIEW_TYPE_2D; case NVN_TEXTURE_TARGET_1D_ARRAY: return VK_IMAGE_VIEW_TYPE_2D_ARRAY;   // one-row 2D images (img_create)
    case NVN_TEXTURE_TARGET_3D: return VK_IMAGE_VIEW_TYPE_3D;
    case NVN_TEXTURE_TARGET_2D_ARRAY: case NVN_TEXTURE_TARGET_2D_MULTISAMPLE_ARRAY: return VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    case NVN_TEXTURE_TARGET_CUBEMAP: return layers >= 6 ? VK_IMAGE_VIEW_TYPE_CUBE : VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    case NVN_TEXTURE_TARGET_CUBEMAP_ARRAY: return layers >= 12 ? VK_IMAGE_VIEW_TYPE_CUBE_ARRAY : VK_IMAGE_VIEW_TYPE_2D_ARRAY;
    default: return VK_IMAGE_VIEW_TYPE_2D;
    }
}

uint64_t nvn_pool_live(const void *pool, unsigned *flags, int *sparse); void nvn_pool_use(int on);   // hle_nvn.c: the replay reads a texture's pool only through it (the game may have finalized it)
uint64_t nvn_pool_fin(void);
static int pool_sparse(const void *pool) { int sp = 0; return pool && nvn_pool_live(pool, NULL, &sp) && sp; }
static unsigned pool_flags(const void *pool) { unsigned f = 0; nvn_pool_live(pool, &f, NULL); return f; }
uint64_t nvn_sparse_gen(void); uint64_t nvn_sparse_copy(const void *pool, void *dst, uint64_t a, uint64_t n);   // hle_nvn.c: sparse virtual pools
int nvn_sparse_since(const void *pool, uint64_t a, uint64_t n, uint64_t gen, uint64_t stamp); void nvn_sparse_protect(const void *pool, uint64_t a, uint64_t n);
int nvn_sparse_any(const void *pool, uint64_t a, uint64_t n); int nvn_sparse_mapped(const void *pool, uint64_t a, uint64_t n);
static void upload(vka_img *im, const tex_t *t, VkCommandBuffer cb);
static uint64_t g_rows_up;   // bytes of partial row re-uploads (upload_rows_tracked)

// ---------- Sparse textures: images of their mapped levels ----------
// A sampled texture of a sparse virtual pool holds what the physical pages mapped behind it hold (hle_nvn.c), and games map only part of it: Mario Kart World's 8192x8192 x 68-layer
// ASTC 8x8 arrays (1.45 GB each, 12 levels) have 25 to 130 MB mapped at the title, its levels from 2048 or 1024 texels down; 45 such textures were 8.8 GB uploaded in one frame
// ("Sparse texture arrays made at their full size" in docs/reference/nvn-objects.md). Vulkan's answer, sparse residency, does not fit them on the Adreno 840: its 3 GiB of sparse
// address space is under the 6.8 GB these textures span. So the image holds only the levels where pages are mapped: image level 0 is the texture's finest level with a mapped
// page in any layer (base), the finer ones are left out. A view or a target of a left-out level starts at the image's level 0 (the finest data there is). Sampling with an
// implicit level of detail picks the same texels as with the whole chain (normalized coordinates on an image 2^base times smaller: the level of detail is base lower, which is
// the level the image numbers from 0), except that the levels finer than base read base; an explicit level of detail, a texel fetch with a level or a size query sees the image's
// numbering (open, nvn-objects.md). Each level and layer is uploaded from the page table only when its pages or mappings change, unmapped pages as zero texels; when a finer level
// is mapped the image is made again with it (rebase), and when the finest mapped level becomes two or more levels coarser it is made again without the finer ones, which frees them.
// DM_VK_SPARSE_LEVELS=0 makes every sparse texture at its full size (the earlier behaviour)
static int sparse_sampled(const tex_t *t, const vka_fmt *f) {   // a sparse pool's texture whose content is its storage (storage_mode ST_SPARSE)
    const nvn_texdesc *d = &t->d;
    return t->mem && t->pool && pool_sparse(t->pool) && d->samples <= 1 && f->kind < 3 && d->target != NVN_TEXTURE_TARGET_BUFFER
        && !(d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET | NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_IMAGE));
}
// A sparse pool's SPARSE texture whose content is the GPU's (a render target or shader image: COMPRESSIBLE or IMAGE, which sparse_sampled leaves out): on the Switch only
// its mapped 64 KB pages have memory. Mario Kart World 1.8.0 makes ten of them after its first frames (16384x16384 R8, 8192x8192 RG16 / R16 terrain render targets, kartnative's
// note: 8-26 MB mapped each), 3.4 GB as dense images. A residency image from level 0 (the game renders into it), its tiles bound behind the mapped pages and nothing uploaded (sparse_bind)
static int sparse_gpu(const tex_t *t, const vka_fmt *f) {
    const nvn_texdesc *d = &t->d;
    return t->mem && t->pool && (d->flags & NVN_TEXTURE_FLAGS_SPARSE) && (d->flags & (NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_IMAGE)) && pool_sparse(t->pool) && d->samples <= 1
        && f->kind < 3 && (d->target == NVN_TEXTURE_TARGET_2D || d->target == NVN_TEXTURE_TARGET_2D_ARRAY) && !(d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET));
}
static int sparse_levels_on(void) { static int on = -1; if (on < 0) { const char *e = getenv("DM_VK_SPARSE_LEVELS"); on = !e || atoi(e) != 0; } return on; }
static void sub_range(const nvn_texdesc *d, const nvn_texlayout *L, uint32_t lv, uint32_t ly, uint64_t *off, uint64_t *len) {   // level lv of layer ly in the storage
    uint32_t n = d->levels ? d->levels : 1;
    uint64_t o = nvn_tex_level_offset(d, lv), e = lv + 1 < n ? nvn_tex_level_offset(d, lv + 1) : L->layer_size;
    *off = (uint64_t)ly * L->layer_size + o; *len = e > o ? e - o : 0;
}
// The finest level with a mapped page in any layer (the image's base); the coarsest level when nothing is mapped. 3D textures keep every level (their depth halves with the level too).
// *vmin: the finest level from which every level of every layer is wholly mapped (the coarsest when none is), where views start (nvn_mtl.m sparse_view: the translator drops
// TEX's level-of-detail clamp and residency predicate, so a game that clamps its samples to the mapped levels would read the unmapped tiles of a partly mapped level as zeros)
static uint32_t sparse_base(const void *pool, const uint8_t *mem, const nvn_texdesc *d, const nvn_texlayout *L, uint32_t *vmin) {
    uint32_t n = d->levels ? d->levels : 1, layers = L->layers ? L->layers : 1, b = n - 1, r = n;
    if (vmin) *vmin = 0;
    if (d->target == NVN_TEXTURE_TARGET_3D || !sparse_levels_on()) return 0;
    for (uint32_t lv = 0; lv + 1 < n && b == n - 1; lv++)
        for (uint32_t ly = 0; ly < layers; ly++) { uint64_t o, l; sub_range(d, L, lv, ly, &o, &l); if (l && nvn_sparse_any(pool, (uint64_t)(uintptr_t)mem + o, l)) { b = lv; break; } }
    for (int full = 1; r > b && full; ) {
        for (uint32_t ly = 0; ly < layers && full; ly++) { uint64_t o, l; sub_range(d, L, r - 1, ly, &o, &l); full = !l || nvn_sparse_mapped(pool, (uint64_t)(uintptr_t)mem + o, l); }
        if (full) r--;
    }
    if (vmin) *vmin = r < n ? r : n - 1;
    return b;
}
// A sparse residency image (vka_sparse.c) instead of a dense one: a sampled sparse pool texture, 2D or 2D array, single-sampled, with NVN tiled levels from base on, whose dense
// image from base would take DM_VK_SPARSE_RES_MB (default 32) or more; or a GPU-written one (sparse_gpu) from level 0. Smaller ones stay dense (the tiles' bookkeeping and binds cost more than they save)
static int res_candidate(const tex_t *t, const vka_fmt *f, uint32_t base) {
    const nvn_texdesc *d = &t->d; uint32_t tw, th, td;
    if (!vks_on() || !(sparse_sampled(t, f) || (base == 0 && sparse_gpu(t, f))) || (d->target != NVN_TEXTURE_TARGET_2D && d->target != NVN_TEXTURE_TARGET_2D_ARRAY) || d->samples > 1) return 0;
    if (nvn_tex_sparse_tiles(d, &tw, &th, &td) <= (int)base || td != 1) return 0;
    uint64_t lo = nvn_tex_level_offset(d, base), ly = t->L.layer_size > lo ? t->L.layer_size - lo : 0;
    return (double)ly * (t->L.layers ? t->L.layers : 1) >= VKA_ENVF("DM_VK_SPARSE_RES_MB", 32.0) * 1048576.0;
}
static vka_img *img_create_(const tex_t *t, const vka_fmt *f, uint32_t base, int res, int *why, uint64_t *need);
// A sparse texture with no residency image (its format has no sparse residency, or the residency image was refused) is a dense image from base: Mario Kart World's 8192x8192 x68
// terrain arrays are 1.45 GB of ASTC 8x8 and 6.08 GB of BC6H each that way, of which the game maps 3-12%. The Adreno 840 gives sparse residency to no block-compressed format
// (probe 2026-11-03: vkGetPhysicalDeviceSparseImageFormatProperties returns no properties for any BC, ETC2 or ASTC format, with any usage, flags or format list; RGBA8 and
// RGBA16F have 128x128 / 128x64 tiles), and an uncompressed residency image would take 16x (ASTC 8x8 to RGBA8) or 8x (BC6H to RGBA16F) the bytes of each mapped tile and more
// sparse address space than the device has (4 GiB). So a dense image of a sparse texture starts at the finest level from base whose levels take at most DM_VK_SPARSE_DENSE_MB
// (default 128; NVN storage bytes, which the Vulkan image's size is close to; 0: no cap): its finer levels are left out and sampled from that level, as for the address space (bfloor). A platform limit, logged
static uint64_t dense_bytes(const nvn_texdesc *d, const nvn_texlayout *L, uint32_t b) {
    uint64_t lo = nvn_tex_level_offset(d, b); return (L->layer_size > lo ? L->layer_size - lo : 0) * (L->layers ? L->layers : 1);
}
static uint32_t dense_floor(const nvn_texdesc *d, const nvn_texlayout *L, uint32_t b) {
    double cap = VKA_ENVF("DM_VK_SPARSE_DENSE_MB", 128.0) * 1048576.0; uint32_t n = d->levels ? d->levels : 1;
    if (cap <= 0 || d->target == NVN_TEXTURE_TARGET_3D || !sparse_levels_on()) return b;
    while (b + 1 < n && (double)dense_bytes(d, L, b) > cap) b++;
    return b;
}
// The image of texture t from level base: a sparse residency image when it is one (res_candidate). One that does not fit the sparse address space starts at a coarser level
// (bfloor: its finer levels are left out, sampled from the coarser one; a platform limit, logged), down to where it is no candidate any more, then dense from there
static vka_img *img_create(const tex_t *t, const vka_fmt *f, uint32_t base) {
    uint32_t b = base; uint64_t need = 0; int wlast = 0;   // (the address space the last finer level asked for and did not get: once that much is free, a finer start is tried again, sparse_refresh)
    for (; res_candidate(t, f, b); b++) {
        int why = 0; vka_img *im = img_create_(t, f, b, 1, &why, &need); wlast = why;
        if (im) {
            im->bfloor = b > base ? b : 0; im->bneed = need;   // (0: nothing left out; a later rebase may go finer)
            if (b > base) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16) { char st[256]; vks_stats(st, sizeof st);
                VRED("sparse texture serial %llu %ux%u layers %u format %#x: levels %u-%u left out, the sparse address space is full (%s)", (unsigned long long)t->serial, t->d.width, t->d.height,
                     im->layers, t->d.format, base, b - 1, st); } }
            return im;
        }
        if (why != 1 || !sparse_sampled(t, f)) { b = base; break; }   // refused for another reason (3: the format has no sparse residency at this shape), or a GPU-written one (drawn into at level 0: no coarser start): dense from base
    }
    uint32_t bd = sparse_sampled(t, f) ? dense_floor(&t->d, &t->L, b) : b;   // (at most DM_VK_SPARSE_DENSE_MB from there)
    if (bd > b) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16)
        VRED("sparse texture serial %llu %ux%u layers %u format %#x: no residency image; dense from level %u (levels %u-%u left out: %.0f MiB from level %u, %.0f MiB from level %u, DM_VK_SPARSE_DENSE_MB)",
             (unsigned long long)t->serial, t->d.width, t->d.height, t->L.layers, t->d.format, bd, b, bd - 1, dense_bytes(&t->d, &t->L, b) / 1048576.0, b, dense_bytes(&t->d, &t->L, bd) / 1048576.0, bd); }
    int capped = bd > b; b = bd;
    vka_img *im = img_create_(t, f, b, 0, NULL, NULL);
    // dcap only when residency is not to be tried again (a transient refusal, 2, retries it at the next finer start: sparse_refresh does not clamp it)
    if (im) { im->bfloor = b > base ? b : 0; im->bneed = need; im->dcap = (uint8_t)(capped && wlast != 2); }
    if (im && b > base && !capped) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16)
        VRED("sparse texture serial %llu %ux%u format %#x: dense from level %u (levels %u-%u left out: the sparse address space is full)", (unsigned long long)t->serial, t->d.width, t->d.height, t->d.format, b, base, b - 1); }
    return im;
}
// res: a sparse residency image; *why (with res, on NULL): 1 = the sparse address space is full, 2 = refused otherwise (a dense one may be made), 3 = the format has no sparse
// residency at this shape (a dense one may be made)
static vka_img *img_create_(const tex_t *t, const vka_fmt *f, uint32_t base, int res, int *why, uint64_t *need) {
    const nvn_texdesc *d = &t->d;
    if (d->target == NVN_TEXTURE_TARGET_BUFFER) { VRED_ONCE("texture buffers are not images yet (first: serial %llu)", (unsigned long long)t->serial); return NULL; }
    vka_img *im = calloc(1, sizeof *im);
    im->serial = t->serial; im->mem = t->mem; im->d = *d; im->L = t->L; im->f = *f; im->refs = 1;
    im->last_frame = vka_frame();
    im->last_fence = vka_fence_last();
    int is3d = d->target == NVN_TEXTURE_TARGET_3D, is1d = d->target == NVN_TEXTURE_TARGET_1D || d->target == NVN_TEXTURE_TARGET_1D_ARRAY;
    im->w = d->width ? d->width : 1; im->h = is1d ? 1 : d->height ? d->height : 1; im->depth = is3d ? (d->depth ? d->depth : 1) : 1;
    uint32_t vstride = 0;
    int is_vid = dm_codec_is_video_mem(im->mem, im->L.size, &vstride);
    if (is_vid) {
        im->is_video = 1;
        im->d.flags |= NVN_TEXTURE_FLAGS_LINEAR;
        if (!im->d.stride) im->d.stride = vstride ? vstride : 7680;
        VLOG("video texture serial %llu %ux%u: mem=%p size=%llu is_vid=%d vstride=%u flags=%#x",
             (unsigned long long)im->serial, im->w, im->h, (const void *)im->mem, (unsigned long long)im->L.size, is_vid, im->d.stride, im->d.flags);
    }
    if (t->pool && pool_sparse(t->pool)) im->vpool = t->pool;
    im->pool = t->pool; im->pfin = nvn_pool_fin(); im->pgen = nvn_pool_live(t->pool, NULL, NULL);   // (the count first: a pool event in between is seen at the next check)
    // 1D and 1D-array textures are one-row 2D / 2D-array images, as nvn_mtl.m makes them: the translator declares every such read as a 2D one (no Dim1D in any DKB module),
    // and Vulkan has no 2D view of a 1D image, so a 1D image read as unbound
    im->layers = is3d ? 1 : t->L.layers ? t->L.layers : 1; im->levels = d->levels ? d->levels : 1; im->samples = d->samples > 1 ? (uint32_t)d->samples : 1;
    if (base >= im->levels || is3d) base = 0;
    im->base = base; im->levels -= base; im->w = im->w >> base ? im->w >> base : 1; im->h = im->h >> base ? im->h >> base : 1;
    im->aspect = aspect_of(f->kind);
    VkFormatFeatureFlags ff = feats(f->vk);
    VkImageUsageFlags u = VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    if (ff & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT) u |= VK_IMAGE_USAGE_SAMPLED_BIT;
    if ((ff & VK_FORMAT_FEATURE_COLOR_ATTACHMENT_BIT) && !compressed(f)) u |= VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
    if (ff & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT) u |= VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    int img_intent = (d->flags & NVN_TEXTURE_FLAGS_IMAGE) != 0;
    if (!img_intent && !res && !is3d && im->samples == 1 && !compressed(f)) {
        pthread_mutex_lock(&g_vlmu); img_intent = stl_has(f->vk, im->w, im->h); pthread_mutex_unlock(&g_vlmu);
    }
    if ((ff & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) && img_intent) u |= VK_IMAGE_USAGE_STORAGE_BIT;
    // Views in another format: only an 8-bit / BC / ASTC UNORM image as its sRGB twin (NVN sRGB formats are stored as UNORM, and UNORM textures have sRGB views; the
    // only reinterpretation DKB's level makes). A two-entry format list instead of a bare MUTABLE_FORMAT keeps Adreno's UBWC compression on the image; every other image
    // takes views of its own format only
    // DM_VK_UBWC=0: every colour image MUTABLE_FORMAT without a list, as before (any view format; no UBWC on Adreno)
    int ubwc = VKA_ENV("DM_VK_UBWC", 1);   // live: images made from now on
    VkFormat alt = f->kind == 0 && srgb_twin(f->vk) != f->vk ? srgb_twin(f->vk) :
                   f->kind == 0 && raw_unorm_twin(f->vk) != f->vk ? raw_unorm_twin(f->vk) : VK_FORMAT_UNDEFINED;
    im->fl = (vkfl){0};
    if (ubwc && f->kind <= 2) { VkFormat x[VKFL_MAX]; pthread_mutex_lock(&g_vlmu); im->fl.nx = vl_formats(f->vk, im->w, im->h, img_intent, x, VL_PER_IMAGE); pthread_mutex_unlock(&g_vlmu); for (int k = 0; k < im->fl.nx; k++) im->fl.x[k] = (uint32_t)x[k]; }   // learned view formats
    if (ubwc) im->fl.alt = (uint32_t)alt; else im->fl.any = f->kind <= 2;
    uint32_t fls[2 + VKFL_MAX]; int nfl = ubwc ? vkfl_entries(&im->fl, (uint32_t)f->vk, fls) : 0;   // (own format first, no UNDEFINED entry)
    VkImageFormatListCreateInfo fli = {VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO, .viewFormatCount = (uint32_t)nfl, .pViewFormats = (const VkFormat *)fls};
    VkImageCreateFlags fl = nfl || im->fl.any ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0;
    // A texture with image intent whose own format has no storage use (RGB9E5, R11G11B10 on some drivers) but a listed view format has (R32_UINT): storage use through
    // that view (EXTENDED_USAGE); views in formats without it leave storage out (vka_view)
    if (!(u & VK_IMAGE_USAGE_STORAGE_BIT) && img_intent && ubwc && f->kind <= 2)
        for (int k = 0; k < im->fl.nx; k++) if (feats((VkFormat)im->fl.x[k]) & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) { u |= VK_IMAGE_USAGE_STORAGE_BIT; fl |= VK_IMAGE_CREATE_EXTENDED_USAGE_BIT; break; }
    if (!res && !is3d && !is1d && im->w == im->h && im->layers >= 6 && im->layers % 6 == 0 && im->samples == 1) fl |= VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT;
    uint32_t rtw = 0, rth = 0, rtd = 0; int ntl = res ? nvn_tex_sparse_tiles(d, &rtw, &rth, &rtd) : 0;
    if (res) {   // the format takes sparse residency at this shape, with the usage it would have (storage use dropped: sampled sparse textures have none)
        VkImageFormatProperties sp = {0}; uint32_t nsp = 0;
        VkImageCreateFlags sfl = fl | VK_IMAGE_CREATE_SPARSE_BINDING_BIT | VK_IMAGE_CREATE_SPARSE_RESIDENCY_BIT;
        int gpu = !sparse_sampled(t, f);   // (sparse_gpu: drawn into, so its attachment and storage use stay, or no residency image)
        if (!gpu) u &= ~(VkImageUsageFlags)VK_IMAGE_USAGE_STORAGE_BIT;
        VkResult r1 = vk.vkGetPhysicalDeviceImageFormatProperties(V.pd, f->vk, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, u, sfl, &sp), r2 = r1;
        if (r1 && !gpu) { u &= ~(VkImageUsageFlags)VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT; r2 = vk.vkGetPhysicalDeviceImageFormatProperties(V.pd, f->vk, VK_IMAGE_TYPE_2D, VK_IMAGE_TILING_OPTIMAL, u, sfl, &sp); }
        if (!r2 && sp.maxArrayLayers >= im->layers && sp.maxMipLevels >= im->levels)
            vk.vkGetPhysicalDeviceSparseImageFormatProperties(V.pd, f->vk, VK_IMAGE_TYPE_2D, VK_SAMPLE_COUNT_1_BIT, u, VK_IMAGE_TILING_OPTIMAL, &nsp, NULL);
        if (!nsp || ntl <= (int)base) {   // logged once per VkFormat (up to 8 formats), with what refused it
            static _Atomic int seen[8]; int k = 0; for (; k < 8; k++) { int e = 0; if (atomic_compare_exchange_strong(&seen[k], &e, (int)f->vk) || e == (int)f->vk) break; }
            static _Atomic int logged[8]; if (k < 8 && !atomic_exchange(&logged[k], 1))
                VRED("VkFormat %d (serial %llu): no sparse residency at %ux%u x%u levels %u: format query %d/%d (layers %u levels %u), %u sparse format properties, usage %#x, flags %#x%s, NVN tiled levels %d from %u: dense images instead",
                     f->vk, (unsigned long long)t->serial, im->w, im->h, im->layers, im->levels, r1, r2, sp.maxArrayLayers, sp.maxMipLevels, nsp, u, sfl, nfl ? " (format list)" : "", ntl, base);
            *why = 3; free(im); return NULL; }
        fl = sfl;
    }
    // A 3D texture is drawn into slice by slice (NVN render target views of its slices, or all of them layered): 2D / 2D-array views of slices need this (Vulkan 1.1 maintenance1)
    if (is3d && (u & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) fl |= VK_IMAGE_CREATE_2D_ARRAY_COMPATIBLE_BIT;
    // Zero-shared images (below): a large GPU-content image the caller makes (g_zwant: vka_tex_get, its content ST_ZERO) is made to alias the zeroed memory of its create info
    int zs = g_zwant && VKA_ENV("DM_VK_ZSHARE", 1) && vkz_candidate(t->L.size, (uint64_t)(VKA_ENVF("DM_VK_ZSHARE_MB", 4.0) * 1048576.0),
                                                                    vkz_max(f->kind >= 3, V.driver_id == VK_DRIVER_ID_MESA_TURNIP, (int64_t)VKA_ENVF("DM_VK_ZSHARE_MAX_MB", -1.0)), res, im->samples, is3d, compressed(f),
                                                                    (d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET | NVN_TEXTURE_FLAGS_DISPLAY)) != 0);
    if (zs) fl |= VK_IMAGE_CREATE_ALIAS_BIT;
    VkImageType it = is3d ? VK_IMAGE_TYPE_3D : VK_IMAGE_TYPE_2D;
    VkImageFormatProperties ip;
    for (int k = 0; k < 3 && vk.vkGetPhysicalDeviceImageFormatProperties(V.pd, f->vk, it, VK_IMAGE_TILING_OPTIMAL, u, fl, &ip); k++)
        u &= k == 0 ? ~(VkImageUsageFlags)VK_IMAGE_USAGE_STORAGE_BIT : ~(VkImageUsageFlags)(VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT);
    im->usage = u; im->cflags = fl; im->nvf = (uint32_t)nfl; memcpy(im->vf, fls, sizeof im->vf);   // (fls: 2 + VKFL_MAX entries, as vf)
    VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = nfl ? &fli : NULL, .flags = fl, .imageType = it, .format = f->vk, .extent = {im->w, im->h, im->depth}, .mipLevels = im->levels,
        .arrayLayers = im->layers, .samples = (VkSampleCountFlagBits)im->samples, .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = u, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
    // Turnip: no UBWC on the two kinds of image it reads back wrong (vka_fmtlist.h); the format list stays chained behind
    _Static_assert(VKFL_RGB9E5 == VK_FORMAT_E5B9G9R9_UFLOAT_PACK32 && VKFL_R32_UINT == VK_FORMAT_R32_UINT && VKFL_D16 == VK_FORMAT_D16_UNORM
                   && VKFL_USAGE_SAMPLED == VK_IMAGE_USAGE_SAMPLED_BIT && VKFL_USAGE_DEPTH == VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, "vka_fmtlist.h values");
    VkImageCompressionControlEXT nocomp = {VK_STRUCTURE_TYPE_IMAGE_COMPRESSION_CONTROL_EXT, .pNext = ci.pNext, .flags = VK_IMAGE_COMPRESSION_DISABLED_EXT};
    int nc = (V.img_noubwc & 1) && vkfl_rgb9e5_storage(&im->fl, (uint32_t)f->vk, u) ? 1
           : (V.img_noubwc & 2) && vkfl_turnip_depth_array(V.props.deviceID, (uint32_t)f->vk, im->layers, u) ? 2 : 0;
    if (nc) {
        ci.pNext = &nocomp;
        static _Atomic int logged[3]; if (atomic_fetch_add(&logged[nc], 1) < 4)
            VLOG("image without UBWC (DM_VK_TURNIP_NOUBWC): serial %llu %ux%u layers %u VkFormat %d: %s", (unsigned long long)t->serial, im->w, im->h, im->layers, f->vk,
                 nc == 1 ? "packed RGB9E5 written through R32_UINT" : "sampled D16 array");
    }
    VkResult r = vk.vkCreateImage(V.dev, &ci, NULL, &im->img);
    if (r && res) { VRED_ONCE("sparse residency image of serial %llu: vkCreateImage %d: dense images instead", (unsigned long long)t->serial, r); *why = 2; free(im); return NULL; }
    if (r) { VRED("texture serial %llu %ux%ux%u format %#x (VkFormat %d) levels %u layers %u samples %u: vkCreateImage %d", (unsigned long long)t->serial, im->w, im->h, im->depth, d->format, f->vk, im->levels, im->layers, im->samples, r); free(im); return NULL; }
    VkMemoryRequirements mr; vk.vkGetImageMemoryRequirements(V.dev, im->img, &mr);
    uint32_t mt = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0); if (mt == UINT32_MAX) mt = vka_mem_type(mr.memoryTypeBits, 0, 0);
    if (res) {   // no memory of its own: tiles bound as the page table maps them (vks_tile), the rest now (vks_new)
        int ok = mt != UINT32_MAX && mr.alignment && 0x10000 % mr.alignment == 0;
        if (ok && !vks_va_take(mr.size)) { vk.vkDestroyImage(V.dev, im->img, NULL); free(im); *why = 1; *need = mr.size; return NULL; }
        if (ok && !(im->rs = vks_new(im->img, mt, im->w, im->h, im->levels, im->layers, rtw, rth, (uint32_t)ntl - base))) { vks_va_give(mr.size); ok = 0; }
        else if (!ok) VRED_ONCE("sparse residency image of serial %llu: memory alignment %llu, type %u: dense images instead", (unsigned long long)t->serial, (unsigned long long)mr.alignment, mt);
        if (!ok) { vk.vkDestroyImage(V.dev, im->img, NULL); free(im); *why = 2; return NULL; }
        im->va = mr.size; im->rs_tw = rtw; im->rs_th = rth; im->bytes = 0;
        static _Atomic int n; if (atomic_fetch_add(&n, 1) < 32) { char st[256]; vks_stats(st, sizeof st);
            VLOG("sparse residency image: serial %llu %ux%u layers %u levels %u+%u format %#x, tiles %ux%u, %u levels by tile, %.0f MiB of address space (%s)", (unsigned long long)t->serial, im->w, im->h,
                 im->layers, base, im->levels, d->format, rtw, rth, vks_tiled(im->rs), mr.size / 1048576.0, st); }
        return im;
    }
    int fresh = 0;
    if (zs && mt != UINT32_MAX) {   // the key: the whole create info (ALIAS_BIT in its flags), the format list, the memory type and requirements (images that may alias consistently)
        struct { VkImageCreateFlags fl; VkFormat f; VkImageType it; uint32_t w, h, dp, lv, ly, sm; VkImageUsageFlags u; uint32_t mt, nfl; VkFormat fls[6]; VkDeviceSize size, al; } k;
        memset(&k, 0, sizeof k);
        k.fl = fl; k.f = f->vk; k.it = it; k.w = im->w; k.h = im->h; k.dp = im->depth; k.lv = im->levels; k.ly = im->layers; k.sm = im->samples; k.u = u; k.mt = mt; k.size = mr.size; k.al = mr.alignment;
        if (ci.pNext) { k.nfl = (uint32_t)nfl; memcpy(k.fls, fls, (size_t)nfl * sizeof *fls); }
        if ((r = vka_imem_bind_zero(im->img, mt, &mr, &k, (uint32_t)sizeof k, &im->m, &fresh))) zs = 0;   // (refused: the image's own memory, as before)
        else if (!im->m.z) zs = 0;   // (the table had no room: the allocation is its own)
    } else zs = 0;
    int imem_pool = (g_zwant || f->kind >= 3 || (d->flags & (NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_DISPLAY | NVN_TEXTURE_FLAGS_IMAGE |
                    NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET | NVN_TEXTURE_FLAGS_ADAPTIVE_ZCULL | NVN_TEXTURE_FLAGS_DEPTH16_PREFER_FAST_CLEAR | NVN_TEXTURE_FLAGS_ZCULL_SUPPORT_STENCIL)) != 0) ? 1 : 0;
    if (!im->m.dm && (r = vka_imem_bind_pool(im->img, mt, imem_pool, &mr, &im->m))) {   // a run of a shared block (split by lifetime), or a dedicated allocation (vka_imgmem.c)
        VRED("texture serial %llu: %llu bytes of image memory not allocated (%d; %.0f MiB in %d images, %llu image allocations, at most %u allocations)", (unsigned long long)t->serial,
             (unsigned long long)mr.size, r, g_img_bytes / 1048576.0, g_nlive, (unsigned long long)vka_imem_allocations(), V.props.limits.maxMemoryAllocationCount);
        vk.vkDestroyImage(V.dev, im->img, NULL); free(im); return NULL;
    }
    if (zs) {   // its bytes are the shared allocation's, counted once (vka_tex_mem)
        im->bytes = 0; if (fresh) vka_mem_grew(mr.size);
        static _Atomic int n; if (atomic_fetch_add(&n, 1) < 32)
            VLOG("zero-shared image: texture serial %llu %ux%u layers %u levels %u format %#x flags %#x: %.1f MiB of zeroed memory %s (memory of its own at its first write)", (unsigned long long)t->serial,
                 im->w, im->h, im->layers, im->levels, d->format, d->flags, mr.size / 1048576.0, fresh ? "made for its create info" : "shared with images of the same create info");
    } else { im->bytes = mr.size; g_img_bytes += mr.size; vka_mem_grew(mr.size); }
    uint64_t made = im->bytes ? im->bytes : fresh ? mr.size : 0;
    g_img_made_n++; g_img_made_b += made;
    vka_pso_image_burst(made);
    // Room for a big render target (DM_VK_ROOM_MB, default 128; 0 off): Ocarina of Time makes its 12288x12288 sun shadow map (299 MiB) in the first 3D frame of each outdoor
    // scene, while the scene before's textures still fill the cache. On the AYN Thor (build 401, 2026-11-25) all five low-memory kills of the evening came 1-3 s after that
    // map at a scene load (images 918 -> 1546 MiB within a second). For 120 frames the cache's limit is lowered by the image's size (never under the working set + 64 MiB)
    // and the allocation frame can reclaim immediately. Later frames continue toward the lower limit within their eviction budget.
    { double rmb = VKA_ENVF("DM_VK_ROOM_MB", 128.0);
      if (rmb > 0 && made >= (uint64_t)(rmb * 1048576.0) && (u & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT))) {
          uint64_t f = vka_frame(); if (g_room_frame + 120 < f) g_room_bytes = 0;
          g_room_bytes += made; g_room_frame = f;
          static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16)
              VLOG("image cache: room for texture serial %llu %ux%u (%.1f MiB): the limit is %.0f MiB lower for 120 frames (immediate reclaim this frame)",
                   (unsigned long long)t->serial, im->w, im->h, made / 1048576.0, g_room_bytes / 1048576.0);
      } }
    if (mr.size >= (VkDeviceSize)(VKA_ENVF("DM_VK_BIGIMG_MB", 64.0) * 1048576.0)) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 32)   // large images, for memory walls
        VLOG("large image: texture serial %llu %ux%ux%u layers %u levels %u (base %u) samples %u format %#x target %d flags %#x: %.1f MiB of image memory (storage %.1f MiB at %p, pool flags %#x)",
             (unsigned long long)t->serial, im->w, im->h, im->depth, im->layers, im->levels, im->base, im->samples, t->d.format, t->d.target, t->d.flags, mr.size / 1048576.0,
             t->L.size / 1048576.0, (void *)t->mem, pool_flags(t->pool)); }
    { VkBuffer sb; VkDeviceSize so;   // could the image be bound on its storage's own pool memory (HANDOFF "pool-aliased images")? Measured only (vka_tex_alias_stats)
      im->pool_fit = t->mem && V.guest_type < 32 && (mr.memoryTypeBits >> V.guest_type & 1) && mr.size <= t->L.size && vka_addr((uintptr_t)t->mem, t->L.size ? t->L.size : 1, &sb, &so, NULL)
                     && mr.alignment && so % mr.alignment == 0; }
    if ((u & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) && im->w >= 1024 && im->levels == 1 && im->layers == 1) { static int n; if (n++ < 6)   // UBWC shows as room for its metadata
        VLOG("target %ux%u VkFormat %d%s: %llu bytes (%.2f a texel)", im->w, im->h, f->vk, nfl ? " (format list)" : fl ? " (mutable)" : "", (unsigned long long)mr.size, (double)mr.size / ((double)im->w * im->h)); }
    return im;
}

// Where a new image's content comes from (nvn_mtl.m tex_mtl_, tex_from_storage, tex_cpu_content, tex_init_fill, tex_linear). On the Switch a texture is its storage: the GPU reads
// what the pool holds, whoever wrote it. The replay keeps images in memory of their own, so content the CPU put into the storage is copied in:
//   ST_TRACK: uploaded now and again whenever the CPU writes its pages (write-protected after each upload, nvn_dirty.c; vka_tex_prepare re-uploads at the next submission):
//     a packaged layout (BNTX assets: the game loads the file into the pool and sets the layout; only compressed formats used to be uploaded, so every uncompressed asset
//     texture, font sheets among them, read zeros: Donkey Kong Bananza's menus had their panels but no text), CPU-written ones (WriteTexels, packaged data), linear textures in a
//     pool the CPU can write (Metal makes those on the pool buffer itself: SMBW's glyph cache, rasterized into an R8 linear texture by the CPU), and block-compressed textures
//     whose storage holds data at their first use (the GPU cannot render into them)
//   ST_FILL: uploaded once: what a CPU_NO_ACCESS or CPU_UNCACHED pool, or a range the CPU flushed before the first use, holds (the CPU cannot or did not say it would write it again)
//   ST_ZERO: GPU content (render targets, copy destinations): cleared
// The GPU writing an image (gpu_owned) ends its tracking, as on Metal: its content is the GPU's from then on. DM_VK_TEX_TRACK=0 uploads ST_TRACK textures once (no write protection)
enum { ST_ZERO, ST_FILL, ST_TRACK, ST_SPARSE };
int nvn_flushed(const void *p, uint64_t n);   // hle_nvn.c
static int mem_any(const uint8_t *p, uint64_t n) { uint64_t i = 0, v; for (; i + 8 <= n; i += 8) { memcpy(&v, p + i, 8); if (v) return 1; } for (; i < n; i++) if (p[i]) return 1; return 0; }
static uint64_t g_st_up[4], g_reup;
// Time and bytes of uploads from guest memory (deswizzle / row copy into scratch and the copy commands), on the replay thread: the [longframe] line's "texture uploads ... MB / ms"
// (hle_nvn.c mtl_upload_ns_take, mtl_upload_bytes; stubs that said 0 until 2026-11-03)
static _Atomic uint64_t g_up_ns, g_up_bytes;
uint64_t mtl_upload_ns_take(void) { return atomic_exchange(&g_up_ns, 0); }
uint64_t mtl_upload_bytes(void) { return atomic_load(&g_up_bytes); }
// New images (vka_tex_get: the search for one to share, the cache's prune, the image, its memory and its first content, the uploads above included), cumulative: the
// [longframe] line's "new images" (vka_perf.c mtl_frame_extra), which tells a frame of many first texture uses from one of slow uploads
static _Atomic uint64_t g_new_ns, g_new_n;
void vka_tex_new_stats(uint64_t *n, uint64_t *ns) { *n = atomic_load_explicit(&g_new_n, memory_order_relaxed); *ns = atomic_load_explicit(&g_new_ns, memory_order_relaxed); }
// mem_any over guest storage: pages the guest has not mapped are skipped (inaccessible; they read as zeros: unmapped_content)
static int mem_any_mapped(const uint8_t *c, const tex_t *t) {
    if (c != t->mem || !dm_guest_unmapped((uintptr_t)c, t->L.size)) return mem_any(c, t->L.size);
    for (uintptr_t p = (uintptr_t)c, e = p + t->L.size; p < e; ) {
        uintptr_t q = (p & ~(uintptr_t)0xFFF) + 0x1000; if (q > e) q = e;
        uint8_t pg[0x1000];   // copied, not read in place: the guest may unmap the page after the check (dm_guest_read_mapped)
        if (!dm_guest_unmapped(p, 1) && (dm_guest_read_mapped(pg, p, q - p), mem_any(pg, q - p))) return 1;
        p = q;
    }
    return 0;
}
// Switch 2 (NVN2) memory is coherent: the driver's FlushMappedRange / FlushTexels are bare returns, so the GPU reads what the CPU stored, flushed or not. A texture whose first
// use is a sample (a texture ID written into the sampled table: write_tex / id_view, g_first_sampled) that the GPU has not written holds what its storage holds, whatever its
// format. So on NVN2 an uncompressed texture in a pool the CPU can write is taken from its storage (tracked: re-uploaded when the CPU writes its pages, flushed or uncached pools
// too) when its first use is a sample, unless an image the GPU drew into already lies over the same storage (a render target sampled through another texture object keeps the GPU's
// content; one drawn only later is not seen here, and its draw ends the tracking: gpu_owned). Storage still all zero is tracked too: a later texture object of the same shape over a
// reused slot shares this image (same_shape) and never has a first use of its own, so the CPU's later fill must reach it through the tracking. The sampled table's descriptors are
// written for every dirty registered ID at each submission (vka_tex_prepare → write_tex), so a render target registered for sampling counts as sampled first when its draw comes later:
// its stale storage is uploaded (what the Switch shows too) until its first draw makes it GPU content.
// Mario Kart World stores its terrain tiles (260x260 R16 height, RG8 material, RGBA8 and R11G11B10F colour, 68x68 RGBA16; MINIMAL_LAYOUT, one CPU_CACHED | GPU_CACHED pool,
// flags 0x24) into reused slots before nvnTextureInitialize and never flushes them: as zero images its ground beside the roads came out flat and untextured. A texture first used
// as an attachment, a copy destination or a shader image stays GPU content. The rule and the finding follow kartnative (pahorema/kartnative, MIT: "Switch 2: uncompressed storage
// the CPU wrote before a texture's first sample", nvn_mtl.m tex_cpu_content). DM_VK_STORAGE_FIRST_USE=0 turns it off (to measure it)
static _Thread_local int g_first_sampled;
// The texture preload (below, "The texture preload") calls vka_tex_get with g_tex_preloading set: a new image is made only when its content will follow the CPU's later writes
// (ST_TRACK) and it is a texture of the game's files (block-compressed, or a packaged layout), not a render target or shader image (IMAGE / COMPRESSIBLE / SPARSE flags). A
// texture made before the game has written its storage would otherwise be fixed as it was then: a compressed one with storage still all zero is ST_ZERO (cleared, never uploaded
// again) and one in an uncached pool ST_FILL (uploaded once). Those are left to their first draw (g_pl_refused)
static _Thread_local int g_tex_preloading;
static uint64_t g_pl_refused;
// Preload coverage (build 605; logged as `texture preload coverage:` about once a minute, with the preload on or off): for each texture still made at its first draw, how long
// before it its slot was written without an image (write_tex queues it: pc_seen) and what the preload did with it (pc_state), so the preload's next rule is chosen from data:
// textures it never saw (a draw before any slot write), ones written too late (under a second before the draw), ones it dropped (aged past DM_VK_TEX_PRELOAD_AGE, not a file
// texture or not tracked, an image already over their storage, still empty), and ones it made that the cache evicted before the draw. By texture serial, 16,384 entries (an
// older one is overwritten: counted as not seen). Under g_tmu
enum { PC_QUEUED = 1, PC_AGED, PC_KIND, PC_COVERED, PC_EMPTY, PC_MADE, PC_GONE, PC_NST };
enum { PCN = 16384 };
static struct { uint64_t serial; uint32_t frame; uint8_t state; } g_pc[PCN];
static uint64_t g_pl_used_n(void);
static uint64_t g_pc_n[PC_NST], g_pc_ns[PC_NST], g_pc_lead[4], g_pc_lead_ns[4], g_pc_other_n, g_pc_other_ns, g_pc_log_frame;
static unsigned pc_slot(uint64_t s) { return (unsigned)((s * 0x9E3779B97F4A7C15ull) >> 40) & (PCN - 1); }
static void pc_seen(uint64_t serial) {   // its slot written while it has no image (the first time is kept)
    if (!serial) return;
    unsigned i = pc_slot(serial);
    if (g_pc[i].serial == serial) return;
    g_pc[i].serial = serial; g_pc[i].frame = (uint32_t)vka_frame(); g_pc[i].state = PC_QUEUED;
}
static void pc_state(uint64_t serial, int st) { unsigned i = pc_slot(serial); if (serial && g_pc[i].serial == serial) g_pc[i].state = (uint8_t)st; }
static void seen_first_draw(const tex_t *t, uint64_t ns, int st);
static void pc_first_draw(const tex_t *t, int file, uint64_t ns) {   // an image made at its first use, not by the preload
    if (!file) { g_pc_other_n++; g_pc_other_ns += ns; return; }
    unsigned i = pc_slot(t->serial); int st = 0;
    seen_first_draw(t, ns, t->serial && g_pc[i].serial == t->serial ? g_pc[i].state : 0);
    if (t->serial && g_pc[i].serial == t->serial) {
        st = g_pc[i].state; uint32_t lead = (uint32_t)vka_frame() - g_pc[i].frame;   // frames: at 30-40 fps, 30 is about a second
        int b = lead < 30 ? 0 : lead < 300 ? 1 : lead < 1800 ? 2 : 3;
        g_pc_lead[b]++; g_pc_lead_ns[b] += ns;
        g_pc[i].serial = 0;   // counted once
    }
    g_pc_n[st]++; g_pc_ns[st] += ns;
}
static void pc_log(void) {   // the replay thread, about once a minute (vka_tex_prepare)
    uint64_t f = vka_frame();
    if (f < g_pc_log_frame + 1800) return;
    g_pc_log_frame = f;
    uint64_t n = 0, ns = 0; for (int s = 0; s < PC_NST; s++) { n += g_pc_n[s]; ns += g_pc_ns[s]; }
    if (!n && !g_pc_other_n) return;
    VLOG("texture preload coverage: %llu textures of the game's files made at their first draw (%.0f ms), %llu others (%.0f ms); their slot written that long before the draw: "
         "under 1 s %llu (%.0f ms), 1-10 s %llu (%.0f ms), 10-60 s %llu (%.0f ms), over 60 s %llu (%.0f ms); the preload: never saw it %llu (%.0f ms), queued and not reached %llu (%.0f ms), "
         "aged out %llu (%.0f ms), not a file texture or not tracked %llu (%.0f ms), an image over its storage %llu (%.0f ms), still empty %llu (%.0f ms), made and evicted before "
         "the draw %llu (%.0f ms); drawn after the preload made them %llu (DM_VK_TEX_PRELOAD %s)",
         (unsigned long long)n, ns / 1e6, (unsigned long long)g_pc_other_n, g_pc_other_ns / 1e6,
         (unsigned long long)g_pc_lead[0], g_pc_lead_ns[0] / 1e6, (unsigned long long)g_pc_lead[1], g_pc_lead_ns[1] / 1e6, (unsigned long long)g_pc_lead[2], g_pc_lead_ns[2] / 1e6,
         (unsigned long long)g_pc_lead[3], g_pc_lead_ns[3] / 1e6, (unsigned long long)g_pc_n[0], g_pc_ns[0] / 1e6, (unsigned long long)g_pc_n[PC_QUEUED], g_pc_ns[PC_QUEUED] / 1e6,
         (unsigned long long)g_pc_n[PC_AGED], g_pc_ns[PC_AGED] / 1e6, (unsigned long long)g_pc_n[PC_KIND], g_pc_ns[PC_KIND] / 1e6, (unsigned long long)g_pc_n[PC_COVERED], g_pc_ns[PC_COVERED] / 1e6,
         (unsigned long long)g_pc_n[PC_EMPTY], g_pc_ns[PC_EMPTY] / 1e6, (unsigned long long)(g_pc_n[PC_MADE] + g_pc_n[PC_GONE]), (g_pc_ns[PC_MADE] + g_pc_ns[PC_GONE]) / 1e6,
         (unsigned long long)g_pl_used_n(), VKA_ENV("DM_VK_TEX_PRELOAD", 0) ? "on" : "off");
}
static int img_pool_dead(vka_img *im);
static int gpu_image_over(const uint8_t *mem) {   // caller holds g_tmu; images of finalized pools do not count (a new pool may lie at the same address)
    int k; for (vka_img *im = mem ? live_first(mem, &k) : NULL; im; im = live_next(im, mem, &k)) if (im->mem == mem && im->gpu_owned && !img_pool_dead(im)) return 1;
    return 0;
}
static int nvn2_sampled_content(const tex_t *t, const vka_fmt *f, unsigned pf, int sampled) {
    static int on = -1; if (on < 0) on = VKA_ENV("DM_VK_STORAGE_FIRST_USE", 1) != 0 && vka_nvn2();   // (vka_nvn2: captures too)
    const nvn_texdesc *d = &t->d;
    if (!on || !sampled || !t->pool || t->has_layout || compressed(f) || f->kind >= 3) return 0;
    if (pf & (NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_VIRTUAL)) return 0;
    if (d->flags & (NVN_TEXTURE_FLAGS_IMAGE | NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET | NVN_TEXTURE_FLAGS_SPARSE)) return 0;
    return !gpu_image_over(t->mem);
}
static uint64_t g_nvn2_first[2];   // textures taken from their storage at a first sample (nvn2_sampled_content): [0] with data, [1] storage all zero (tracked from zeros)
static int storage_mode(const tex_t *t, const uint8_t *c, const vka_fmt *f, int cpuw, int sampled) {   // c: the storage's content as the GPU will see it (t->mem or gw_content's copy)
    const nvn_texdesc *d = &t->d;
    if (!t->mem || d->samples > 1 || f->kind >= 3 || d->target == NVN_TEXTURE_TARGET_BUFFER) return ST_ZERO;
    // A sparse virtual pool's texture (nvn_mtl.m tex_from_storage): a sampled one holds what the CPU wrote into the physical pages mapped behind it (streamed textures), read
    // through the page table and uploaded again when its mappings or those pages change (ST_SPARSE); render targets and images are GPU content. Its address is reserved, inaccessible
    // memory where nothing is mapped (no host alias on Android), so mem_any and the other checks below must not read it
    int sp = 0; unsigned pf = 0; if (t->pool && !nvn_pool_live(t->pool, &pf, &sp)) return ST_ZERO;   // a finalized pool: its memory may be unmapped (treg_dead)
    if (sp) return sparse_sampled(t, f) ? ST_SPARSE : ST_ZERO;
    int linear = (d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)) != 0, comp = compressed(f);
    int is_vid = t->mem && dm_codec_is_video_mem(t->mem, t->L.size, NULL);
    int want = ST_ZERO;
    if (cpuw || t->has_layout) want = ST_TRACK;
    else if (linear && t->pool) want = ST_TRACK;
    else if (is_vid) want = ST_TRACK;
    else if (comp && !(d->flags & (NVN_TEXTURE_FLAGS_IMAGE | NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_SPARSE)) && mem_any_mapped(c, t)) want = ST_TRACK;
    // Small minimally-tiled CPU_CACHED 2D mip chains (e.g. terrain blend maps): track from storage even when first used as a render target
    // so untouched texels stay intact and DM_VK_MIP_WRITEBACK can write painted mips back to guest storage.
    else if (d->flags == NVN_TEXTURE_FLAGS_MINIMAL_LAYOUT && d->levels > 1 && d->levels <= 16 && d->target == NVN_TEXTURE_TARGET_2D
             && (f->bpb == 1 || f->bpb == 2 || f->bpb == 4) && t->L.size <= VKTL_PARK_ONCE_MAX && !d->pkg_layout && !t->L.tileH && !t->L.tileD
             && (pf & NVN_MEMORY_POOL_FLAGS_CPU_CACHED) && nvn2_sampled_content(t, f, pf, 1)) want = ST_TRACK;
    else if (nvn2_sampled_content(t, f, pf, sampled)) {
        int any = mem_any_mapped(c, t); uint64_t k = g_nvn2_first[!any]++; want = ST_TRACK;
        if (any && k < 4) VLOG("texture serial %llu %ux%ux%u format %#x pool flags %#x: written by the CPU before its first use, a sample (NVN2): uploaded from its storage, re-uploaded when it changes (%llu so far, %llu more with empty storage)",
                               (unsigned long long)t->serial, d->width, d->height, d->depth, d->format, pf, (unsigned long long)k + 1, (unsigned long long)g_nvn2_first[1]);
    }
    else if (DM_GAME_TEX_DIRTY_UPLOAD && sampled && !(d->flags & (NVN_TEXTURE_FLAGS_IMAGE | NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_SPARSE))
             && !(pf & (NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_VIRTUAL))) want = ST_TRACK;
    else if (!(d->flags & NVN_TEXTURE_FLAGS_COMPRESSIBLE) && t->pool && ((pf & (NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_CPU_UNCACHED)) || nvn_flushed(t->mem, t->L.size))
             && mem_any_mapped(c, t)) want = ST_FILL;
    // No later CPU writes to follow: a pool the CPU cannot access, a virtual pool (its pages are not the storage's), storage outside every tracked pool, or tracking off
    int trk = VKA_ENV("DM_VK_TEX_TRACK", 1) != 0;   // live: textures made from now on
    if (want == ST_TRACK && !is_vid && (!trk || (pf & (NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_VIRTUAL)) || !nvn_dirty_span(t->mem, t->L.size))) want = ST_FILL;
    // Diagnostic DM_VK_ZEROLOG=<n>: the first n textures made as zero images whose storage holds data (virtual pools left out: their range may be reserved, inaccessible memory) (what they are, and whether their first use was a sample)
    { int zl = VKA_ENV("DM_VK_ZEROLOG", 0); static _Atomic int nz;
      if (zl > 0 && want == ST_ZERO && !(pf & NVN_MEMORY_POOL_FLAGS_VIRTUAL) && atomic_load(&nz) < zl && mem_any_mapped(c, t) && atomic_fetch_add(&nz, 1) < zl)
          VLOG("zero image over data: serial %llu %ux%ux%u levels %u format %#x target %d flags %#x pool flags %#x layout %d sampled %d cpuw %d gpu over %d",
               (unsigned long long)t->serial, d->width, d->height, d->depth, d->levels, d->format, d->target, d->flags, pf, t->has_layout, sampled, cpuw, gpu_image_over(t->mem)); }
    return want;
}
static uint64_t mem_hash(const uint8_t *p, uint64_t n) { uint64_t h = 1469598103934665603ull, v; uint64_t i = 0; for (; i + 8 <= n; i += 8) { memcpy(&v, p + i, 8); h = (h ^ v) * 1099511628211ull; } for (; i < n; i++) h = (h ^ p[i]) * 1099511628211ull; return h; }
// GPU writes into guest memory. On the Switch a texture is its storage, so a copy, fill or inline update into that memory (or a shader's store into a storage buffer over it)
// changes what the texture reads from then on, in GPU order. Here a texture is an image of its own, which the CPU uploads from the storage when the replay records its first use
// (or again after a CPU write the dirty tracker saw). A GPU write is not a CPU write: it does not fault, and the CPU sees its bytes only when the submission holding it completes.
// Donkey Kong Bananza streams textures that way (a buffer copy into the pool, then the first draw with the texture, in the same submission): the image got the bytes the storage held
// before the copy (an earlier texture's or zeros; ASTC blocks of another block size or all zero decode to NaN on the Adreno 840, so its lamps, rocks and signs rendered as black
// cores with white bloom), and kept them, since no fault ever came. So each GPU write is kept here, in recording order (seq), with its submission's fence:
//   - an upload reads the storage as the GPU will see it at that point: the copies, fills and inline updates not yet done are applied over a copy of the storage (gw_content);
//   - once a write's fence is done, the images over its range whose upload did not include it (gw_seen) are uploaded again (vka_tex_prepare): writes whose bytes the host cannot
//     know at recording (shader stores, texture → buffer copies), and images first used before the write
// Images whose content is the GPU's (gpu_owned: render targets, copy destinations) keep it, as for CPU writes
enum { GW_COPY, GW_FILL, GW_UPDATE, GW_OPAQUE };
typedef struct { uint64_t lo, hi, src, seq, fence; uint32_t kind, value; uint8_t *data; } gw_t;
static gw_t *g_gw; static int g_ngw, g_gwcap; static uint64_t g_gwseq = 1, g_gw_over, g_gw_late;
static void gw_add(int kind, uint64_t dst, uint64_t n, uint64_t src, uint32_t value, const void *data) {
    if (!n) return;
    vka_tbuf_wrote(dst, n);   // (images of buffer textures over it are copied again at their next use)
    pthread_mutex_lock(&g_tmu);
    if (g_ngw == g_gwcap) { g_gwcap = g_gwcap ? 2 * g_gwcap : 256; g_gw = realloc(g_gw, (size_t)g_gwcap * sizeof *g_gw); }
    if (kind == GW_OPAQUE)   // the same range again in this submission (a storage buffer bound by draw after draw): one entry, at the newest place
        for (int i = g_ngw - 1; i >= 0 && i >= g_ngw - 16 && !g_gw[i].fence; i--) {
            if (g_gw[i].kind == GW_COPY) break;   // the copy may need the earlier store at its original position
            if (g_gw[i].kind != GW_OPAQUE || g_gw[i].lo != dst || g_gw[i].hi != dst + n) continue;
            gw_t w = g_gw[i]; memmove(&g_gw[i], &g_gw[i + 1], (size_t)(g_ngw - 1 - i) * sizeof *g_gw); w.seq = g_gwseq++; g_gw[g_ngw - 1] = w; pthread_mutex_unlock(&g_tmu); return; }
    if (kind == GW_UPDATE)   // the same inline update range again in this submission (Splatoon Raiders' 1,550 occlusion queries: 11,010 updates to 7 ranges): overwrite in place
        for (int i = g_ngw - 1; i >= 0 && i >= g_ngw - 16 && !g_gw[i].fence; i--) {
            if (g_gw[i].kind == GW_COPY) break;
            if (g_gw[i].kind == GW_UPDATE && g_gw[i].lo == dst && g_gw[i].hi == dst + n && g_gw[i].data) {
                memcpy(g_gw[i].data, data, (size_t)n);
                gw_t w = g_gw[i]; memmove(&g_gw[i], &g_gw[i + 1], (size_t)(g_ngw - 1 - i) * sizeof *g_gw); w.seq = g_gwseq++; g_gw[g_ngw - 1] = w;
                pthread_mutex_unlock(&g_tmu); return;
            }
            if (g_gw[i].lo < dst + n && dst < g_gw[i].hi) break;
        }
    uint8_t *cp = NULL; if (kind == GW_UPDATE && (cp = malloc(n))) memcpy(cp, data, n); else if (kind == GW_UPDATE) kind = GW_OPAQUE;
    g_gw[g_ngw++] = (gw_t){dst, dst + n, src, g_gwseq++, 0, (uint32_t)kind, value, cp};
    pthread_mutex_unlock(&g_tmu);
}
void vka_tex_gw_copy(uint64_t src, uint64_t dst, uint64_t n) { gw_add(GW_COPY, dst, n, src, 0, NULL); }
void vka_tex_gw_fill(uint64_t dst, uint64_t n, uint32_t value) { gw_add(GW_FILL, dst, n, 0, value, NULL); }
void vka_tex_gw_update(uint64_t dst, uint64_t n, const void *data) { gw_add(GW_UPDATE, dst, n, 0, 0, data); }
void vka_tex_gw_opaque(uint64_t dst, uint64_t n) { gw_add(GW_OPAQUE, dst, n, 0, 0, NULL); }
// Stores through raw global memory (an address the shader loaded: dmsh_abi.h DMSH_GMEM_LOG_*) land where only the GPU knows: each draw or dispatch with such stores gets a write
// log of its own, read once its submission is done; its pools (or, in an older ABI's page-hash log, its pages) become writes of unknown bytes, done (the images over them are
// uploaded again). The log's format is the playing library's (vka_gml.h, vka_shader_lib_differs): each buffer holds either, each log is bound at its format's size
enum { GML_N = 256 };
static struct { vka_span s; uint64_t fence; int used; unsigned differs; } g_gml[GML_N]; static int g_gml_init; static uint64_t g_gml_pages, g_gml_full, g_gml_none;
int vka_tex_gml_take(VkDescriptorBufferInfo *bi) {   // 0 = no log free (the caller binds an unread one)
    unsigned differs = vka_shader_lib_differs(); uint32_t n = vka_gml_bytes(differs);
    pthread_mutex_lock(&g_tmu);
    if (!g_gml_init) { g_gml_init = 1; for (int i = 0; i < GML_N; i++) if (!vka_static(VKA_GML_MAX_BYTES, V.sb_align, &g_gml[i].s)) break; }
    for (int i = 0; i < GML_N; i++) if (!g_gml[i].used && g_gml[i].s.ptr) {
        g_gml[i].used = 1; g_gml[i].fence = 0; g_gml[i].differs = differs; memset(g_gml[i].s.ptr, 0, n);
        *bi = (VkDescriptorBufferInfo){g_gml[i].s.buf, g_gml[i].s.off, n}; pthread_mutex_unlock(&g_tmu); return 1; }
    g_gml_none++; pthread_mutex_unlock(&g_tmu);
    VRED_ONCE("more than %d raw global memory write logs in flight: stores of later draws are not followed into textures", GML_N);
    return 0;
}
static int img_by_mem(const void *a, const void *b) { uintptr_t x = (uintptr_t)(*(vka_img *const *)a)->mem, y = (uintptr_t)(*(vka_img *const *)b)->mem; return x < y ? -1 : x > y; }
static void gw_grow(void) { if (g_ngw == g_gwcap) { g_gwcap = g_gwcap ? 2 * g_gwcap : 256; g_gw = realloc(g_gw, (size_t)g_gwcap * sizeof *g_gw); } }
typedef struct { uint64_t fence, lo[DMSH_GMEM_MAP_ENTRIES], hi[DMSH_GMEM_MAP_ENTRIES], bda[DMSH_GMEM_MAP_ENTRIES]; int nchunks; } gml_ctx;
static void gml_entry(void *arg, int k) {   // the bitmap: table entry k (1 + the chunk's index, as gmem_map numbers them) was written through
    gml_ctx *c = arg;
    if (c->nchunks < 0) c->nchunks = vka_mem_chunks(c->lo, c->hi, c->bda, DMSH_GMEM_MAP_ENTRIES - 1);
    if (k - 1 >= c->nchunks) return;
    uint64_t a = c->lo[k - 1], b = c->hi[k - 1];
    for (int j = g_ngw - 1; j >= 0 && j >= g_ngw - 32; j--) if (g_gw[j].kind == GW_OPAQUE && g_gw[j].lo <= a && g_gw[j].hi >= b) return;
    gw_grow(); g_gw[g_ngw++] = (gw_t){a, b, 0, g_gwseq++, c->fence, GW_OPAQUE, 0, NULL}; g_gml_pages += (b - a) >> 12;
}
static void gml_page(void *arg, uint64_t a) {   // the page-hash set of an older ABI: the 4 KiB page at a was written
    gml_ctx *c = arg;
    gw_grow(); g_gw[g_ngw++] = (gw_t){a, a + 4096, 0, g_gwseq++, c->fence, GW_OPAQUE, 0, NULL}; g_gml_pages++;
}
static void gml_poll(void) {   // caller holds g_tmu
    uint64_t done = vka_done();
    static gml_ctx c; c.nchunks = -1;   // (the chunks are read once a poll, at the first entry: gmem_map's numbering of this moment)
    for (int i = 0; i < GML_N; i++) {
        if (!g_gml[i].used || !g_gml[i].fence || g_gml[i].fence > done) continue;
        c.fence = g_gml[i].fence;
        int full = vka_gml_walk((const uint32_t *)g_gml[i].s.ptr, g_gml[i].differs, gml_entry, gml_page, &c); g_gml_full += full;
        if (full) VRED_ONCE("a raw global memory write log ran out of slots: some stores are not followed into textures");
        g_gml[i].used = 0;
    }
}
// DM_VK_NANSCAN storage watch: the first 64 bytes of every tracked texture's storage, checked at each submission; a change the dirty tracker did not see (no CPU fault) is logged
// with the compute shaders the submissions since its upload dispatched (a GPU writer)
enum { WD_N = 4096 }; static struct { uint64_t fence, key; } g_wd[WD_N]; static uint64_t g_nwd;
void vka_tex_watch_dispatch(uint64_t key) {
    uint64_t f = vka_fence_last() + 1;
    for (uint64_t i = g_nwd > 64 ? g_nwd - 64 : 0; i < g_nwd; i++) if (g_wd[i % WD_N].fence == f && g_wd[i % WD_N].key == key) return;
    g_wd[g_nwd % WD_N].fence = f; g_wd[g_nwd % WD_N].key = key; g_nwd++;
}
uint64_t vka_frame(void);
// The GPU's view of the same bytes: copied out of the pool's buffer in this submission, compared with what the CPU reads once it is done
typedef struct { vka_span s; const uint8_t *mem; uint64_t serial; } gv_t;
static void gview_report(void *arg) {
    gv_t *g = arg; char a[40], b[40]; for (int j = 0; j < 16; j++) { snprintf(a + 2 * j, 3, "%02x", g->s.ptr[j]); snprintf(b + 2 * j, 3, "%02x", g->mem[j]); }
    char sd[400]; void vka_mem_describe(uint64_t, char *, size_t); vka_mem_describe((uint64_t)(uintptr_t)g->mem, sd, sizeof sd);
    char mp_[200] = ""; { FILE *f = fopen("/proc/self/maps", "re"); char ln[512]; uintptr_t ad = (uintptr_t)g->mem;
        while (f && fgets(ln, sizeof ln, f)) { unsigned long lo, hi; if (sscanf(ln, "%lx-%lx", &lo, &hi) == 2 && ad >= lo && ad < hi) { ln[strcspn(ln, "\n")] = 0; snprintf(mp_, sizeof mp_, "%.120s", ln); break; } } if (f) fclose(f); }
    VLOG("NaN scan: watch: serial %llu at %p: the GPU reads %s, the CPU reads %s (%s); %s; maps %s", (unsigned long long)g->serial, (const void *)g->mem, a, b, memcmp(g->s.ptr, g->mem, 256) ? "DIFFERENT memory" : "the same", sd, mp_);
}
static void gview(VkCommandBuffer cb, const vka_img *im) {
    static gv_t g[16]; static int n; if (n >= 16 || !cb) return;
    VkBuffer b; VkDeviceSize o; if (!vka_addr((uint64_t)(uintptr_t)im->mem, 256, &b, &o, NULL)) return;
    gv_t *x = &g[n]; if (!vka_static(256, 16, &x->s)) return; n++;
    x->mem = im->mem; x->serial = im->serial;
    vka_barrier(cb); VkBufferCopy c = {o, x->s.off, 256}; vk.vkCmdCopyBuffer(cb, b, x->s.buf, 1, &c); vka_barrier(cb);
    vka_after(vka_fence_last() + 1, gview_report, x);
}
// DM_VK_NANSCAN: placed memory against mprotect, once. Six 4 KB pages of a placed pool: each written by the CPU, some protected read-only and back as the dirty tracker
// does, then copied by the GPU into a buffer; when the submission is done the GPU's bytes are compared with what the CPU reads
static uint8_t *g_pt; static vka_span g_pt_out;
static void ptest_report(void *arg) {
    (void)arg; static const char *what[6] = {"written, untouched", "written, then read-only, then read-write", "written, then read-only (still read-only)", "read-only then read-write, then written",
                                             "written, read-only, read-write, written again", "written, read-only and back 64 times"};
    for (int p = 0; p < 6; p++) { const uint8_t *c = g_pt + 4096 * p, *g = g_pt_out.ptr + 4096 * p; int d = 0; for (int i = 0; i < 4096; i++) d += c[i] != g[i];
        VLOG("NaN scan: placed memory test: page %d (%s): %d of 4096 bytes differ between the CPU (%02x%02x%02x%02x) and the GPU (%02x%02x%02x%02x)", p, what[p], d, c[0], c[1], c[2], c[3], g[0], g[1], g[2], g[3]); }
}
static void ptest(VkCommandBuffer cb) {
    static int done; if (done || !cb) return; done = 1;
    uint8_t *m = mmap(NULL, 1 << 16, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); if (m == MAP_FAILED) return;
    memset(m, 0x11, 1 << 16);
    mtl_pool_add(m, 1 << 16);
    VkBuffer b; VkDeviceSize o; if (!vka_addr((uint64_t)(uintptr_t)m, 6 * 4096, &b, &o, NULL) || !vka_static(6 * 4096, 16, &g_pt_out)) { VLOG("NaN scan: placed memory test: not placed"); return; }
    g_pt = m; uint8_t *P[6]; for (int i = 0; i < 6; i++) P[i] = m + 4096 * i;
    memset(P[0], 0xa0, 4096);
    memset(P[1], 0xa1, 4096); mprotect(P[1], 4096, PROT_READ); mprotect(P[1], 4096, PROT_READ | PROT_WRITE);
    memset(P[2], 0xa2, 4096); mprotect(P[2], 4096, PROT_READ);
    mprotect(P[3], 4096, PROT_READ); mprotect(P[3], 4096, PROT_READ | PROT_WRITE); memset(P[3], 0xa3, 4096);
    memset(P[4], 0x44, 4096); mprotect(P[4], 4096, PROT_READ); mprotect(P[4], 4096, PROT_READ | PROT_WRITE); memset(P[4], 0xa4, 4096);
    memset(P[5], 0xa5, 4096); for (int k = 0; k < 64; k++) { mprotect(P[5], 4096, PROT_READ); mprotect(P[5], 4096, PROT_READ | PROT_WRITE); }
    vka_barrier(cb); VkBufferCopy c = {o, g_pt_out.off, 6 * 4096}; vk.vkCmdCopyBuffer(cb, b, g_pt_out.buf, 1, &c); vka_barrier(cb);
    vka_after(vka_fence_last() + 1, ptest_report, NULL);
}
// An image whose texture's pool was finalized since the image was made (or is another pool now): the game may have unmapped its storage, so it is not read again (re-uploads,
// scans); the image keeps its content. Caller holds g_tmu and nvn_pool_use from this check until it is done reading the storage. Cheap: the table is looked up only when a
// pool was finalized since the image's last check
static int img_pool_dead(vka_img *im) {
    if (im->pdead) return 1;
    if (!im->pool || !im->pgen) return 0;
    uint64_t f = nvn_pool_fin(); if (f == im->pfin) return 0;
    im->pfin = f;
    if (nvn_pool_live(im->pool, NULL, NULL) == im->pgen) return 0;
    im->pdead = 1; im->track = 0;   // (vtrack stays: view_of's level cut follows it; every loop that refreshes checks pdead first)
    static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VLOG("texture serial %llu (storage %p): its pool %p was finalized: its image keeps its content, its storage is not read again", (unsigned long long)im->serial, (void *)im->mem, im->pool);
    return 1;
}
static void watch_scan(VkCommandBuffer cb) {   // caller holds g_tmu and nvn_pool_use
    ptest(cb);
    static int nlog;
    if (nlog >= 24) return;
    for (int i = 0; i < g_nlive && nlog < 24; i++) {
        vka_img *im = g_live[i];
        if (!im->track || im->gpu_owned || !im->mem || !im->up_fence || img_pool_dead(im)) continue;
        uint64_t h = mem_hash(im->mem, im->L.size < 64 ? im->L.size : 64);
        if (h == im->head) continue;
        im->head = h;
        if (nvn_dirty_since_span(im->span, im->mem, im->L.size, im->stamp)) continue;   // a CPU write the tracker saw
        char keys[300] = ""; size_t o = 0; int nk = 0;
        for (uint64_t j = g_nwd > WD_N ? g_nwd - WD_N : 0; j < g_nwd && nk < 12; j++) if (g_wd[j % WD_N].fence >= im->up_fence) { o += (size_t)snprintf(keys + o, sizeof keys - o, " %016llx@%llu", (unsigned long long)g_wd[j % WD_N].key, (unsigned long long)g_wd[j % WD_N].fence); nk++; }
        nlog++;
        char why[600], mp_[160] = ""; nvn_dirty_debug(im->span, im->mem, im->L.size, im->stamp, why, sizeof why);
        { FILE *f = fopen("/proc/self/maps", "re"); char ln[512]; uintptr_t a = (uintptr_t)im->mem; int nv = 0;
          while (f && fgets(ln, sizeof ln, f)) { nv++; unsigned long lo, hi; if (!mp_[0] && sscanf(ln, "%lx-%lx", &lo, &hi) == 2 && a >= lo && a < hi) { ln[strcspn(ln, "\n")] = 0; snprintf(mp_, sizeof mp_, "%.100s", ln); } }
          if (f) fclose(f); size_t k = strlen(mp_); snprintf(mp_ + k, sizeof mp_ - k, " (%d mappings)", nv); }
        char df[200] = ""; if (im->snap) { size_t n = im->L.size < 256 ? im->L.size : 256, k = 0; while (k < n && im->snap[k] == im->mem[k]) k++; k &= ~(size_t)15;
            size_t o = (size_t)snprintf(df, sizeof df, "first change at +%#zx: ", k); for (size_t j = k; j < k + 16 && j < n; j++) o += (size_t)snprintf(df + o, sizeof df - o, "%02x", im->snap[j]);
            o += (size_t)snprintf(df + o, sizeof df - o, " -> "); for (size_t j = k; j < k + 16 && j < n; j++) o += (size_t)snprintf(df + o, sizeof df - o, "%02x", im->mem[j]);
            memcpy(im->snap, im->mem, n); }
        VLOG("NaN scan: watch: %s; frame %llu", df, (unsigned long long)vka_frame());
        gview(cb, im);
        VLOG("NaN scan: watch: storage of texture serial %llu (%p+%#llx, format %#x %ux%u) changed with no CPU fault; uploaded in submission %llu, now %llu done / %llu recorded; compute since:%s; %s; maps: %s",
             (unsigned long long)im->serial, (const void *)im->mem, (unsigned long long)im->L.size, im->d.format, im->w, im->h, (unsigned long long)im->up_fence, (unsigned long long)vka_done(), (unsigned long long)vka_fence_last(), keys, why, mp_);
    }
}
void vka_tex_gw_commit(uint64_t fence) {   // the writes recorded since the last commit belong to this submission
    pthread_mutex_lock(&g_tmu);
    for (int i = g_ngw - 1; i >= 0 && !g_gw[i].fence; i--) g_gw[i].fence = fence;
    for (int i = 0; i < GML_N; i++) if (g_gml[i].used && !g_gml[i].fence) g_gml[i].fence = fence;
    pthread_mutex_unlock(&g_tmu);
}
// The storage [mem, mem + n) as the GPU sees it after the writes recorded so far: NULL = memory as it is (no pending write over it), else a malloc'd copy with the pending writes
// applied in order. *seen = the newest write the content includes with every older one (the writes not done and not applied, opaque ones, cap it). Caller holds g_tmu
static uint8_t *gw_content(const uint8_t *mem, uint64_t n, uint64_t *seen) {
    uint64_t a = (uint64_t)(uintptr_t)mem, b = a + n, done = vka_done(), cap = g_gwseq - 1; uint8_t *c = NULL;
    for (int i = 0; i < g_ngw; i++) {
        gw_t *w = &g_gw[i];
        if (w->fence && w->fence <= done) continue;   // landed: memory has it
        if (w->hi <= a || w->lo >= b) continue;
        if (w->kind == GW_OPAQUE) { if (w->seq - 1 < cap) cap = w->seq - 1; continue; }
        if (!c) { if (!(c = malloc(n))) { cap = 0; break; } dm_guest_read_mapped(c, (uintptr_t)mem, n); }
        uint64_t lo = w->lo > a ? w->lo : a, hi = w->hi < b ? w->hi : b;
        if (w->kind == GW_FILL) { for (uint64_t k = lo; k < hi; k++) { uint32_t v = w->value; c[k - a] = ((const uint8_t *)&v)[(k - w->lo) & 3]; } }
        else if (w->kind == GW_UPDATE) memcpy(c + (lo - a), w->data + (lo - w->lo), hi - lo);
        else {   // a copy: its source as the GPU will read it, which an earlier pending write over the source would change (then the write lands later: re-uploaded)
            const uint8_t *s = (const uint8_t *)(uintptr_t)(w->src + (lo - w->lo));
            for (int j = 0; j < i; j++) { const gw_t *x = &g_gw[j]; if ((!x->fence || x->fence > done) && x->lo < w->src + (hi - w->lo) && x->hi > w->src + (lo - w->lo)) { if (w->seq - 1 < cap) cap = w->seq - 1; break; } }
            memmove(c + (lo - a), s, hi - lo);
        }
    }
    *seen = cap;
    return c;
}
// Guest range [addr, addr + n) as the GPU sees it after the writes recorded so far (for a uniform buffer shadowed in scratch while inline updates are deferred in an open pass):
// 1 = known and written to out (or, when out is NULL, known without reading), 0 = an uncompleted opaque write or a copy from a range with a pending write overlaps [addr, addr + n)
int vka_tex_gw_read(uint64_t addr, uint64_t n, void *out) {
    if (!n) return 1;
    if (out) {
        if (vka_addr(addr, n, NULL, NULL, NULL)) memcpy(out, (const void *)(uintptr_t)addr, (size_t)n);
        else dm_guest_read_mapped(out, (uintptr_t)addr, (size_t)n);
    } else if (!vka_addr(addr, n, NULL, NULL, NULL) && dm_guest_unmapped((uintptr_t)addr, n)) return 0;
    pthread_mutex_lock(&g_tmu);
    uint64_t a = addr, b = a + n, done = vka_done(); uint8_t *c = out; int ok = 1;
    for (int i = 0; i < g_ngw; i++) {
        const gw_t *w = &g_gw[i];
        if (w->fence && w->fence <= done) continue;
        if (w->hi <= a || w->lo >= b) continue;
        if (w->kind == GW_OPAQUE) { ok = 0; break; }
        uint64_t lo = w->lo > a ? w->lo : a, hi = w->hi < b ? w->hi : b;
        if (w->kind == GW_COPY) {
            for (int j = 0; j < i; j++) {
                const gw_t *x = &g_gw[j];
                if ((!x->fence || x->fence > done) && x->lo < w->src + (hi - w->lo) && x->hi > w->src + (lo - w->lo)) { ok = 0; break; }
            }
            if (!ok) break;
            if (c) dm_guest_read_mapped(c + (lo - a), (uintptr_t)(w->src + (lo - w->lo)), (size_t)(hi - lo));
        } else if (c && w->kind == GW_FILL) {
            for (uint64_t k = lo; k < hi; k++) { uint32_t v = w->value; c[k - a] = ((const uint8_t *)&v)[(k - w->lo) & 3]; }
        } else if (c && w->kind == GW_UPDATE) {
            memcpy(c + (lo - a), w->data + (lo - w->lo), (size_t)(hi - lo));
        }
    }
    pthread_mutex_unlock(&g_tmu);
    return ok;
}
// Storage the guest has not mapped (all or part of it): its content as zeros, in a copy (NULL: all mapped). A memory pool is placed memory only once the GPU gets an address
// in it (vka_mem.c mtl_pool_need); before, placing mapped the whole pool read-write, and Mario Kart World 1.8.0 uploads a texture of a CPU_NO_ACCESS pool whose pages its
// SDK has not mapped (SIGSEGV in the deswizzle at 0x4074003000, phone m22)
static uint8_t *unmapped_content(const tex_t *t) {
    uint64_t u = dm_guest_unmapped((uintptr_t)t->mem, t->L.size); if (!u) return NULL;
    uint8_t *c = malloc(t->L.size); if (!c) return NULL;
    dm_guest_read_mapped(c, (uintptr_t)t->mem, t->L.size);
    static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VRED("texture serial %llu: %llu of its %llu storage pages at %p are not mapped by the guest: read as zeros", (unsigned long long)t->serial,
                                                              (unsigned long long)u, (unsigned long long)((t->L.size + 4095) >> 12), (const void *)t->mem);
    return c;
}
static uint64_t ft_hash(uintptr_t lo, uintptr_t hi) {
    const uint8_t *p = (const uint8_t *)lo; size_t n = hi - lo, i = 0; uint64_t h = 0x9e3779b97f4a7c15ull ^ n, w;
    for (; i + 8 <= n; i += 8) { memcpy(&w, p + i, 8); h ^= w * 0x87c37b91114253d5ull; h = ((h << 31) | (h >> 33)) * 0x4cf5ad432745937full; }
    for (; i < n; i++) h = (h ^ p[i]) * 0x100000001b3ull;
    return h ^ (h >> 29);
}
static void img_edges_take(vka_img *im) {
    if (!im) return;
    im->edged = 0;
    if (im->vpool || !im->span || !im->mem) return;
    // Bail early if a concurrent write already dirtied the range since im->stamp; also re-check after hashing.
    if (nvn_dirty_now() != im->stamp && nvn_dirty_since_span(im->span, im->mem, im->L.size, im->stamp)) return;
    if (dm_guest_unmapped((uintptr_t)im->mem, im->L.size)) return;   // the edges are read in place: a page the guest has not mapped would fault
    uintptr_t pg = nvn_dirty_block_bytes(); if (!pg) pg = (uintptr_t)getpagesize();
    uintptr_t r[2][2], ia, ie;
    uintptr_t a = (uintptr_t)im->mem, e = a + im->L.size;
    ia = (a + pg - 1) & ~(pg - 1); ie = e & ~(pg - 1);
    if (ie <= ia) { r[0][0] = a; r[0][1] = e; r[1][0] = r[1][1] = 0; }
    else { r[0][0] = a; r[0][1] = ia; r[1][0] = ie; r[1][1] = e; }
    for (int i = 0; i < 2; i++) im->edge_h[i] = r[i][1] > r[i][0] ? ft_hash(r[i][0], r[i][1]) : 0;
    im->edged = !nvn_dirty_since_span(im->span, im->mem, im->L.size, im->stamp);
}
static int img_edges_clean(vka_img *im) {
    if (!im || !im->edged || im->vpool || !im->span || !im->mem) return 0;
    if (dm_guest_unmapped((uintptr_t)im->mem, im->L.size)) return 0;
    uintptr_t pg = nvn_dirty_block_bytes(); if (!pg) pg = (uintptr_t)getpagesize();
    uintptr_t r[2][2], ia, ie;
    uintptr_t a = (uintptr_t)im->mem, e = a + im->L.size;
    ia = (a + pg - 1) & ~(pg - 1); ie = e & ~(pg - 1);
    if (ie <= ia) { r[0][0] = a; r[0][1] = e; r[1][0] = r[1][1] = 0; ia = ie = 0; }
    else { r[0][0] = a; r[0][1] = ia; r[1][0] = ie; r[1][1] = e; }
    uint64_t st = nvn_dirty_now();
    nvn_dirty_protect(im->mem, im->L.size);
    if (ie > ia && nvn_dirty_since_span(im->span, (const void *)ia, ie - ia, im->stamp)) return 0;
    for (int i = 0; i < 2; i++)
        if (r[i][1] > r[i][0] && ft_hash(r[i][0], r[i][1]) != im->edge_h[i]) return 0;
    // Only advance im->stamp if no write raced the edge comparison; existing edge_h[] already matches.
    if (nvn_dirty_since_span(im->span, im->mem, im->L.size, st)) return 0;
    im->stamp = st;
    static uint64_t g_edge_skips;
    if (++g_edge_skips <= 8) VLOG("texture serial %llu %ux%u format %#x: only shared pages written beside it, re-upload skipped (%llu so far)",
                                  (unsigned long long)im->serial, im->w, im->h, im->d.format, (unsigned long long)g_edge_skips);
    return 1;
}
// DM_VK_TEX_AUDIT (live, default 0; "Texture audit" below): the sampled hash of what an upload read, c (the storage, or the content the upload took in its place: pending GPU
// writes applied, unmapped pages as zeros), taken after the stamp and protection, so a CPU write after it faults and is the tracking's to see. Not for a sparse pool's texture
// (its storage is read through the page table) or storage over 64 MiB
enum { AU_MAX = 64u << 20 };
static int au_level(void) { return VKA_ENV("DM_VK_TEX_AUDIT", 0); }
static void au_take(vka_img *im, const uint8_t *c, uint64_t n) {
    im->au_set = 0; im->au_strike = 0;
    if (au_level() <= 0 || !c || !n || n > AU_MAX || im->vpool) return;
    if (c == im->mem && dm_guest_unmapped((uintptr_t)c, n)) return;
    im->au_h = au_hash(c, n); im->au_frame = vka_frame(); im->au_set = 1;
}
static void upload_tracked(vka_img *im, const tex_t *t, VkCommandBuffer cb, int first) {   // stamp, protect, then read (nvn_mtl.m pkg_upload): a write during the copy is seen at the next check
    img_band_clear(im);
    im->stamp = nvn_dirty_now(); nvn_dirty_protect(t->mem, t->L.size);
    // The upload can fault the source pages in ahead of the replay thread.
    int late_edges = first && compressed(&im->f) && VKA_ENV("DM_VK_FIRST_EDGES_AFTER_UPLOAD", 0);
    if (!late_edges) img_edges_take(im);
    if (vka_nan_on()) im->hash = mem_hash(t->mem, t->L.size);
    uint8_t *c = im->vpool ? NULL : gw_content(t->mem, t->L.size, &im->gw_seen);   // (a sparse pool's storage is read through its page table: upload_)
    if (!c && !im->vpool) c = unmapped_content(t);
    au_take(im, c ? c : t->mem, t->L.size);
    if (c) { tex_t tc = *t; tc.mem = c; upload(im, &tc, cb); free(c); g_gw_over++; } else upload(im, t, cb);
    if (late_edges) img_edges_take(im);
    if (vka_nan_on()) { im->head = mem_hash(t->mem, t->L.size < 64 ? t->L.size : 64); im->up_fence = vka_fence_last() + 1;
        if (!im->snap) im->snap = malloc(256); if (im->snap) memcpy(im->snap, t->mem, t->L.size < 256 ? t->L.size : 256); }
}
static void upload_fill(vka_img *im, const tex_t *t, VkCommandBuffer cb) {   // the same without tracking (ST_FILL)
    img_band_clear(im);
    uint8_t *c = im->vpool ? NULL : gw_content(t->mem, t->L.size, &im->gw_seen);
    if (!c && !im->vpool) c = unmapped_content(t);
    au_take(im, c ? c : t->mem, t->L.size);
    if (c) { tex_t tc = *t; tc.mem = c; upload(im, &tc, cb); free(c); g_gw_over++; } else upload(im, t, cb);
}
// A linear 2D texture of one level and layer whose pages the CPU wrote between byte lo and hi of its storage: only those rows again (Donkey Kong Bananza's glyph cache,
// 1024x8192 R8: the whole 8 MB was deswizzled and copied each time a glyph was rasterized into it). 0 = not such a texture (the caller uploads all of it)
static int upload_rows_tracked(vka_img *im, const tex_t *t, VkCommandBuffer cb, size_t lo, size_t hi) {
    const nvn_texdesc *d = &t->d; const vka_fmt *f = &im->f;
    if (!(im->is_video || (d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET))) || im->levels > 1 || im->layers > 1 || im->depth > 1 || f->kind >= 3) return 0;
    uint32_t bx = (im->w + f->bw - 1) / f->bw, by = (im->h + f->bh - 1) / f->bh; size_t pitch = (size_t)bx * f->bpb, st = im->d.stride ? im->d.stride : d->stride ? d->stride : pitch;
    if (st < pitch) return 0;
    uint32_t r0 = (uint32_t)(lo / st), r1 = (uint32_t)((hi + st - 1) / st); if (r1 > by) r1 = by;
    if (r0 >= r1) r0 = 0, r1 = by;
    im->stamp = nvn_dirty_now(); nvn_dirty_protect(t->mem, t->L.size);   // stamp, protect, then read (upload_tracked)
    img_edges_take(im);
    au_take(im, t->mem, t->L.size);   // (the rows outside lo..hi were the storage's already)
    vka_span s; if (!vka_scratch(pitch * (r1 - r0), 16, &s)) return 1;
    for (uint32_t y = r0; y < r1; y++) memcpy(s.ptr + (size_t)(y - r0) * pitch, t->mem + (size_t)y * st, pitch);
    uint32_t y0 = r0 * f->bh, y1 = r1 * f->bh > im->h ? im->h : r1 * f->bh;
    VkBufferImageCopy c = {s.off, bx * f->bw, (r1 - r0) * f->bh, {im->aspect, 0, 0, 1}, {0, (int32_t)y0, 0}, {im->w, y1 - y0, 1}};
    vk.vkCmdCopyBufferToImage(cb, s.buf, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
    g_rows_up += pitch * (r1 - r0);
    return 1;
}
// A dense block-linear 2D texture whose pages the CPU wrote since im->stamp (old): only the bands (one row of GOB blocks, one range of the storage) with a written page
// (within lo..hi) are deswizzled and copied, runs of them through scratch memory, as upload_sparse_parts does. Splatoon Raiders keeps an 8192x8192 BC5 texture (85.3 MiB with its levels)
// in memory beside data the CPU writes every frame: the whole texture was deswizzled and copied 9-10 times a frame (850 MB, 255 ms) for a few 64 KiB blocks. DM_VK_BANDS=0 = whole
// texture again. 0 = not such a texture, or content the GPU has pending writes over (the caller uploads all of it)
static int upload_bands_tracked(vka_img *im, const tex_t *t, VkCommandBuffer cb, size_t lo, size_t hi, uint64_t old) {
    const nvn_texdesc *d = &t->d; const vka_fmt *f = &im->f;
    if (!VKA_ENV("DM_VK_BANDS", 1) || im->vpool || im->m.z || im->is_video || vka_nan_on() || f->kind >= 3 || d->target == NVN_TEXTURE_TARGET_3D || im->depth > 1 ||
        (d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)) || im->L.size < (1u << 20)) return 0;
    uint64_t seen; uint8_t *c = gw_content(t->mem, t->L.size, &seen);
    if (c) { free(c); return 0; }
    if ((c = unmapped_content(t))) { free(c); return 0; }
    im->gw_seen = seen;
    im->stamp = nvn_dirty_now(); nvn_dirty_protect(t->mem, t->L.size);   // stamp, protect, then read (upload_tracked)
    img_edges_take(im);
    // (2026-12-13, build 600: default 0, was 1 from build 590) Off with DM_DIRTY_FAULT_RUN_KB back at 1,024 KiB, the streamed ground in Ocarina of Time's Hyrule Field
    // stopped drawing smeared patches as Link walked (AYN Thor Max); the two were tested together, and skipping a changed band on a matching hash is the one that can
    // leave stale content in an image
    int use_hash = VKA_ENV("DM_VK_BANDS_HASH", 0) != 0, fresh_hash = 0;
    if (use_hash) {
        uint32_t total_bands = 0;
        for (uint32_t lv = 0; lv < im->levels; lv++) {
            uint32_t h = im->h >> lv ? im->h >> lv : 1, by = (h + f->bh - 1) / f->bh, tl = lv + im->base;
            uint32_t band_rows = by; uint64_t band_bytes = 0;
            if (nvn_deswizzle_block_rows(d, tl) != (int)by || nvn_deswizzle_bands(d, tl, &band_rows, &band_bytes)) band_rows = by, band_bytes = 0;
            uint32_t nb = band_bytes ? (by + band_rows - 1) / band_rows : 1;
            total_bands += nb * im->layers;
        }
        if (total_bands > 0 && total_bands <= 4096) {
            if (!im->band_h || im->nband_h != total_bands) {
                uint64_t *nh = realloc(im->band_h, (size_t)total_bands * sizeof *nh);
                if (nh) { im->band_h = nh; im->nband_h = total_bands; fresh_hash = 1; } else { img_band_clear(im); use_hash = 0; }
            }
        } else { img_band_clear(im); use_hash = 0; }
    } else img_band_clear(im);
    uint64_t up = 0, skipped_bands = 0, skipped_bytes = 0; uint32_t bidx = 0;
    uint8_t *bst = NULL; uint32_t bst_cap = 0;
    for (uint32_t lv = 0; lv < im->levels; lv++) {
        uint32_t w = im->w >> lv ? im->w >> lv : 1, h = im->h >> lv ? im->h >> lv : 1;
        uint32_t bx = (w + f->bw - 1) / f->bw, by = (h + f->bh - 1) / f->bh; size_t pitch = (size_t)bx * f->bpb;
        uint32_t tl = lv + im->base;   // (the texture's level: image level lv is texture level lv + base, a soft texture's)
        uint32_t band_rows = by; uint64_t band_bytes = 0;
        if (nvn_deswizzle_block_rows(d, tl) != (int)by || nvn_deswizzle_bands(d, tl, &band_rows, &band_bytes)) band_rows = by, band_bytes = 0;
        uint32_t nb = band_bytes ? (by + band_rows - 1) / band_rows : 1;
        if (im->mixed >> lv & 1) { bidx += nb * im->layers; continue; }
        for (uint32_t ly = 0; ly < im->layers; ly++, bidx += nb) {
            uint64_t off, len; sub_range(d, &im->L, tl, ly, &off, &len);
            if (!len || (!fresh_hash && (off + len <= lo || off >= hi))) continue;
            if (bst_cap < nb) { free(bst); bst_cap = nb; if (!(bst = malloc(bst_cap))) { bst_cap = 0; img_band_clear(im); return 0; } }
            int any = 0;
            for (uint32_t k = 0; k < nb; k++) {
                uint64_t bo = band_bytes ? (uint64_t)k * band_bytes : 0, bl = band_bytes ? (bo < len ? (len - bo < band_bytes ? len - bo : band_bytes) : 0) : len;
                if (!bl) { bst[k] = 0; continue; }
                if (off + bo + bl <= lo || off + bo >= hi) {
                    if (fresh_hash && use_hash) im->band_h[bidx + k] = ft_hash((uintptr_t)(t->mem + off + bo), (uintptr_t)(t->mem + off + bo + bl));
                    bst[k] = 0; continue;
                }
                bst[k] = nvn_dirty_since_span(im->span, t->mem + off + bo, bl, old);
                if (use_hash) {
                    if (fresh_hash) im->band_h[bidx + k] = ft_hash((uintptr_t)(t->mem + off + bo), (uintptr_t)(t->mem + off + bo + bl));
                    else if (bst[k]) {
                        uint64_t bh = ft_hash((uintptr_t)(t->mem + off + bo), (uintptr_t)(t->mem + off + bo + bl));
                        if (bh == im->band_h[bidx + k]) { bst[k] = 0; skipped_bands++; skipped_bytes += bl; }
                        else im->band_h[bidx + k] = bh;
                    }
                }
                any |= bst[k];
            }
            if (!any) continue;
            for (uint32_t k = 0, k1; k < nb; k = k1) {
                k1 = k + 1;
                if (!bst[k]) continue;
                size_t maxrun = 16u << 20; if (maxrun < (size_t)band_rows * pitch) maxrun = (size_t)band_rows * pitch;
                while (k1 < nb && (size_t)(k1 + 1 - k) * band_rows * pitch <= maxrun && bst[k1]) k1++;
                if (!band_bytes) k1 = nb;
                uint32_t y0 = k * band_rows, y1 = k1 * band_rows < by ? k1 * band_rows : by;
                size_t sz = (size_t)(y1 - y0) * pitch;
                vka_span s; if (!vka_scratch(sz, 16, &s)) { free(bst); img_band_clear(im); return 0; }
                if (nvn_deswizzle_rows(d, tl, ly, t->mem, s.ptr - (size_t)y0 * pitch, pitch, y0, y1)) {
                    VRED_ONCE("texture serial %llu format %#x target %d: no CPU deswizzle", (unsigned long long)t->serial, d->format, d->target); free(bst); img_band_clear(im); return 0; }
                uint32_t py0 = y0 * f->bh, py1 = y1 * f->bh > h ? h : y1 * f->bh;
                VkBufferImageCopy cp = {s.off, bx * f->bw, (y1 - y0) * f->bh, {im->aspect, lv, ly, 1}, {0, (int32_t)py0, 0}, {w, py1 - py0, 1}};
                vk.vkCmdCopyBufferToImage(cb, s.buf, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &cp);
                up += sz;
                if (!(cb = vka_up_point(cb))) { free(bst); img_band_clear(im); return 0; }
            }
        }
    }
    free(bst);
    if (skipped_bands) {
        static uint64_t g_bh_skips, g_bh_bytes, g_bh_calls;
        g_bh_skips += skipped_bands; g_bh_bytes += skipped_bytes; g_bh_calls++;
        if (g_bh_calls <= 4 || !(g_bh_calls & (g_bh_calls - 1)))
            VLOG("band hash (DM_VK_BANDS_HASH): skipped %llu unchanged bands (%.1f MiB saved over %llu checks)",
                 (unsigned long long)g_bh_skips, g_bh_bytes / 1048576.0, (unsigned long long)g_bh_calls);
    }
    atomic_fetch_add_explicit(&g_up_bytes, up, memory_order_relaxed);
    au_take(im, t->mem, t->L.size);   // (the bands left alone are taken as the storage's: the audit sees a write the tracking missed entirely, not a changed band it skipped)
    return up ? 1 : 2;
}
// A zero texel block: zeros, except ASTC, whose all-zero block is a reserved mode (the error colour): a void-extent block of colour (0, 0, 0, 0) there
static int is_astc(VkFormat v) { return v >= VK_FORMAT_ASTC_4x4_UNORM_BLOCK && v <= VK_FORMAT_ASTC_12x12_SRGB_BLOCK; }
static const uint8_t k_astc_zero[16] = {0xFC, 0xFD, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF};
static void astc_zero_blocks(uint8_t *p, size_t n) {   // the zeros of unmapped pages, as zero texels
    for (size_t i = 0; i + 16 <= n; i += 16) { uint64_t a, b; memcpy(&a, p + i, 8); memcpy(&b, p + i + 8, 8); if (!(a | b)) memcpy(p + i, k_astc_zero, 16); }
}
// Zero texels without staging: a buffer of zero blocks (first half) and of ASTC's zero blocks (second half), the source of every unmapped part of a sparse texture
enum { ZHALF = 2 << 20 };
static VkBuffer g_zbuf; static int g_zstate;   // 0 not tried, 1 made, -1 failed
static int zero_src(void) {
    if (g_zstate) return g_zstate > 0;
    g_zstate = -1;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = 2 * ZHALF, .usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT};
    VkBuffer b; VkDeviceMemory m = VK_NULL_HANDLE; void *p = NULL;
    if (vk.vkCreateBuffer(V.dev, &bi, NULL, &b)) return 0;
    VkMemoryRequirements mr; vk.vkGetBufferMemoryRequirements(V.dev, b, &mr);
    uint32_t t = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = t};
    if (t == UINT32_MAX || vk.vkAllocateMemory(V.dev, &ai, NULL, &m) || vk.vkBindBufferMemory(V.dev, b, m, 0) || vk.vkMapMemory(V.dev, m, 0, VK_WHOLE_SIZE, 0, &p)) {
        VRED("zero texel buffer not made: unmapped parts of sparse textures go through scratch memory"); if (m) vk.vkFreeMemory(V.dev, m, NULL); vk.vkDestroyBuffer(V.dev, b, NULL); return 0; }
    memset(p, 0, ZHALF);
    for (size_t k = 0; k < ZHALF; k += 16) memcpy((uint8_t *)p + ZHALF + k, k_astc_zero, 16);
    vk.vkUnmapMemory(V.dev, m);
    g_zbuf = b; g_zstate = 1; return 1;
}
// Block rows [y0, y1) of image level i, layer ly (w x h texels, bx blocks a row, pitch bytes a row) as zero texels from the zero buffer: 0 = not done (no buffer, or a row wider
// than it), the caller zeroes them through scratch memory
static int zero_rows(vka_img *im, VkCommandBuffer cb, uint32_t i, uint32_t ly, uint32_t w, uint32_t h, uint32_t bx, size_t pitch, uint32_t y0, uint32_t y1) {
    const vka_fmt *f = &im->f; uint32_t per = (uint32_t)(ZHALF / pitch);
    if (!per || !zero_src()) return 0;
    VkBufferImageCopy rg[64]; uint32_t n = 0;
    for (uint32_t y = y0; y < y1; y += per) {
        uint32_t ye = y + per < y1 ? y + per : y1, py0 = y * f->bh, py1 = ye * f->bh > h ? h : ye * f->bh;
        rg[n++] = (VkBufferImageCopy){is_astc(f->vk) ? ZHALF : 0, bx * f->bw, 0, {im->aspect, i, ly, 1}, {0, (int32_t)py0, 0}, {w, py1 - py0, 1}};
        if (n == 64) { vk.vkCmdCopyBufferToImage(cb, g_zbuf, im->img, VK_IMAGE_LAYOUT_GENERAL, n, rg); n = 0; }
    }
    if (n) vk.vkCmdCopyBufferToImage(cb, g_zbuf, im->img, VK_IMAGE_LAYOUT_GENERAL, n, rg);
    return 1;
}
// Tiles across image level i of a sparse residency image (its tile width in texels from the format's granularity)
static uint32_t rs_ntx(const vka_img *im, uint32_t i) { uint32_t w = im->w >> i ? im->w >> i : 1; return (w + im->rs_tw - 1) / im->rs_tw; }
// Image level i is bound tile by tile, and its bands are its rows of 64 KB tiles (one band = one tile high, tiles across x 64 KB): 1. A tiled level whose bands are not that
// shape (never seen) has all its tiles bound and is uploaded as a dense one
static int res_level(vka_img *im, uint32_t i, uint32_t band_rows, uint64_t band_bytes) {
    if (!im->rs || i >= vks_tiled(im->rs)) return 0;
    uint32_t ntx = rs_ntx(im, i), h = im->h >> i ? im->h >> i : 1, nty = (h + im->rs_th - 1) / im->rs_th;
    if (band_rows * im->f.bh == im->rs_th && band_bytes == (uint64_t)ntx * 0x10000) return 1;
    VRED_ONCE("sparse texture serial %llu level %u: bands of %u block rows / %llu bytes are not rows of %ux%u tiles: the level is bound whole", (unsigned long long)im->serial, i + im->base,
              band_rows, (unsigned long long)band_bytes, im->rs_tw, im->rs_th);
    for (uint32_t ly = 0; ly < im->layers; ly++) for (uint32_t ty = 0; ty < nty; ty++) for (uint32_t tx = 0; tx < ntx; tx++) vks_tile(im->rs, i, ly, tx, ty, 1);
    return 0;
}
// The bound tiles of bands [k, k1) of image level i, layer ly from staging s (rows from block row y0 at pitch): one copy region per run of bound tiles in a band
static void copy_bound(vka_img *im, VkCommandBuffer cb, const vka_span *s, uint32_t i, uint32_t ly, uint32_t w, uint32_t h, size_t pitch, uint32_t band_rows, uint32_t k, uint32_t k1, uint32_t y0) {
    const vka_fmt *f = &im->f; uint32_t ntx = rs_ntx(im, i), bx = (w + f->bw - 1) / f->bw;
    VkBufferImageCopy rg[32]; uint32_t n = 0;
    for (uint32_t kk = k; kk < k1; kk++) {
        uint32_t r0 = kk * band_rows, py0 = r0 * f->bh; if (py0 >= h) break;
        uint32_t py1 = (r0 + band_rows) * f->bh > h ? h : (r0 + band_rows) * f->bh;
        for (uint32_t tx = 0, t1; tx < ntx; tx = t1 + 1) {
            for (t1 = tx; t1 < ntx && vks_tile_bound(im->rs, i, ly, t1, kk); t1++) {}
            if (t1 == tx) continue;
            uint32_t px0 = tx * im->rs_tw, px1 = t1 * im->rs_tw > w ? w : t1 * im->rs_tw;
            rg[n++] = (VkBufferImageCopy){s->off + (VkDeviceSize)(r0 - y0) * pitch + (VkDeviceSize)(px0 / f->bw) * f->bpb, bx * f->bw, (py1 - py0 + f->bh - 1) / f->bh * f->bh,
                                          {im->aspect, i, ly, 1}, {(int32_t)px0, (int32_t)py0, 0}, {px1 - px0, py1 - py0, 1}};
            if (n == 32) { vk.vkCmdCopyBufferToImage(cb, s->buf, im->img, VK_IMAGE_LAYOUT_GENERAL, n, rg); n = 0; }
        }
    }
    if (n) vk.vkCmdCopyBufferToImage(cb, s->buf, im->img, VK_IMAGE_LAYOUT_GENERAL, n, rg);
}
// Levels and layers of a sparse texture's image whose pages or mappings changed since (gen, stamp), or all of them, gathered from the page table and deswizzled by bands:
// a band is one row of GOB blocks (8 << block height block rows), which is one range of the storage. Bands with nothing mapped are zero texels from the zero buffer, bands that
// did not change (all = 0) are left alone, and runs of mapped bands go through scratch memory of at most 16 MiB a run, gathered from the page table (unmapped pages of a
// band as zero texels): the staging is about what is mapped, never a whole level (Mario Kart World 1.8.0's 6144x6144 RGBA8 array levels, 144 MiB each, have about half of
// their pages mapped at boot, and its 8192x8192 x68 arrays' levels a few MiB in all). 3D textures go by whole levels, as before. Each run is a point where the upload
// batch may go to the queue (vka_up_point)
static void upload_sparse_parts(vka_img *im, VkCommandBuffer cb, uint64_t gen, uint64_t stamp, int all, int bind_only) {
    const nvn_texdesc *d = &im->d; const vka_fmt *f = &im->f; uint64_t mem = (uint64_t)(uintptr_t)im->mem;
    uint8_t *part = NULL, *bst = NULL; uint64_t cap = 0, up = 0, mapped = 0, zeroed = 0; unsigned nsub = 0, nzero = 0; uint32_t bst_cap = 0;
    int is3d = d->target == NVN_TEXTURE_TARGET_3D;
    for (uint32_t i = 0; i < im->levels && cb; i++) {
        uint32_t lv = i + im->base, w = im->w >> i ? im->w >> i : 1, h = im->h >> i ? im->h >> i : 1;
        uint32_t bx = (w + f->bw - 1) / f->bw, by = (h + f->bh - 1) / f->bh;
        size_t pitch = (size_t)bx * f->bpb;
        // Bands: block rows and storage bytes of each (a 3D level: one band of all of it)
        uint32_t band_rows = by; uint64_t band_bytes = 0;
        if (is3d || nvn_deswizzle_block_rows(d, lv) != (int)by || nvn_deswizzle_bands(d, lv, &band_rows, &band_bytes)) band_rows = by, band_bytes = 0;
        for (uint32_t ly = 0; ly < im->layers && cb; ly++) {
            uint64_t off, len; sub_range(d, &im->L, lv, ly, &off, &len);
            if (!len || (!all && !nvn_sparse_since(im->vpool, mem + off, len, gen, stamp))) continue;
            uint32_t nb = band_bytes ? (by + band_rows - 1) / band_rows : 1;
            // Band k: 0 = left alone, 1 = zero texels, 2 = from the page table
            #define BAND_OFF(k) ((uint64_t)(k) * band_bytes)
            #define BAND_LEN(k) (band_bytes ? (BAND_OFF(k) < len ? (len - BAND_OFF(k) < band_bytes ? len - BAND_OFF(k) : band_bytes) : 0) : len)
            // (a band is redone only when it changed: unmapped since the last upload counts, so a run never mixes changed and unchanged bands)
            #define BAND_CHANGED(k) (all || nvn_sparse_since(im->vpool, mem + off + BAND_OFF(k), BAND_LEN(k), gen, stamp))
            #define BAND_STATE(k) (!BAND_LEN(k) ? all : !BAND_CHANGED(k) ? 0 : nvn_sparse_any(im->vpool, mem + off + BAND_OFF(k), BAND_LEN(k)) ? 2 : 1)
            int any = 0;
            // A sparse residency image's tiled level (vka_sparse.c): a band is one row of 64 KB tiles. Each changed tile is bound when a page of it is mapped and unbound when
            // none is; a band with a bound tile is gathered (2) and only its bound tiles copied, the rest is left alone (0: unbound tiles read 0, no zero texels)
            int rt = res_level(im, i, band_rows, band_bytes);
            if (bind_only && !rt) continue;   // (a GPU-written image's levels past the tiled ones are bound whole, vks_new; their content is the GPU's)
            if (bst_cap < nb) { free(bst); bst_cap = nb; if (!(bst = malloc(bst_cap))) { bst_cap = 0; VRED("sparse texture serial %llu: band states not allocated", (unsigned long long)im->serial); goto out; } }
            for (uint32_t k = 0; k < nb; k++) {
                if (!rt) { bst[k] = (uint8_t)BAND_STATE(k); continue; }
                int b2 = 0;
                if (BAND_CHANGED(k)) for (uint32_t tx = 0; tx < rs_ntx(im, i); tx++) {
                    uint64_t po = off + BAND_OFF(k) + (uint64_t)tx * 0x10000;
                    b2 |= vks_tile(im->rs, i, ly, tx, k, po < off + len && nvn_sparse_any(im->vpool, mem + po, 0x10000));
                }
                bst[k] = b2 ? 2 : 0;
            }
            if (bind_only) continue;
            for (uint32_t k = 0, k1; k < nb && cb; k = k1) {
                int st = bst[k]; k1 = k + 1;
                size_t maxrun = 16u << 20; if (maxrun < (size_t)band_rows * pitch) maxrun = (size_t)band_rows * pitch;
                while (k1 < nb && (size_t)(k1 + 1 - k) * band_rows * pitch <= maxrun && bst[k1] == st) k1++;
                if (!band_bytes) k1 = nb;
                uint32_t y0 = k * band_rows, y1 = k1 * band_rows < by ? k1 * band_rows : by;
                if (!st) continue;
                any = 1;
                size_t sz = (size_t)(y1 - y0) * pitch * (is3d ? (im->depth >> i ? im->depth >> i : 1) : 1);
                if (st == 1 && !is3d && zero_rows(im, cb, i, ly, w, h, bx, pitch, y0, y1)) { zeroed += sz; continue; }
                vka_span s; if (!vka_scratch(sz, 16, &s)) { VRED("sparse texture serial %llu: no scratch memory for level %u layer %u (%zu bytes)", (unsigned long long)im->serial, lv, ly, sz); goto out; }
                if (st == 1) { if (is_astc(f->vk)) for (size_t q = 0; q + 16 <= sz; q += 16) memcpy(s.ptr + q, k_astc_zero, 16); else memset(s.ptr, 0, sz); zeroed += sz; }
                else {
                    uint64_t so = off + BAND_OFF(k), sl = band_bytes ? BAND_OFF(k1) - BAND_OFF(k) : len;
                    if (so + sl > off + len) sl = off + len - so;
                    if (sl > cap) { free(part); cap = sl; if (!(part = malloc(cap))) { VRED("sparse texture serial %llu: copy of %llu bytes not allocated", (unsigned long long)im->serial, (unsigned long long)sl); goto out; } }
                    mapped += sl - nvn_sparse_copy(im->vpool, part, mem + so, sl);
                    if (is_astc(f->vk)) astc_zero_blocks(part, sl);
                    // the deswizzler reads level lv of layer ly at its offset in the whole storage, and writes row y at y * pitch: part holds just this run's bytes
                    if (nvn_deswizzle_rows(d, lv, ly, (const uint8_t *)((uintptr_t)part - (uintptr_t)so), s.ptr - (size_t)y0 * pitch, pitch, y0, y1)) {
                        VRED_ONCE("texture serial %llu format %#x target %d: no CPU deswizzle", (unsigned long long)im->serial, d->format, d->target); goto out; }
                    up += sz;
                }
                uint32_t py0 = y0 * f->bh, py1 = y1 * f->bh > h ? h : y1 * f->bh;
                uint32_t dz = is3d ? (im->depth >> i ? im->depth >> i : 1) : 1;
                VkBufferImageCopy c = {s.off, bx * f->bw, (y1 - y0) * f->bh, {im->aspect, i, ly, 1}, {0, (int32_t)py0, 0}, {w, py1 - py0, dz}};
                if (rt) copy_bound(im, cb, &s, i, ly, w, h, pitch, band_rows, k, k1, y0);   // only the bound tiles (an unbound one takes no write)
                else vk.vkCmdCopyBufferToImage(cb, s.buf, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
                cb = vka_up_point(cb);
            }
            #undef BAND_STATE
            #undef BAND_CHANGED
            #undef BAND_LEN
            #undef BAND_OFF
            nsub += any; if (any && !nvn_sparse_any(im->vpool, mem + off, len)) nzero++;
        }
    }
out:
    free(part); free(bst);
    static _Atomic int nl; if (nsub && atomic_fetch_add(&nl, 1) < 64)
        VLOG("sparse texture serial %llu %ux%u layers %u levels %u+%u of %u format %#x: %u levels x layers uploaded (%u with nothing mapped), %.1f MiB through staging, %.1f MiB of zero texels, %.1f MiB of pages mapped behind them%s",
             (unsigned long long)im->serial, im->d.width, im->d.height, im->layers, im->base, im->levels, im->base + im->levels, d->format, nsub, nzero, up / 1048576.0, zeroed / 1048576.0, mapped / 1048576.0, all ? "" : " (changed since the last upload)");
}
static void upload_sparse(vka_img *im, VkCommandBuffer cb, int all) {   // generation and stamp, protect the physical pages behind it, then read (nvn_mtl.m pkg_upload)
    uint64_t gen = im->vgen, stamp = im->stamp;
    im->vgen = nvn_sparse_gen(); im->stamp = nvn_dirty_now(); nvn_sparse_protect(im->vpool, (uint64_t)(uintptr_t)im->mem, im->L.size);
    upload_sparse_parts(im, cb, gen, stamp, all, 0);
}
// A GPU-written sparse texture's residency image (sparse_gpu): its tiles bound where pages are mapped and unbound where none is, nothing read (all: every tile; else those whose
// mappings changed since). Open: a tile bound again starts with what its memory slot held (the Switch keeps the physical page's content), not cleared
static void sparse_bind(vka_img *im, VkCommandBuffer cb, int all) {
    uint64_t gen = im->vgen, stamp = im->stamp;
    im->vgen = nvn_sparse_gen(); im->stamp = nvn_dirty_now();
    upload_sparse_parts(im, cb, gen, stamp, all, 1);
    static _Atomic int n; if (atomic_fetch_add(&n, 1) < 24)
        VLOG("sparse GPU-written texture serial %llu %ux%u layers %u levels %u format %#x: tiles bound %s, %.1f MiB bound of %.1f MiB of address space", (unsigned long long)im->serial, im->w, im->h, im->layers,
             im->levels, im->d.format, all ? "at its first use" : "again (its mappings changed)", vks_img_bytes(im->rs) / 1048576.0, im->va / 1048576.0);
}
static void dirty(int **list, int *n, int *cap, uint8_t **flag, int nslots, int id);
static int *g_tdirty, g_ntd, g_tdcap; static uint8_t *g_tdflag;
typedef struct { tex_t t; view_t v; uint8_t has_v, img, light_prefetched, preloaded; uint32_t revision; uint64_t pgen; } treg_ent;   // preloaded: the texture preload took it (once a registration)   // pgen: the texture's pool's Initialize serial at registration (nvn_pool_live)
static treg_ent *g_treg; static int g_ntreg;   // indexed by host texture ID
// The image made again from texture level base (caller holds g_tmu): the old image, its memory and views go when the GPU is done with them, and the texture IDs that name it
// are written again at this submission (vka_tex_prepare); then everything is uploaded
static uint64_t g_rebase;
static unsigned redirty_ids(vka_img *im) {   // the texture IDs registered with im's texture, written again at this submission (caller holds g_tmu)
    unsigned nid = 0;
    for (int id = 1; id < g_ntreg; id++) { if (!g_treg[id].t.serial) continue; smap_ent *e = map_get(g_treg[id].t.serial); if (e && e->im == im) { dirty(&g_tdirty, &g_ntd, &g_tdcap, &g_tdflag, 1 << 20, id); nid++; } }
    return nid;
}
static int img_rebase(vka_img *im, uint32_t base, VkCommandBuffer cb) {
    tex_t t = {0}; t.serial = im->serial; t.d = im->d; t.L = im->L; t.mem = (uint8_t *)im->mem; t.pool = (pool_t *)im->vpool;   // (the pool: a sparse residency image again)
    if (im->usage & VK_IMAGE_USAGE_STORAGE_BIT) t.d.flags |= NVN_TEXTURE_FLAGS_IMAGE;   // (made with storage use, or upgraded to it: its storage use and learned formats stay)
    vka_img *n = img_create(&t, &im->f, base);
    if (!n) return 0;
    // Going finer but the address space (which still counts this image's own) did not take it: the image stays as it is, rather than one at a coarser level or dense
    // (and a sparse image is not swapped for a dense one from a finer level: a large memory jump when only the residency image was refused)
    if ((base < im->base && (n->base >= im->base || (im->rs && !n->rs))) || (n->base == im->base && n->levels == im->levels && !!n->rs == !!im->rs)) {
        int floored = base < im->base;
        uint64_t need = n->bneed > im->va ? n->bneed : im->va + 1;   // (a start finer than im->base asks for more than im itself: n's ask may be of a coarser level)
        if (n->dcap) im->dcap = 1;   // (its dense images are capped: sparse_refresh does not make this one again)
        g_img_bytes -= n->bytes; img_destroy(n);
        if (floored) { im->bfloor = im->base; im->bneed = need; }   // (tried again once what the finer level asked for is free)
        return 0;
    }
    vka_img *old = calloc(1, sizeof *old);
    if (!old) { g_img_bytes -= n->bytes; img_destroy(n); return 0; }
    old->img = im->img; old->m = im->m; old->views = im->views; old->rs = im->rs; old->va = im->va;
    uint32_t ob = im->base, ol = im->levels; uint64_t obytes = im->bytes;
    g_img_bytes -= im->bytes;
    im->img = n->img; im->m = n->m; im->views = NULL; im->usage = n->usage; im->cflags = n->cflags; im->nvf = n->nvf; memcpy(im->vf, n->vf, sizeof im->vf); im->w = n->w; im->h = n->h; im->levels = n->levels; im->base = n->base; im->bytes = n->bytes; im->fl = n->fl;
    im->rs = n->rs; im->va = n->va; im->rs_tw = n->rs_tw; im->rs_th = n->rs_th; im->bfloor = n->bfloor; im->bneed = n->bneed; im->dcap = n->dcap;   // (old's address space, still counted, goes back
                                                                                                                           // at its img_destroy: a finer start is tried again once enough is free)
    img_band_clear(im);
    free(n);
    vka_after(vka_fence_last() + 1, img_destroy, old);
    vka_img_barrier(cb, im->img, im->aspect, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    unsigned nid = redirty_ids(im);
    if (g_rebase++ < 32) VLOG("sparse texture serial %llu %ux%u format %#x: levels %u+%u → %u+%u (%.1f → %.1f MiB of image memory, %u texture IDs written again)", (unsigned long long)im->serial, im->d.width, im->d.height,
                              im->d.format, ob, ol, im->base, im->levels, obytes / 1048576.0, im->bytes / 1048576.0, nid);
    return 1;
}
// A sparse texture whose pages or mappings changed: its finest mapped level moved finer, or two or more levels coarser, → made again; else the changed parts uploaded
static void sparse_refresh(vka_img *im, VkCommandBuffer cb) {
    uint32_t vmin, b = sparse_base(im->vpool, im->mem, &im->d, &im->L, &vmin);
    if (b < im->bfloor && vks_va_free() < im->bneed) b = im->bfloor;   // (levels left out for the sparse address space; tried again once what the finer level asked for is free: a
                                                                          // rebase counts the old image's address space until it goes, vka_after, and a finer start must fit beside the current image)
    if (im->dcap && !im->rs) { uint32_t bd = dense_floor(&im->d, &im->L, b); if (bd > b) b = bd; }   // (a dense image under DM_VK_SPARSE_DENSE_MB: no rebase to a start the cap moves back)
    if (vmin != im->vmin) {   // the views start elsewhere: the texture IDs that name it are written again
        if (g_rebase < 32) VLOG("sparse texture serial %llu %ux%u format %#x: sampled from level %u (was %u)", (unsigned long long)im->serial, im->d.width, im->d.height, im->d.format, vmin, im->vmin);
        im->vmin = vmin; redirty_ids(im);
    }
    // A new image (rebase): its barrier and its whole upload in the upload batch when cb is the replay's (nothing recorded before reads the new image)
    if (im->d.target != NVN_TEXTURE_TARGET_3D && (b < im->base || b >= im->base + 2)) {
        VkCommandBuffer ucb = cb && cb == vka_rp_cb() && vka_up_on() ? vka_up_begin() : VK_NULL_HANDLE;
        int made = img_rebase(im, b, ucb ? ucb : cb);
        if (made) upload_sparse(im, ucb ? ucb : cb, 1);
        if (ucb) vka_up_end();
        if (made) return;
    }
    upload_sparse(im, cb, 0);
}
// ---------- Large images (diagnostic, DM_VK_BIGIMG_MB) ----------
// For each image of at least DM_VK_BIGIMG_MB (default 64; memrun-style runs set 16): its first GPU write (vka_img_written_at: frame and site), the draws that bound it for sampling
// (id_view), and the other textures found over its storage (a texture of the same storage and shape shares the image, same_shape; one of another shape or format gets an image
// of its own, so content drawn through one is not in the other). The ctl stats add the largest ones the GPU has not written (vka_tex_big_stats). Caller holds g_tmu
static uint64_t big_min(void) { double mb = VKA_ENVF("DM_VK_BIGIMG_MB", 64.0); return mb > 0 ? (uint64_t)(mb * 1048576.0) : UINT64_MAX; }
static int ranges_meet(const uint8_t *a, uint64_t an, const uint8_t *b, uint64_t bn) { return a && b && a < b + bn && b < a + an; }
static void ovl_add(vka_img *big, uint64_t serial) { if (big->novl < 4) big->ovl[big->novl] = serial; big->novl++; }
static void big_note(vka_img *im, const tex_t *t) {   // a new image of texture t
    uint64_t mn = big_min(); static _Atomic int nl;
    if (!t->mem || mn == UINT64_MAX) return;
    for (int i = 0; i < g_nbig; i++) { vka_img *b = g_big[i];
        if (b == im || !ranges_meet(b->mem, b->L.size, t->mem, t->L.size)) continue;
        ovl_add(b, t->serial);
        if (atomic_fetch_add(&nl, 1) < 32) VLOG("large image serial %llu (%ux%u format %#x, storage %p+%#llx): texture serial %llu %ux%ux%u layers %u format %#x flags %#x target %d over its storage (%p+%#llx), an image of its own%s",
            (unsigned long long)b->serial, b->w, b->h, b->d.format, (const void *)b->mem, (unsigned long long)b->L.size, (unsigned long long)t->serial, t->d.width, t->d.height, t->d.depth, t->L.layers,
            t->d.format, t->d.flags, t->d.target, (const void *)t->mem, (unsigned long long)t->L.size, im->m.z ? " (zero-shared)" : ""); }
    if (im->m.size < mn) return;
    for (int i = 0; i < g_nlive; i++) { vka_img *o = g_live[i];
        if (o == im || !ranges_meet(o->mem, o->L.size, t->mem, t->L.size)) continue;
        ovl_add(im, o->serial);
        if (atomic_fetch_add(&nl, 1) < 32) VLOG("large image serial %llu (%ux%u format %#x, storage %p+%#llx): made over the storage of texture serial %llu %ux%u format %#x flags %#x (%p+%#llx, %s)",
            (unsigned long long)im->serial, im->w, im->h, im->d.format, (const void *)t->mem, (unsigned long long)t->L.size, (unsigned long long)o->serial, o->w, o->h, o->d.format, o->d.flags,
            (const void *)o->mem, (unsigned long long)o->L.size, o->gpu_owned ? "GPU-written" : "not GPU-written"); }
    if (g_nbig < 64) g_big[g_nbig++] = im;
}
static void big_share(vka_img *im, const tex_t *t) {   // texture t shares im (same storage and shape)
    if (im->m.size < big_min() || t->serial == im->serial) return;
    ovl_add(im, t->serial);
    static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16) VLOG("large image serial %llu (%ux%u format %#x): texture serial %llu (format %#x) of the same storage and shape shares it", (unsigned long long)im->serial,
                                                                  im->w, im->h, im->d.format, (unsigned long long)t->serial, t->d.format);
}
void vka_tex_big_stats(char *b, size_t n) {
    uint64_t mn = big_min(); if (n) b[0] = 0;
    if (mn == UINT64_MAX || !n) return;
    pthread_mutex_lock(&g_tmu);
    vka_img *top[8]; int nt = 0, all = 0;
    for (int i = 0; i < g_nlive; i++) { vka_img *im = g_live[i];
        if (im->gpu_owned || im->mode != ST_ZERO || im->from_mem || im->m.size < mn) continue;
        all++;
        int k = nt < 8 ? nt++ : 8; if (k == 8) { if (im->m.size <= top[7]->m.size) continue; k = 7; }
        while (k > 0 && top[k - 1]->m.size < im->m.size) { top[k] = top[k - 1]; k--; }
        top[k] = im; }
    size_t l = (size_t)snprintf(b, n, "large images the GPU has not written: %d", all);
    for (int i = 0; i < nt && l < n; i++) { vka_img *im = top[i];
        l += (size_t)snprintf(b + l, n - l, "; serial %llu %ux%u format %#x %.0f MiB%s, sampled by %u draws, %d refs, %u other textures over its storage", (unsigned long long)im->serial, im->w, im->h, im->d.format,
                              im->m.size / 1048576.0, im->m.z ? " zero-shared" : "", im->nsamp, im->refs, im->novl);
        for (uint32_t k = 0; k < im->novl && k < 4 && l < n; k++) { smap_ent *e = map_get(im->ovl[k]);
            l += (size_t)snprintf(b + l, n - l, "%s%llu%s", k ? " " : " (", (unsigned long long)im->ovl[k], !e || !e->im ? "?" : e->im == im ? "=" : e->im->gpu_owned ? "W" : "-"); }
        if (im->novl && l < n) l += (size_t)snprintf(b + l, n - l, ")"); }
    pthread_mutex_unlock(&g_tmu);
}

// ---------- Zero-shared images ----------
// A large image whose content is the GPU's (ST_ZERO: render targets, copy destinations, shader images) holds zeros until the GPU first writes it, and many engines make such
// targets long before they draw into them, or never: Mario Kart World 1.8.0 keeps four 16384² R8 terrain targets (341 MiB each, flags SPARSE | COMPRESSIBLE, no sparse
// residency for 8-bit formats on the Adreno 840) and about 300 MB of other cleared images that its scene never writes. On the Switch such a texture costs only its pool
// storage. So a new image of at least DM_VK_ZSHARE_MB (default 4; NVN storage bytes) that is dense, single-sampled, not 3D, not block-compressed, not linear and not a display
// texture, made with ST_ZERO content, is created with VK_IMAGE_CREATE_ALIAS_BIT and bound at offset 0 of one zeroed allocation per identical create info (vka_imgmem.c
// vka_imem_bind_zero; Vulkan's "Memory Aliasing": images of identical create info with ALIAS_BIT bound at the same offset read the memory alike). Each image's first use clears
// it to zero behind a full barrier as before (zeros onto zeros, which also sets that image's layout and the driver's compression metadata). Before its first write (vka_tex_own:
// an attachment at render-pass begin, a clear, a copy or blit destination, a buffer-to-image copy, a shader image, a CPU re-upload) it gets memory of its own (img_own): a new
// image of the same texture, cleared to zero in the upload batch (nothing recorded before reads it), swapped in place as img_storage_upgrade does (every serial and view that
// shares it follows; the recording memo and the texture IDs that name it are made again), the old one destroyed after the submission, or once its holders let it go.
// A write that comes without it is logged [RED] (vka_img_written_at). DM_VK_ZSHARE=0 (live: images made from then on): every image has memory of its own, as before
static uint64_t g_zown;
// A depth / stencil image's first content (its zero clear at its first use, img_first_use, or with the memory of its own a zero-shared one gets, img_own) is recorded into
// the submission being recorded when no pass is open there, not into the upload batch: a clear has no staging for the batch to retire. On Turnip (Adreno 840, Mainline
// Turnip v32) a depth image first cleared in the upload batch (another command buffer, earlier on the queue) and then cleared and drawn into with LRZ by a pass right after a
// pass over another depth target lost the device (docs/reference/rendering.md "Turnip hangs in the first 3D frame of a cold run"); with the clear in the pass's own command
// buffer it did not. No valid-usage rule of ours was found broken (queue order, a full barrier at the batch's end), so this is a workaround for the driver, whose cause is
// open; it holds for every driver. DM_VK_DS_FIRST_HERE=0 (live): through the upload batch, as before
static int ds_here(const vka_img *im, VkCommandBuffer cb) { return im->f.kind >= 3 && cb && cb == vka_rp_cb() && !vka_rp_is_open() && VKA_ENV("DM_VK_DS_FIRST_HERE", 1); }
static int img_own(vka_img *im, VkCommandBuffer cb) {   // caller holds g_tmu; 1 = im has memory of its own
    if (!im->m.z) return 1;
    tex_t t = {0}; t.serial = im->serial; t.mem = (uint8_t *)im->mem; t.d = im->d; t.L = im->L;
    if (im->usage & VK_IMAGE_USAGE_STORAGE_BIT) t.d.flags |= NVN_TEXTURE_FLAGS_IMAGE;   // (made with storage use, or upgraded to it)
    VkCommandBuffer ucb = !vka_scr_up && !ds_here(im, cb) && cb && cb == vka_rp_cb() && vka_up_on() ? vka_up_begin() : VK_NULL_HANDLE, rc = ucb ? ucb : cb;
    vka_img *n = rc ? img_create(&t, &im->f, im->base) : NULL;   // (g_zwant is 0: memory of its own)
    if (!n) { if (ucb) vka_up_end();
        static _Atomic int k; if (atomic_fetch_add(&k, 1) < 8) VRED("zero-shared image serial %llu %ux%u format %#x: no memory of its own (%.0f MiB%s): its writes go to the memory it shares", (unsigned long long)im->serial,
                                                                      im->w, im->h, im->d.format, im->m.size / 1048576.0, rc ? "" : ", no command buffer");
        return 0; }
    vka_img_barrier(rc, n->img, n->aspect, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    VkImageSubresourceRange rg = {n->aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    if (n->f.kind >= 3) { VkClearDepthStencilValue z = {0, 0}; vk.vkCmdClearDepthStencilImage(rc, n->img, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &rg); }
    else { VkClearColorValue z = {{0}}; vk.vkCmdClearColorImage(rc, n->img, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &rg); }
    vka_barrier(rc);
    if (ucb) vka_up_end();
    n->inited = 1;
    VkImage oi = im->img; vka_imem om = im->m; void *ov = im->views;
    im->img = n->img; im->m = n->m; im->views = NULL; im->usage = n->usage; im->bytes = n->bytes; im->fl = n->fl;
    n->img = oi; n->m = om; n->views = ov; n->bytes = 0;
    if (im->holds) { n->zold = im->zold; im->zold = n; }   // (a holder may read im->img unlocked: the old image stays until it lets go, vka_tex_drop)
    else vka_after(vka_fence_last() + 1, img_destroy, n);   // (after the submission being recorded, which may hold commands that read it)
    atomic_fetch_add_explicit(&g_tgen, 1, memory_order_release);
    unsigned nid = redirty_ids(im);
    vka_imem_zowned();
    if (g_zown++ < 16) VLOG("zero-shared image serial %llu %ux%u layers %u format %#x: memory of its own at its first write (%.1f MiB, frame %llu, %u texture IDs written again)", (unsigned long long)im->serial,
                            im->w, im->h, im->layers, im->d.format, im->bytes / 1048576.0, (unsigned long long)vka_frame(), nid);
    return 2;   // (2: im->img was swapped; rewrite_pool_slots_now)
}
static void rewrite_pool_slots_now(vka_img *im);
void vka_tex_own(vka_img *im, VkCommandBuffer cb) {
    if (!im || !im->m.z) return;   // (m.z changes on the recording thread only)
    if (!vka_up_on() && cb && cb == vka_rp_cb() && vka_rp_is_open()) vka_rp_end();   // (no upload batch: the clear goes into cb, outside a pass)
    pthread_mutex_lock(&g_tmu);
    int r = img_own(im, cb);
    if (r == 2) im->holds++;
    pthread_mutex_unlock(&g_tmu);
    if (r == 2) { rewrite_pool_slots_now(im); pthread_mutex_lock(&g_tmu); im_unhold_locked(im); pthread_mutex_unlock(&g_tmu); }
}

// Adreno's low-resolution depth (LRZ) across depth buffers, after nx2android's Vulkan backend: its driver applied the LRZ of the depth buffer used before in the binning of
// later passes on other depth images and culled whole triangles (Xenoblade Chronicles 3's cloud dome, 13 Sentinels' checkerboard of stale bins there). A transfer write into
// the image a pass switches away from drops it; a one-texel read before a pass that loads its depth drops a stale one of its own. vka_draw.c rp_begin calls this before a
// pass with a depth image when DM_VK_LRZ_TOUCH=1 (experimental, live, default 0: no game here is shown to need it yet). The image switched away from is kept to this
// submission (its last fence), so the copy never meets a freed image
static void lrz_copy(VkCommandBuffer cb, vka_img *im, int write) {
    if (!im || !im->img || !(im->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) || im->samples > 1) return;   // (a multisampled image cannot be copied to a buffer)
    vka_span s; if (!vka_scratch(16, 16, &s)) return;
    VkBufferImageCopy c = {s.off, 0, 0, {VK_IMAGE_ASPECT_DEPTH_BIT, 0, 0, 1}, {0, 0, 0}, {1, 1, 1}};
    vka_barrier(cb); vk.vkCmdCopyImageToBuffer(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, s.buf, 1, &c); vka_barrier(cb);
    if (write) { vk.vkCmdCopyBufferToImage(cb, s.buf, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &c); vka_barrier(cb); }   // the same texel back: unchanged
}
void vka_lrz_touch(VkCommandBuffer cb, vka_img *cur, int loads) {
    vka_img *prev = NULL;
    pthread_mutex_lock(&g_tmu);
    if (g_lrz_prev && g_lrz_prev != cur) { prev = g_lrz_prev; uint64_t f = vka_fence_last() + 1; if (prev->last_fence < f) prev->last_fence = f; }
    g_lrz_prev = cur;
    pthread_mutex_unlock(&g_tmu);
    if (prev) lrz_copy(cb, prev, 1);
    if (loads) lrz_copy(cb, cur, 0);
}

// ---------- Soft textures (vka_soft.h; profile tex_soft) ----------
// How many of the finest levels a soft texture leaves out: DM_VK_TEX_SOFT_LEVELS (live, 1 by default, 2 with RAM saver Strong, DM_VK_RAM_SAVER=2; 1 to 3), leaving at least two levels. Each level out quarters what
// is left: 1 keeps a quarter of the texture, 2 a sixteenth. For a game whose textures in use alone overrun memory (Mario Kart World on a 12 GB device: 3.9 GB of images in use)
static uint32_t soft_levels(uint32_t levels) {
    uint32_t n = (uint32_t)VKA_ENV("DM_VK_TEX_SOFT_LEVELS", VKA_ENV("DM_VK_RAM_SAVER", 0) >= 2 ? 2 : 1); if (n < 1) n = 1; if (n > 3) n = 3;
    return levels > 2 && n > levels - 2 ? levels - 2 : n;
}
static uint32_t d_levels_of(const tex_t *t) { return t->d.levels ? (uint32_t)t->d.levels : 1; }
// A large block-compressed texture from the game's files (vksoft_candidate, with content from its storage: ST_TRACK / ST_FILL) is an image from texture level 1 (img_create's
// base, the mechanism a sparse texture's left-out levels use): uploads deswizzle texture level image level + base (upload_, upload_mt), views, render targets and copies map
// texture levels through vka_img_lv / vksoft_view, and a view of level 0 starts at level 1 while a copy of level 0 is skipped. What the game sees differently: softer texels
// where level 0 would be sampled, and a size query, an explicit level of detail or a texel fetch with a level in a shader sees the image's numbering (one level lower, half
// the size), as for sparse textures. A copy out of a soft texture, or into its level 0, makes it whole first (soft_harden: a new image from level 0, uploaded from its
// storage, swapped in place as img_own does), and its storage stays whole for every texture made over it from then on. Ported from plumber-racer-2 (MIT, copyright seedds:
// nvn_mtl.m tex_soft, tex_soft_level, soft_harden). Not ported: tex_soft_release / soft_sweep, which give the guest pages only level 0 holds back to the system. On Android
// a texture's pool is placed Vulkan memory once the GPU has an address in it (vka_mem.c): one VkDeviceMemory, committed when allocated, mapped at the pool's address, so
// dropping those pages (madvise) frees nothing; releasing them would take splitting the pool's allocation (open). DM_VK_TEX_SOFT=0 / 1 overrides the profile (live: images made from then on)
static int soft_on(void) {
    // RAM saver (DM_VK_RAM_SAVER) turns it on for a game whose profile does not forbid it (ram_saver_soft off); DM_VK_TEX_SOFT=0 / 1 still wins
    int on = VKA_ENV("DM_VK_TEX_SOFT", DM_GAME_TEX_SOFT || (DM_GAME_RAM_SAVER_SOFT && VKA_ENV("DM_VK_RAM_SAVER", 0))) != 0;
    static _Atomic int logged; if (on && !atomic_exchange(&logged, 1)) VLOG("soft textures: large block-compressed textures from the game's files kept without their finest level (profile tex_soft; DM_VK_TEX_SOFT=0 turns it off)");
    return on;
}
static int soft_want(const tex_t *t, const vka_fmt *f, int mode) {   // caller holds g_tmu
    if (mode != ST_TRACK && mode != ST_FILL) return 0;
    const nvn_texdesc *d = &t->d;
    vksoft_tex c = {(uint32_t)d->width, (uint32_t)d->height, (uint32_t)d->levels, d->samples > 1 ? (uint32_t)d->samples : 1, f->bw, t->has_layout, t->mem != NULL,
                    d->target == NVN_TEXTURE_TARGET_2D || d->target == NVN_TEXTURE_TARGET_2D_ARRAY, t->pool && pool_sparse(t->pool),
                    (d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)) != 0};
    return f->kind < 3 && vksoft_candidate(&c) && !vksoft_has(&g_soft_hard, (uint64_t)(uintptr_t)t->mem) && soft_on();
}
static void soft_line(char *b, size_t n) {   // caller holds g_tmu
    snprintf(b, n, "soft textures: %llu now without their finest level, %.1f MiB of storage left out of their images (%llu made, %llu made whole again: the game copied from them)",
             (unsigned long long)g_soft_n, g_soft_bytes / 1048576.0, (unsigned long long)g_soft_made, (unsigned long long)g_soft_whole);
}
static void soft_note(vka_img *im, const tex_t *t) {   // a new soft image (caller holds g_tmu)
    if (!im->base) return;   // (img_create_ starts it at 0 when it could not; DM_VK_TEX_SOFT_LEVELS may start it at 2 or 3)
    im->soft = 1; im->soft_saved = vksoft_saved(nvn_tex_level_offset(&t->d, im->base ? im->base : 1), im->layers);
    g_soft_n++; g_soft_bytes += im->soft_saved; g_soft_made++;
    if (g_soft_made <= 4) VLOG("soft texture serial %llu %ux%u layers %u levels %u format %#x: an image of its levels %u-%u (%.1f MiB of storage left out)", (unsigned long long)t->serial,
                               t->d.width, t->d.height, im->layers, t->d.levels, t->d.format, im->base, t->d.levels - 1, im->soft_saved / 1048576.0);
    if (!(g_soft_made & (g_soft_made - 1)) || !(g_soft_made % 1024)) { char b[300]; soft_line(b, sizeof b); VLOG("%s", b); }   // (1, 2, 4, ... and every 1024th; the ctl stats print it too)
}
void vka_tex_soft_stats(char *b, size_t n) { pthread_mutex_lock(&g_tmu); soft_line(b, n); pthread_mutex_unlock(&g_tmu); }

// ---------- Where the image memory goes (diagnostic, the ctl stats) ----------
// The live images by content and by why the cache keeps them (vktl_evictable's reasons), and the largest ones: for a game whose images in use overrun memory (Mario Kart World,
// 3.9 GB on a 12 GB device) this says which lever helps - smaller texture assets (soft textures, compressed or resized), render targets (resolution), or images kept by a rule
static int g_psi_shrink;    // the pressure policy is pressed past its shrink mark at the last update: GPU-written images may go too (vktl_evictable)
static int g_img_pinned;    // DM_VK_IMG_LIMIT_MB replaces the measured byte limit
// The texture cache's switches (vka_texlimit.h): DM_VK_IMG_RESERVE_MB picks the RAM reserve's rule, DM_VK_IMG_PSI the pressure policy, and the three marks its thresholds
static vktl_cfg img_cfg(void) {
    vktl_cfg c = vktl_cfg_default();
    c.mb = VKA_ENV("DM_VK_IMG_RESERVE_MB", 0);
    c.psi = VKA_ENV("DM_VK_IMG_PSI", 1);
    c.hold = VKA_ENVF("DM_VK_IMG_PSI_HOLD", VKTL_PSI_HOLD);
    c.ease = VKA_ENVF("DM_VK_IMG_PSI_EASE", VKTL_PSI_EASE);
    c.shrink = VKA_ENVF("DM_VK_IMG_PSI_SHRINK", VKTL_PSI_SHRINK);
    c.saver = VKA_ENV("DM_VK_RAM_SAVER", 0);
    return vktl_cfg_check(c);   // (vktl_cfg_check: a hold mark at or under the ease mark flaps, so the defaults fill in for it)
}
enum { IK_GPU, IK_ZERO_SHARED, IK_BC, IK_RAW, IK_SPARSE, IK_CLEARED, IK_N };
static const char *const ik_name[IK_N] = {"GPU-written", "zero-shared, not yet written", "from storage, block-compressed", "from storage, uncompressed", "sparse", "cleared, never written"};
enum { IR_HELD, IR_NEW, IR_FENCE, IR_RECENT, IR_WS, IR_GPU_GRACE, IR_EVICTABLE, IR_N };
static const char *const ir_name[IR_N] = {"held", "never used", "GPU not done", "used in the last 2 frames", "in the working set", "GPU-written, kept", "evictable"};
static int img_kind(const vka_img *im) {
    if (im->gpu_owned) return IK_GPU;
    if (im->m.z) return IK_ZERO_SHARED;
    if (im->mode == ST_SPARSE || im->rs) return IK_SPARSE;
    if (im->mode == ST_TRACK || im->mode == ST_FILL) return im->f.bw > 1 ? IK_BC : IK_RAW;
    return IK_CLEARED;
}
// Whether the prune would skip this image for the working set, with the switches in force: what makes IR_WS (vktl_skip_ws, the same predicate the prune loop calls)
static int ws_kept(uint64_t cur, uint64_t last) { vktl_cfg c = img_cfg(); return vktl_skip_ws(&c, cur, last); }
static int img_keep_reason(const vka_img *im, uint64_t cur, uint64_t done, int ws) {   // ws: vktl_skip_ws says this image is the working set
    if (im->holds) return IR_HELD;
    if (!im->last_frame || cur <= im->last_frame) return IR_NEW;
    if (im->last_fence && done < im->last_fence) return IR_FENCE;
    uint64_t age = cur - im->last_frame;
    if (age < VKTL_KEEP_FRAMES) return IR_RECENT;
    if (ws) return IR_WS;
    if (im->gpu_owned && !(g_psi_shrink && age >= VKTL_GPU_FRAMES)) return IR_GPU_GRACE;
    return IR_EVICTABLE;
}
void vka_tex_kind_log(void) {
    pthread_mutex_lock(&g_tmu);
    uint64_t cur = vka_frame(), done = vka_done(), kb[IK_N] = {0}, rb[IR_N] = {0}, kr[IK_N][IR_N] = {{0}}, soft_b = 0, bc_big = 0;
    int kn[IK_N] = {0}, rn[IR_N] = {0}, soft_n = 0;
    enum { TOP = 16 }; vka_img *top[TOP]; int nt = 0;
    for (int i = 0; i < g_nlive; i++) {
        vka_img *im = g_live[i]; int k = img_kind(im), r = img_keep_reason(im, cur, done, ws_kept(cur, im->last_frame));
        kb[k] += im->bytes; kn[k]++; rb[r] += im->bytes; rn[r]++; kr[k][r] += im->bytes;
        if (im->soft) { soft_n++; soft_b += im->bytes; } else if (k == IK_BC && im->bytes >= 4 * 1048576ull) bc_big += im->bytes;
        int j = nt < TOP ? nt++ : TOP; if (j == TOP) { if (im->bytes <= top[TOP - 1]->bytes) continue; j = TOP - 1; }
        while (j > 0 && top[j - 1]->bytes < im->bytes) { top[j] = top[j - 1]; j--; }
        top[j] = im;
    }
    char b[1600]; size_t l = (size_t)snprintf(b, sizeof b, "ctl: images by content, frame %llu:", (unsigned long long)cur);
    for (int k = 0; k < IK_N && l < sizeof b; k++) {
        if (!kn[k]) continue;
        l += (size_t)snprintf(b + l, sizeof b - l, " %s %.0f MiB (%d;", ik_name[k], kb[k] / 1048576.0, kn[k]);
        for (int r = 0; r < IR_N && l < sizeof b; r++) if (kr[k][r]) l += (size_t)snprintf(b + l, sizeof b - l, " %s %.0f", ir_name[r], kr[k][r] / 1048576.0);
        if (l < sizeof b) l += (size_t)snprintf(b + l, sizeof b - l, ");");
    }
    VLOG("%s", b);
    l = (size_t)snprintf(b, sizeof b, "ctl: images by why they stay:");
    for (int r = 0; r < IR_N && l < sizeof b; r++) l += (size_t)snprintf(b + l, sizeof b - l, " %s %.0f MiB (%d);", ir_name[r], rb[r] / 1048576.0, rn[r]);
    if (l < sizeof b) snprintf(b + l, sizeof b - l, " soft textures %.0f MiB (%d); block-compressed from storage, 4 MiB or more and not soft, %.0f MiB", soft_b / 1048576.0, soft_n, bc_big / 1048576.0);
    VLOG("%s", b);
    for (int i = 0; i < nt; i++) {
        vka_img *im = top[i];
        VLOG("ctl: image %d: serial %llu %ux%ux%u layers %u levels %u (from %u) format %#x vk %d samples %u, %.1f MiB, %s, %s (last used %lld frames ago), %d holds, sampled by %u draws%s%s",
             i + 1, (unsigned long long)im->serial, im->w, im->h, im->depth, im->layers, im->levels, im->base, im->d.format, (int)im->f.vk, im->samples, im->bytes / 1048576.0,
             ik_name[img_kind(im)], ir_name[img_keep_reason(im, cur, done, ws_kept(cur, im->last_frame))], im->last_frame ? (long long)(cur - im->last_frame) : -1LL, im->holds, im->nsamp,
             im->soft ? ", soft" : "", im->is_video ? ", video" : "");
    }
    pthread_mutex_unlock(&g_tmu);
}
// The image of a soft texture made again from level 0 and uploaded whole from its storage, swapped in place (every serial and view that shares it follows; the texture IDs
// that name it are written again); the old image goes after the submission being recorded, or once its holders let it go. Caller holds nvn_pool_use and g_tmu; 1 = whole
static int soft_harden(vka_img *im, VkCommandBuffer cb, const char *why) {
    if (!im->soft) return 1;
    vksoft_add(&g_soft_hard, (uint64_t)(uintptr_t)im->mem);   // (textures made over this storage from now on are whole)
    if (img_pool_dead(im)) { static _Atomic int k; if (atomic_fetch_add(&k, 1) < 4) VRED("soft texture serial %llu %ux%u format %#x: %s, but its pool was finalized: its finest level cannot be read again (that copy of it is skipped)",
                                                                                   (unsigned long long)im->serial, im->d.width, im->d.height, im->d.format, why); return 0; }
    tex_t t = {0}; t.serial = im->serial; t.mem = (uint8_t *)im->mem; t.d = im->d; t.L = im->L;
    VkCommandBuffer ucb = !vka_scr_up && cb && cb == vka_rp_cb() && vka_up_on() ? vka_up_begin() : VK_NULL_HANDLE, rc = ucb ? ucb : cb;
    vka_img *n = rc ? img_create(&t, &im->f, 0) : NULL;
    if (!n) { if (ucb) vka_up_end();
        static _Atomic int k; if (atomic_fetch_add(&k, 1) < 4) VRED("soft texture serial %llu %ux%u format %#x: %s, but no whole image was made%s: its finest level stays out (that copy of it is skipped)",
                                                                  (unsigned long long)im->serial, im->d.width, im->d.height, im->d.format, why, rc ? "" : " (no command buffer)");
        return 0; }
    if (im->gpu_owned) { static _Atomic int k; if (atomic_fetch_add(&k, 1) < 4) VRED("soft texture serial %llu: %s after the GPU wrote it: made whole from its storage, which does not hold those writes (open)", (unsigned long long)im->serial, why); }
    VkImage oi = im->img; vka_imem om = im->m; void *ov = im->views; uint64_t ob = im->bytes; uint32_t ow = im->w, oh = im->h;
    im->img = n->img; im->m = n->m; im->views = NULL; im->usage = n->usage; im->bytes = n->bytes; im->w = n->w; im->h = n->h; im->levels = n->levels; im->base = 0;
    im->cflags = n->cflags; im->nvf = n->nvf; memcpy(im->vf, n->vf, sizeof im->vf); im->fl = n->fl; im->pool_fit = n->pool_fit;   // (the new image's format list, as img_storage_upgrade takes it)
    n->img = oi; n->m = om; n->views = ov; n->bytes = 0; g_img_bytes -= ob;
    if (im->holds) { n->zold = im->zold; im->zold = n; }   // (a holder may read im->img unlocked: the old image stays until it lets go, vka_tex_drop)
    else vka_after(vka_fence_last() + 1, img_destroy, n);   // (after the submission being recorded, which may hold commands that read it)
    im->soft = 0; g_soft_n--; g_soft_bytes -= im->soft_saved; g_soft_whole++;
    img_band_clear(im);
    atomic_fetch_add_explicit(&g_tgen, 1, memory_order_release);
    unsigned nid = redirty_ids(im);
    vka_img_barrier(rc, im->img, im->aspect, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    if (im->track) upload_tracked(im, &t, rc, 0); else upload_fill(im, &t, rc);
    VkCommandBuffer ec = vka_up_cur(rc); if (ec) vka_barrier(ec);
    if (ucb) { vka_up_point(vka_up_cur(ucb)); vka_up_end(); }
    if (g_soft_whole <= 4 || !(g_soft_whole & (g_soft_whole - 1)))
        VLOG("soft texture serial %llu %ux%u layers %u format %#x: %s: made whole (%ux%u → %ux%u, %.1f → %.1f MiB, %u texture IDs written again; %llu so far)", (unsigned long long)im->serial,
             im->d.width, im->d.height, im->layers, im->d.format, why, ow, oh, im->w, im->h, ob / 1048576.0, im->bytes / 1048576.0, nid, (unsigned long long)g_soft_whole);
    return 1;
}
void vka_tex_soft_copy(vka_img *im, int dst_level, VkCommandBuffer cb) {
    if (!im || !im->soft || dst_level > 0) return;   // (soft changes on the recording thread only; a copy into level 1 or coarser goes into the image's levels: vka_img_lv)
    if (!vka_up_on() && cb && cb == vka_rp_cb() && vka_rp_is_open()) vka_rp_end();   // (no upload batch: the upload goes into cb, outside a pass)
    nvn_pool_use(1); pthread_mutex_lock(&g_tmu);   // (the upload reads guest storage: no pool is finalized under it; taken before g_tmu, as vka_tex_prepare does)
    soft_harden(im, cb, dst_level < 0 ? "the game copies from it" : "the game copies into its finest level");
    pthread_mutex_unlock(&g_tmu); nvn_pool_use(0);
}

// Queue read-ahead while Vulkan creates the image. Sparse storage is accessed through its
// page table, and render targets cleared on the GPU have no initial texture data to read.
static void tex_read_ahead(const tex_t *t, int mode, int soft) {
    if ((mode != ST_TRACK && mode != ST_FILL) || !t->mem ||
        (t->pool && pool_sparse(t->pool)) || !VKA_ENV("DM_VK_TEX_WILLNEED", 1)) return;
    size_t offset = soft ? nvn_tex_level_offset(&t->d, 1) : 0;
    long pagesize = sysconf(_SC_PAGESIZE);
    if (pagesize <= 0 || offset >= t->L.size) return;
    uintptr_t mask = (uintptr_t)pagesize - 1;
    uintptr_t address = ((uintptr_t)t->mem + offset) & ~mask;
    uintptr_t end = ((uintptr_t)t->mem + t->L.size + mask) & ~mask;
    enum { READ_AHEAD_BYTES = 128 << 10 };
    while (address < end) {
        size_t len = end - address < READ_AHEAD_BYTES ? end - address : READ_AHEAD_BYTES;
        madvise((void *)address, len, MADV_WILLNEED);
        address += len;
    }
}
// The content a new image of t starts with (storage_mode), decided before the image is made (vka_tex_get: a zero-shared image is made only for ST_ZERO)
static int first_mode(const tex_t *t, const vka_fmt *f, int cpu) {
    int samples = t->d.samples > 1 ? t->d.samples : 1, vpool = t->pool && pool_sparse(t->pool);
    uint64_t seen; uint8_t *c = samples == 1 && t->mem && !vpool ? gw_content(t->mem, t->L.size, &seen) : NULL;   // the content the mode's "holds data" checks look at
    int mode = samples == 1 ? storage_mode(t, c ? c : t->mem, f, cpu, g_first_sampled) : ST_ZERO;
    free(c);
    return mode;
}
static void img_first_use(vka_img *im, const tex_t *t, VkCommandBuffer cb, int mode) {
    vka_img_barrier(cb, im->img, im->aspect, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    im->inited = 1; im->first_fence = vka_exec_cur_fence();   // (its first content is recorded below, into this part or an upload batch sent before it: slot_late_locked)
    if (mode != ST_ZERO) im->from_mem = 1;
    im->mode = (uint8_t)mode;
    if (im->rs && mode == ST_ZERO && sparse_gpu(t, &im->f)) { im->vbind = 1; sparse_bind(im, cb, 1); }   // (a GPU-written sparse texture: its tiles bound before the clear below)
    // (an upload into the upload batch may send it and go on in the next one: vka_up_cur is where it ended; NULL: none could be begun after a GPU hang)
    if (mode == ST_TRACK) { im->track = 1; im->span = nvn_dirty_span(t->mem, t->L.size); upload_tracked(im, t, cb, 1); g_st_up[mode]++; if ((cb = vka_up_cur(cb))) vka_barrier(cb); return; }
    if (mode == ST_SPARSE) { im->vtrack = 1; upload_sparse(im, cb, 1); g_st_up[mode]++; if ((cb = vka_up_cur(cb))) vka_barrier(cb); return; }
    if (mode == ST_FILL) { upload_fill(im, t, cb); g_st_up[mode]++; if ((cb = vka_up_cur(cb))) vka_barrier(cb); return; }   // the copy before the draw or copy that reads it
    g_st_up[ST_ZERO]++;
    VkImageSubresourceRange rg = {im->aspect, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS};
    if (im->f.kind >= 3) { VkClearDepthStencilValue z = {0, 0}; vk.vkCmdClearDepthStencilImage(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &rg); }
    else if (!compressed(&im->f)) { VkClearColorValue z = {{0}}; vk.vkCmdClearColorImage(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, &z, 1, &rg); }
    else if (t->mem) { im->from_mem = 1; upload_fill(im, t, cb); cb = vka_up_cur(cb); }   // a compressed texture with no data yet: its storage (zeros) is a valid block pattern; Vulkan cannot clear it
    if (cb) vka_barrier(cb);
}

static void img_evict(vka_img *im, int mark_ids) {
    if (!im) return;
    if (mark_ids) redirty_ids(im);
    // (2.0.814) The cache lets go of its own references only, one per mapped serial. With the count forced to 1 the image went while another still had it (a queued region write)
    if (park_drop_locked(im)) return;   // (a parked image: no serial maps it)
    atomic_fetch_add_explicit(&g_tgen, 1, memory_order_release);
    vksm_release_image(&g_smap, im, unref_locked);
}
// The texture cache's limit (vka_texlimit.h): measured from the device every 60 frames (15 under memory pressure), or DM_VK_IMG_LIMIT_MB. Images over it are evicted least recently
// used first, never one used in this frame or the last, and never one of the working set (the scene's own images, which evicting only makes the next frames upload again); a working
// set larger than the limit stays (logged), as uploading it again every frame costs far more than the memory
static uint64_t g_img_lim, g_lim_frame, g_prune_dry, g_img_ws;   // g_img_ws: the working set at the last limit update (vktl_in ws_bytes)
static int g_img_fb_counted;
static int g_mem_emerg;
static uint64_t g_img_recent, g_img_avail;   // g_img_avail: MemAvailable at the last limit update (0: not read)
static vktl_psi g_psi;   // the pressure policy across updates (vktl_psi_update: hysteresis, so a spike does not flap the limit)
static uint64_t meminfo_kb(const char *buf, const char *key) { const char *p = strstr(buf, key); return p ? strtoull(p + strlen(key), NULL, 10) : 0; }
// /proc/pressure/memory: the share of the last 10 s that some (full: every) task stalled on memory, in percent (-1 = not known). Android's lmkd decides by these, not by MemAvailable
static void psi_read(double *some, double *full) {   // either may be NULL
    if (some) *some = -1;
    if (full) *full = -1;
    int fd = open("/proc/pressure/memory", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return;
    char b[256]; ssize_t n = read(fd, b, sizeof b - 1); close(fd);
    if (n <= 0) return;
    b[n] = 0;
    double sv = vktl_psi_field(b, VKTL_PSI_SOME), fv = vktl_psi_field(b, VKTL_PSI_FULL);
    if (some && sv >= 0.0) *some = sv;
    if (full && fv >= 0.0) *full = fv;
}
// The bytes of the images used in the last VKTL_WS_FRAMES frames: what the scene is drawing with, which evicting only makes it upload them again (vktl_pressure_limit)
static uint64_t img_used_bytes(uint64_t cur_frame, uint64_t window) {   // caller holds g_tmu: the images used in this frame or the `window` before it
    if (!cur_frame) return 0;
    uint64_t ws = 0;
    for (int i = 0; i < g_nlive; i++) {
        const vka_img *im = g_live[i];
        if (im->gstale) continue;   // overwritten by a newer GPU-written image: dead, not part of the working set
        if (vktl_trim_keep(window, cur_frame, im->last_frame)) ws += im->bytes;
    }
    return ws;
}
static uint64_t img_ws_bytes(uint64_t cur_frame) { return img_used_bytes(cur_frame, VKTL_WS_FRAMES); }
// The profile's low-RAM keys (vka_lowram.h): decided once, from MemTotal, which does not change. One line says whether they apply, for a profile that sets them
int vka_low_ram(void) {
    static _Atomic int on = -1;
    int r = atomic_load(&on);
    if (r >= 0) return r;
    int has = DM_GAME_LOW_RAM_PLACE_PART_MB || DM_GAME_LOW_RAM_IMG_CACHE_MAX_MB || DM_GAME_LOW_RAM_APP_POOL_MB, force = VKA_ENV("DM_VK_LOW_RAM", -1);
    uint64_t total = 0;
    if (has) {
        int fd = open("/proc/meminfo", O_RDONLY | O_CLOEXEC);
        if (fd >= 0) { char buf[2048]; ssize_t n = read(fd, buf, sizeof buf - 1); close(fd); if (n > 0) { buf[n] = 0; total = meminfo_kb(buf, "MemTotal:") << 10; } }
        vka_mc_adjust(&total, NULL, 0);   // (DM_MEM_CLASS_GB)
    }
    r = vklr_applies(has, total, force);
    int exp = -1;
    if (atomic_compare_exchange_strong(&on, &exp, r) && has)
        VLOG("low-RAM profile keys %s: MemTotal %.0f MiB%s (placed parts from %d MiB, image cache at most %d MiB, reported memory total %d MiB; DM_VK_LOW_RAM=0 / 1 overrides)", r ? "apply" : "do not apply",
             total / 1048576.0, force >= 0 ? (force ? ", DM_VK_LOW_RAM=1" : ", DM_VK_LOW_RAM=0") : total && total <= VKLR_MEM_TOTAL_MAX ? ", 12 GiB or less" : ", over 12 GiB",
             DM_GAME_LOW_RAM_PLACE_PART_MB, DM_GAME_LOW_RAM_IMG_CACHE_MAX_MB, DM_GAME_LOW_RAM_APP_POOL_MB);
    return atomic_load(&on);
}
int vka_low_ram_place_part_mb(void) { return DM_GAME_LOW_RAM_PLACE_PART_MB && vka_low_ram() ? DM_GAME_LOW_RAM_PLACE_PART_MB : 0; }
// Read by hle_svc.c at the SDK's start, before the Vulkan device: vka_low_ram needs only /proc/meminfo, the switches (vka_ctl.c, getenv until the control thread sets one) and LOG
int vka_low_ram_app_pool_mb(void) { return DM_GAME_LOW_RAM_APP_POOL_MB && vka_low_ram() ? DM_GAME_LOW_RAM_APP_POOL_MB : 0; }
// (2026-12-13) A use of an image gpu_stale_scan found covered by a newer GPU write (gcov_serial): the game reads it again, so its content matters. The first 32 are logged
// with the newer image's serial; the note is cleared. Callers hold g_tmu or are the recording thread (a racy read of two fields only decides a log line)
static void gcov_note(vka_img *im) {
    static _Atomic int n; if (atomic_fetch_add(&n, 1) < 32)
        VLOG("GPU-written image serial %llu %ux%u format %#x used again at frame %llu after serial %llu's GPU write over its storage at frame %llu: %s", (unsigned long long)im->serial, im->w, im->h,
             im->d.format, (unsigned long long)vka_frame(), (unsigned long long)im->gcov_serial, (unsigned long long)im->gcov_frame,
             VKA_ENV("DM_VK_IMG_GPU_STALE", 1) ? "its image was kept (not yet evicted)" : "its own content drawn (DM_VK_IMG_GPU_STALE=0)");
    im->gcov_serial = 0; im->gcov_frame = 0;
}
// GPU-written images whose storage another image's GPU write took over (DM_VK_IMG_GPU_STALE, live, default 1; 0: off). A GPU-written image is never evicted, since its
// content exists nowhere else; but when another image over the same guest storage (another shape or format of it, the game's render-target memory used again) is
// written by the GPU after it, and it has not been used since, the memory holds the newer image's bytes and this one's content is no longer what the game would read
// there: an eviction loses nothing the game can see, and the image is made again from the storage if the game uses its texture. Only when the newer image covers the
// older one's storage whole (build 493, vktl_covers): a page written over part of a larger image left the rest of it held only in that image. Ocarina of Time on the AYN Thor Max
// (build 437, 2026-11-28): the cache stayed over its 1024 MiB limit with 586-770 GPU-written images, 1.3-1.5 GB, after 10-20 minutes, against 72 images and 211 MiB
// in the first minute. Marked from scratch each scan (every 30 frames): a use, or a write of its own, clears it
static uint64_t g_gstale_n, g_gstale_b;   // (under g_tmu) the last scan's marked images and bytes
static int gw_cmp(const void *a, const void *b) { const vka_img *x = *(vka_img *const *)a, *y = *(vka_img *const *)b; return x->mem < y->mem ? -1 : x->mem > y->mem; }
static void gpu_stale_scan(uint64_t cur) {   // caller holds g_tmu
    static uint64_t last; static vka_img **g; static int gcap;
    uint64_t step = g_img_lim && g_img_bytes + vka_imem_zbytes() > g_img_lim ? 10 : 30;
    static uint64_t last_ns; uint64_t t = g_mem_emerg ? now_ns() : 0;
    if (cur < last + step && cur >= last && !(g_mem_emerg && cur > last && t - last_ns >= 1000000000ull)) return;
    last = cur; last_ns = t;
    int on = VKA_ENV("DM_VK_IMG_GPU_STALE", 1), n = 0;
    // (2026-12-13) The pairs are found with DM_VK_IMG_GPU_STALE=0 too (DM_VK_IMG_STALE_DIAG, read once, default 1; 0: not): the older image only records the newer one
    // (gcov_serial, gcov_frame), and a later use of it is logged (gcov_note). Ocarina of Time (build 598, AYN Thor Max): with the stale images evicted, a dirt path in Hyrule
    // Field drew as smeared cells; with them kept (=0) it drew right and a patch under the grass at Lon Lon Ranch drew black. Which images the game reads again after
    // another image's GPU write over their storage, and how the two differ, decides what the right content is
    static int diag = -1; if (diag < 0) diag = (int)VKA_ENV("DM_VK_IMG_STALE_DIAG", 1);
    if (gcap < g_nlive) { int cap = g_nlive + 256; vka_img **ng = realloc(g, (size_t)cap * sizeof *ng); if (!ng) return; g = ng; gcap = cap; }
    for (int i = 0; i < g_nlive; i++) { vka_img *im = g_live[i]; im->gstale = 0; if ((on || diag) && im->gpu_owned && !im->par && im->mem && im->L.size && !im->is_video) g[n++] = im; }
    g_gstale_n = g_gstale_b = 0;
    if ((!on && !diag) || n < 2) return;
    qsort(g, (size_t)n, sizeof *g, gw_cmp);
    for (int i = 0; i < n; i++) {
        const uint8_t *end = g[i]->mem + g[i]->L.size;
        for (int j = i + 1; j < n && g[j]->mem < end; j++) {   // [mem, mem + size) overlap: the older write is stale when not used since the newer one
            int st = vktl_gpu_stale(g[i]->wr_frame, g[i]->last_frame, g[j]->wr_frame, g[j]->last_frame);
            vka_img *o = st == 1 ? g[i] : st == 2 ? g[j] : NULL, *nw = st == 1 ? g[j] : g[i];
            if (o && !vktl_covers((uint64_t)(uintptr_t)nw->mem, nw->L.size, (uint64_t)(uintptr_t)o->mem, o->L.size)) o = NULL;   // (a newer write over part of it: not stale, vktl_covers)
            // Preserve small (<= 1 MiB) single-level 2D R32F depth-pyramid targets from stale eviction; games can sample them many frames after overlapping writes.
            if (o && o->f.vk == VK_FORMAT_R32_SFLOAT && o->levels == 1 && o->layers == 1 && o->depth == 1 && o->L.size <= VKTL_PARK_ONCE_MAX) o = NULL;
            if (o && diag && o->gcov_frame != nw->wr_frame) {
                o->gcov_serial = nw->serial; o->gcov_frame = nw->wr_frame;
                static _Atomic int np; if (atomic_fetch_add(&np, 1) < 24)
                    VLOG("GPU-written image serial %llu %ux%u layers %u levels %u format %#x (%llu bytes at +%#llx) unused since serial %llu %ux%u layers %u levels %u format %#x "
                         "(%llu bytes at +%#llx) was GPU-written over its storage at frame %llu (its own last write frame %llu, last use %llu)%s",
                         (unsigned long long)o->serial, o->w, o->h, o->layers, o->levels, o->d.format, (unsigned long long)o->L.size, (unsigned long long)((uintptr_t)o->mem & 0xffffffffull),
                         (unsigned long long)nw->serial, nw->w, nw->h, nw->layers, nw->levels, nw->d.format, (unsigned long long)nw->L.size, (unsigned long long)((uintptr_t)nw->mem & 0xffffffffull),
                         (unsigned long long)nw->wr_frame, (unsigned long long)o->wr_frame, (unsigned long long)o->last_frame, on ? ": stale, evictable (DM_VK_IMG_GPU_STALE)" : ": kept (DM_VK_IMG_GPU_STALE=0)");
            }
            if (o && on && !o->gstale) { o->gstale = 1; g_gstale_n++; g_gstale_b += o->bytes; }
        }
    }
}
// The `image cache pressure` line (DM_VK_IMG_DIAG seconds, 0 = off): the numbers the eviction policy decides on, and what it has cost so far. The `ctl stats` line prints the same
// state on demand, so a run needs this only to see it over time
static void img_diag(const vktl_in *in, uint64_t lim, uint64_t imgs, const vktl_cfg *c, int pressed) {   // caller holds g_tmu
    double secs = VKA_ENVF("DM_VK_IMG_DIAG", 0.0);
    if (secs <= 0) return;
    static uint64_t next; static uint64_t last_n, last_b, last_en, last_eb;
    uint64_t now = now_ns();
    if (now < next) return;
    next = now + (uint64_t)(secs * 1e9);
    double full = -1; if (c->psi) { double some = in->psi_some10; psi_read(&some, &full); }
    {   // the GPU-written images: never evicted unless stale (gpu_stale_scan); by the frames since their last use
        uint64_t cur = vka_frame(), b[4] = {0}; int k[4] = {0}, nn = 0; uint64_t tb = 0;
        for (int i = 0; i < g_nlive; i++) { const vka_img *im = g_live[i]; if (!im->gpu_owned) continue;
            uint64_t age = cur > im->last_frame ? cur - im->last_frame : 0; int a = age < 300 ? 0 : age < 1800 ? 1 : age < 7200 ? 2 : 3;
            b[a] += im->bytes; k[a]++; nn++; tb += im->bytes; }
        VLOG("image cache: GPU-written %d images, %.0f MiB; by their last use: under 300 frames %.0f MiB (%d), 300-1800 %.0f (%d), 1800-7200 %.0f (%d), older %.0f (%d); "
             "%llu stale (another image's GPU write over their storage since, DM_VK_IMG_GPU_STALE), %.0f MiB", nn, tb / 1048576.0, b[0] / 1048576.0, k[0], b[1] / 1048576.0, k[1],
             b[2] / 1048576.0, k[2], b[3] / 1048576.0, k[3], (unsigned long long)g_gstale_n, g_gstale_b / 1048576.0);
        // What the images are that no frame used for 90 frames and more: the largest groups of one format and size (GPU-written, or uploaded from storage), and how many of the
        // GPU-written had a newer image over their storage (img_dead_sweep_locked takes those), so a cache that stays large says why
        struct { uint32_t w, h, f; int gpu, n, newer; uint64_t b; } g[96]; int ng = 0; uint64_t ib[2] = {0}; int in_[2] = {0};
        for (int i = 0; i < g_nlive; i++) { const vka_img *im = g_live[i]; if (cur < im->last_frame + 90) continue;
            int gpu = !!im->gpu_owned, q = 0, newer = 0; ib[gpu] += im->bytes; in_[gpu]++;
            if (gpu && im->mem) { int lk; for (vka_img *o = live_first(im->mem, &lk); o && !newer; o = live_next(o, im->mem, &lk)) newer = o != im && o->last_frame > im->last_frame; }
            while (q < ng && !(g[q].w == im->w && g[q].h == im->h && g[q].f == im->d.format && g[q].gpu == gpu)) q++;
            if (q == ng) { if (ng == 96) continue; g[ng].w = im->w; g[ng].h = im->h; g[ng].f = im->d.format; g[ng].gpu = gpu; g[ng].n = g[ng].newer = 0; g[ng].b = 0; ng++; }
            g[q].n++; g[q].newer += newer; g[q].b += im->bytes; }
        char s[700]; size_t o = 0; s[0] = 0;
        for (int t = 0; t < 8 && o < sizeof s; t++) { int m = -1; for (int i = 0; i < ng; i++) if (g[i].b && (m < 0 || g[i].b > g[m].b)) m = i; if (m < 0) break;
            o += (size_t)snprintf(s + o, sizeof s - o, "%s %ux%u %#x %s x%d %.0f MiB", t ? "," : "", g[m].w, g[m].h, g[m].f, g[m].gpu ? "GPU" : "uploaded", g[m].n, g[m].b / 1048576.0);
            if (g[m].newer && o < sizeof s) o += (size_t)snprintf(s + o, sizeof s - o, " (%d with a newer one over them)", g[m].newer);
            g[m].b = 0; }
        VLOG("image cache: unused for 90 frames and more: GPU-written %.0f MiB (%d), uploaded %.0f MiB (%d); largest:%s", ib[1] / 1048576.0, in_[1], ib[0] / 1048576.0, in_[0], s);
    }
    VLOG("image cache pressure: limit %.0f MiB, images %.0f MiB (working set %.0f MiB in %d frames), MemAvailable %.0f MiB of %.0f MiB (reserve %.0f, %.0f MiB file-backed pools, %s), PSI some avg10 %.1f %% / full %.1f %%; %s; since the last line made %llu images (%.0f MiB), evicted %llu (%.0f MiB)",
         lim / 1048576.0, imgs / 1048576.0, in->ws_bytes / 1048576.0, VKTL_WS_FRAMES, in->mem_avail / 1048576.0, in->mem_total / 1048576.0, vktl_reserve(in->mem_total, c, pressed) / 1048576.0,
         in->fb_bytes / 1048576.0, vktl_fb_counted(in, c) ? "discounted" : "no discount",
         in->psi_some10 < 0 ? 0 : in->psi_some10, full < 0 ? 0 : full, !c->psi ? "pressure term off (DM_VK_IMG_PSI=0)" : pressed ? "under memory pressure: an eighth of RAM reserved, what is not the working set given back from the shrink mark" : "no memory pressure: the RAM rule",
         (unsigned long long)(g_img_made_n - last_n), (g_img_made_b - last_b) / 1048576.0, (unsigned long long)(g_img_evict_n - last_en), (g_img_evict_b - last_eb) / 1048576.0);
    { char ims[600]; vka_imem_stats(ims, sizeof ims); VLOG("%s", ims); }
    last_n = g_img_made_n; last_b = g_img_made_b; last_en = g_img_evict_n; last_eb = g_img_evict_b;
}
void vka_tex_cache_stats(char *b, size_t n) {   // the `ctl stats` line's texture-cache state (vka_ctl.c): the same numbers as img_diag, plus the counters since start
    vktl_cfg c = img_cfg();
    pthread_mutex_lock(&g_tmu);
    vktl_in in = {.img_bytes = g_img_bytes + vka_imem_zbytes(), .ws_bytes = g_img_ws};
    int fd = open("/proc/meminfo", O_RDONLY | O_CLOEXEC);
    if (fd >= 0) { char buf[2048]; ssize_t r = read(fd, buf, sizeof buf - 1); close(fd);
                   if (r > 0) { buf[r] = 0; in.mem_total = meminfo_kb(buf, "MemTotal:") << 10; in.mem_avail = meminfo_kb(buf, "MemAvailable:") << 10;
                                vka_mc_adjust(&in.mem_total, &in.mem_avail, 0); } }   // (DM_MEM_CLASS_GB)
    double full = -1; if (c.psi) psi_read(&in.psi_some10, &full);
    int pressed = g_psi.pressed;
    snprintf(b, n, "texture cache: limit %.0f MiB, images %.0f MiB in %d (working set %.0f MiB), MemAvailable %.0f of %.0f MiB (reserve %.0f, %s), PSI some avg10 %.1f %% / full %.1f %% (%s); made %llu images (%.0f MiB), evicted %llu (%.0f MiB)",
             g_img_lim / 1048576.0, in.img_bytes / 1048576.0, g_nlive, g_img_ws / 1048576.0, in.mem_avail / 1048576.0, in.mem_total / 1048576.0,
             vktl_reserve(in.mem_total, &c, pressed) / 1048576.0, c.mb > 0 ? "DM_VK_IMG_RESERVE_MB" : !c.psi ? "an eighth: no pressure term" : pressed ? "an eighth: under pressure" : "a 32nd: no pressure",
             in.psi_some10 < 0 ? 0 : in.psi_some10, full < 0 ? 0 : full, c.psi == 0 ? "pressure term off" : pressed ? "pressed" : "the RAM rule",
             (unsigned long long)g_img_made_n, g_img_made_b / 1048576.0, (unsigned long long)g_img_evict_n, g_img_evict_b / 1048576.0);
    pthread_mutex_unlock(&g_tmu);
}
static void img_limit_update(uint64_t cur_frame) {   // caller holds g_tmu
    vktl_cfg cfg = img_cfg();
    int env = VKA_ENV("DM_VK_IMG_LIMIT_MB", 0);
    g_img_pinned = env > 0;
    static uint64_t lim_ns; uint64_t lim_now = g_mem_emerg ? now_ns() : 0;   // (memory nearly out: once a second at least, however long the frames are)
    if (g_img_lim && cur_frame < g_lim_frame + (g_mem_emerg ? 10 : g_psi.pressed ? 15 : 60) && !(g_mem_emerg && cur_frame > g_lim_frame && lim_now - lim_ns >= 1000000000ull)) return;
    g_lim_frame = cur_frame; lim_ns = lim_now;
    uint64_t imgs = g_img_bytes + vka_imem_zbytes();
    gpu_stale_scan(cur_frame);   // exclude already-overwritten GPU images from working-set size before computing the limit
    vktl_in in = {.img_bytes = imgs, .ws_bytes = img_ws_bytes(cur_frame), .psi_some10 = -1};
    static int swap_rule = -1; if (swap_rule < 0) swap_rule = VKA_ENV("DM_VK_IMG_SWAP", 1);
    uint64_t sw_total = 0, sw_free = 0;
    if (env <= 0 || swap_rule) {
        int fd = open("/proc/meminfo", O_RDONLY | O_CLOEXEC);
        if (fd >= 0) { char buf[2048]; ssize_t n = read(fd, buf, sizeof buf - 1); close(fd);
                       if (n > 0) { buf[n] = 0; sw_total = meminfo_kb(buf, "SwapTotal:") << 10; sw_free = meminfo_kb(buf, "SwapFree:") << 10;
                                    if (env <= 0) { in.mem_total = meminfo_kb(buf, "MemTotal:") << 10; in.mem_avail = meminfo_kb(buf, "MemAvailable:") << 10;
                                                    vka_mc_adjust(&in.mem_total, &in.mem_avail, 0); } } }   // (DM_MEM_CLASS_GB)
    }
    if (env <= 0) {
        if (VKA_ENV("DM_VK_IMG_FB_AVAIL", 0)) in.fb_bytes = vka_fileback_bytes();
        if (vktl_fb_counted(&in, &cfg)) in.recent_bytes = img_used_bytes(cur_frame, VKTL_FB_KEEP_FRAMES);
        // Memory pressure (vktl_pressure_limit): /proc/pressure/memory, read before the limit so the reserve rule and the pressure term decide on the same state
        if (cfg.psi) psi_read(&in.psi_some10, NULL);
        uint32_t heap = V.local_type < V.memp.memoryTypeCount ? V.memp.memoryTypes[V.local_type].heapIndex : 0;
        if (heap < V.memp.memoryHeapCount) in.heap_size = V.memp.memoryHeaps[heap].size;
        static PFN_vkGetPhysicalDeviceMemoryProperties2 gmp2;
        if (V.mem_budget && !gmp2) gmp2 = (PFN_vkGetPhysicalDeviceMemoryProperties2)vk.vkGetInstanceProcAddr(V.inst, "vkGetPhysicalDeviceMemoryProperties2");
        if (V.mem_budget && gmp2 && heap < VK_MAX_MEMORY_HEAPS) {
            VkPhysicalDeviceMemoryBudgetPropertiesEXT bp = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_BUDGET_PROPERTIES_EXT};
            VkPhysicalDeviceMemoryProperties2 mp = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_MEMORY_PROPERTIES_2, .pNext = &bp};
            gmp2(V.pd, &mp); in.heap_budget = bp.heapBudget[heap]; in.heap_usage = bp.heapUsage[heap];
        }
    }
    if (env > 0) g_psi.pressed = 0;   // (DM_VK_IMG_LIMIT_MB replaces the limit: pressure is not measured, so its state must not stay pressed: 15-frame updates, no margin)
    int was = g_psi.pressed, pressed = env <= 0 ? vktl_psi_update(&g_psi, &cfg, in.psi_some10, in.mem_total, in.mem_avail) : 0;
    uint64_t lim = env > 0 ? (uint64_t)env << 20 : vktl_limit(&in, &cfg, pressed), old = g_img_lim;
    // The profile's low-RAM ceiling (low_ram_img_cache_max_mb, vka_lowram.h): on top of the measured limit, which still acts below it; DM_VK_IMG_LIMIT_MB replaces both
    uint64_t measured = lim, ceil_mb = env <= 0 && DM_GAME_LOW_RAM_IMG_CACHE_MAX_MB && vka_low_ram() ? DM_GAME_LOW_RAM_IMG_CACHE_MAX_MB : 0;
    lim = vklr_ceiling(lim, ceil_mb << 20);
    int cap_mb = env <= 0 ? VKA_ENV("DM_VK_IMG_TARGET_MAX_MB", 0) : 0;
    if (cap_mb > 0) lim = vktl_target_ceiling(lim, (uint64_t)cap_mb << 20, in.ws_bytes);
    // Swap past half used (vktl_swap_ceiling, DM_VK_IMG_SWAP, read once; default 1): on the measured limit and on DM_VK_IMG_LIMIT_MB's alike,
    // unless MemAvailable is comfortably above DM_VK_IMG_SWAP_AVAIL_MB with swap < 80 % and calm PSI (vktl_swap_skip).
    int swap_avail_mb = env <= 0 ? VKA_ENV("DM_VK_IMG_SWAP_AVAIL_MB", 0) : 0;
    if (swap_rule && sw_total && !vktl_swap_skip(in.mem_avail, swap_avail_mb > 0 ? (uint64_t)swap_avail_mb << 20 : 0, sw_total, sw_free, in.psi_some10)) {
        uint64_t cut = vktl_swap_ceiling(lim, sw_total, sw_free, in.ws_bytes);
        // A line when swap crosses half (not when the cut starts or ends: build 470 said "back under half used" at 3350 of 4096 MiB once the working set
        // held the limit up)
        static int was_over; static _Atomic int ns; int over = sw_free <= sw_total && sw_total - sw_free > sw_total / 2;
        if (over != was_over && atomic_fetch_add(&ns, 1) < 16)
            VLOG("image cache: swap %s half used (%.0f of %.0f MiB): limit %llu MiB%s", over ? "past" : "back under", (sw_total - sw_free) / 1048576.0, sw_total / 1048576.0,
                 (unsigned long long)(cut >> 20), !over ? "" : cut < lim ? " (DM_VK_IMG_SWAP=0: as measured or pinned)" : " (nothing to cut: the working set or the floor)");
        was_over = over; lim = cut;
    }
    // Open GPU-written target eviction when PSI crosses the shrink threshold, or when MemAvailable drops below DM_VK_IMG_GPU_AVAIL_MB.
    // With DM_VK_IMG_GPU_REDRAWN=1 (default), only idle targets that are redrawn repeatedly are eligible; one-shot GPU maps stay protected.
    int gpu_avail_mb = env <= 0 ? VKA_ENV("DM_VK_IMG_GPU_AVAIL_MB", 0) : 0;
    g_psi_shrink = env <= 0 && vktl_gpu_allow(&cfg, pressed, in.psi_some10, in.mem_avail, gpu_avail_mb > 0 ? (uint64_t)gpu_avail_mb << 20 : 0);
    // Self-protecting anti-freeze emergency floor (for 8 GiB handhelds / relaxed OOM policies like TG NO LIMIT):
    // when MemAvailable falls below 512 MiB, drop the cache ceiling below the normal 512 MiB floor down to
    // working-set + 64 MiB (min 192-256 MiB), allow idle GPU target eviction, poll every 10 frames, and purge freed
    // Scudo heap pages back to the kernel before physical + swap RAM can ever hit zero and hard-freeze the device.
    if (env <= 0 && in.mem_avail > 0 && in.mem_avail < 512 * VKTL_MIB) {
        uint64_t em_floor = (in.mem_avail < 256 * VKTL_MIB ? 192 : 256) * VKTL_MIB;
        uint64_t em_lim = in.ws_bytes + 64 * VKTL_MIB;
        if (em_lim < em_floor) em_lim = em_floor;
        if (em_lim < lim) lim = em_lim;
        g_psi_shrink = 1;
        if (!g_mem_emerg) {
            static _Atomic int nem;
            if (atomic_fetch_add(&nem, 1) < 16)
                VLOG("image cache: low-RAM anti-freeze floor active (MemAvailable %.0f MiB): limit %llu MiB (working set %.0f MiB)",
                     in.mem_avail / 1048576.0, (unsigned long long)(lim >> 20), in.ws_bytes / 1048576.0);
        }
        g_mem_emerg = 1;
#ifdef M_PURGE
        static uint64_t last_purge_ns;
        uint64_t t_now = now_ns();
        if (t_now - last_purge_ns >= 2000000000ull) { last_purge_ns = t_now; mallopt(M_PURGE, 0); }
#endif
    } else if (g_mem_emerg && (!in.mem_avail || in.mem_avail >= 768 * VKTL_MIB)) {
        g_mem_emerg = 0;
    }
    if (pressed != was) {
        static _Atomic int np;
        if (atomic_fetch_add(&np, 1) < 32) VLOG("image cache: memory pressure %.1f %% (some avg10): %s, limit %llu MiB, images %.0f MiB (working set %.0f MiB, MemAvailable %.0f MiB, reserve %.0f MiB)", in.psi_some10 < 0 ? 0 : in.psi_some10,
                                                 pressed ? (in.psi_some10 >= cfg.shrink ? "shrinking" : "holding") : "eased, the RAM rule again", (unsigned long long)(lim >> 20), imgs / 1048576.0,
                                                 in.ws_bytes / 1048576.0, in.mem_avail / 1048576.0, vktl_reserve(in.mem_total, &cfg, pressed) / 1048576.0);
    }
    g_img_lim = lim; g_img_ws = in.ws_bytes;
    g_img_fb_counted = vktl_fb_counted(&in, &cfg);
    g_img_recent = in.recent_bytes; g_img_avail = in.mem_avail;
    uint64_t d = lim > old ? lim - old : old - lim;
    static _Atomic int nl;
    if ((!old || d >= 512 * VKTL_MIB) && atomic_fetch_add(&nl, 1) < 16) {
        if (env > 0) VLOG("image cache limit %llu MiB (DM_VK_IMG_LIMIT_MB; images %.0f MiB)", (unsigned long long)(lim >> 20), imgs / 1048576.0);
        else if (cap_mb > 0) VLOG("image cache limit %llu MiB (adaptive with a %d MiB target ceiling and working-set protection): images %.0f MiB, working set %.0f MiB, MemAvailable %.0f MiB",
                                  (unsigned long long)(lim >> 20), cap_mb, imgs / 1048576.0, in.ws_bytes / 1048576.0, in.mem_avail / 1048576.0);
        else if (lim < measured) VLOG("image cache limit %llu MiB: the profile's ceiling on a low-RAM device (low_ram_img_cache_max_mb; measured %llu MiB): images %.0f MiB, MemTotal %.0f MiB, MemAvailable %.0f MiB",
                                      (unsigned long long)(lim >> 20), (unsigned long long)(measured >> 20), imgs / 1048576.0, in.mem_total / 1048576.0, in.mem_avail / 1048576.0);
        else VLOG("image cache limit %llu MiB: images %.0f MiB, MemTotal %.0f MiB, MemAvailable %.0f MiB (reserve %.0f), image heap %.0f MiB, budget %.0f MiB, usage %.0f MiB%s",
                  (unsigned long long)(lim >> 20), imgs / 1048576.0, in.mem_total / 1048576.0, in.mem_avail / 1048576.0, vktl_reserve(in.mem_total, &cfg, pressed) / 1048576.0,
                  in.heap_size / 1048576.0, in.heap_budget / 1048576.0, in.heap_usage / 1048576.0, V.mem_budget ? "" : " (no VK_EXT_memory_budget)");
    }
    img_diag(&in, lim, imgs, &cfg, pressed);
}
typedef struct { vka_img *im; uint64_t last; int gpu, stale; } prune_ent;
static int prune_cmp(const void *a, const void *b) { const prune_ent *x = a, *y = b; return vktl_order_stale(x->stale, x->gpu, x->last, y->stale, y->gpu, y->last); }
static int dead_cmp(const void *a, const void *b) { const prune_ent *x = a, *y = b; return vktl_order_dead((uint64_t)x->im->bytes, x->last, (uint64_t)y->im->bytes, y->last); }
typedef struct { uint32_t candidate, id; } prune_texture_id;
static prune_texture_id *g_prune_ids;
static size_t g_prune_id_count, g_prune_id_capacity;
static int prune_id_cmp(const void *a, const void *b) {
    const prune_texture_id *left = a, *right = b;
    if (left->candidate != right->candidate) return left->candidate < right->candidate ? -1 : 1;
    return (left->id > right->id) - (left->id < right->id);
}
// Collect the affected slots once. The cache lock keeps serial mappings stable until eviction.
static int prune_collect_ids(const prune_ent *candidates, int count) {
    for (int i = 0; i < count; i++) candidates[i].im->prune_slot = (uint32_t)i + 1;
    g_prune_id_count = 0;
    int ok = 1;
    for (int id = 1; id < g_ntreg; id++) {
        if (!g_treg[id].t.serial) continue;
        smap_ent *entry = map_get(g_treg[id].t.serial);
        if (!entry || !entry->im || !entry->im->prune_slot) continue;
        if (g_prune_id_count == g_prune_id_capacity) {
            size_t capacity = g_prune_id_capacity ? g_prune_id_capacity * 2 : 1024;
            prune_texture_id *grown = realloc(g_prune_ids, capacity * sizeof *grown);
            if (!grown) {
                ok = 0;
                break;
            }
            g_prune_ids = grown;
            g_prune_id_capacity = capacity;
        }
        g_prune_ids[g_prune_id_count++] = (prune_texture_id){entry->im->prune_slot - 1, (uint32_t)id};
    }
    for (int i = 0; i < count; i++) candidates[i].im->prune_slot = 0;
    if (ok && g_prune_id_count > 1)
        qsort(g_prune_ids, g_prune_id_count, sizeof *g_prune_ids, prune_id_cmp);
    return ok;
}
// A whole clear of im recorded (vka_draw.c rp_begin / vka_rp_clear, vka_exec.c vka_clear_outside / clear_tex). Creation establishes no contents; only once a clear of every
// aspect of a plain block-linear 2D image covers the bytes of an older GPU-written image of another size over the same storage, in the same pool generation, is that one
// superseded (img_dead_sweep_locked). A later write to it revokes the mark (ported from Banana Native 2c0a99c3, GPL)
static uint64_t cleared_bytes(const vka_img *im) {
    if (im->par || im->base || im->levels != 1 || im->layers != 1 || im->samples != 1 || im->d.target != NVN_TEXTURE_TARGET_2D || im->w != im->d.width || im->h != im->d.height ||
        im->f.bw != 1 || im->f.bh != 1 || (im->d.flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET | NVN_TEXTURE_FLAGS_SPARSE | NVN_TEXTURE_FLAGS_COMPRESSIBLE))) return 0;
    uint32_t row, rows, slices, bpb; uint64_t base; unsigned th, td;
    if (nvn_deswizzle_geom(&im->d, 0, 0, &row, &rows, &slices, &base, &th, &td, &bpb) || base || td || slices != 1 || bpb != im->f.bpb || rows != im->h || row != (uint64_t)im->w * bpb) return 0;
    uint64_t bytes = vktl_clear_bytes(row, rows, nvn_tex_level_gobs(&im->d, 0), th);
    return bytes <= im->L.size ? bytes : 0;
}
void vka_tex_cleared(vka_img *im, VkImageAspectFlags aspects, uint32_t level, uint32_t layer, uint32_t layers) {
    if (!im || level || layer || layers != 1 || aspects != im->aspect) return;
    pthread_mutex_lock(&g_tmu);
    uint64_t bytes = im->mem && im->pool && !im->is_video ? cleared_bytes(im) : 0;
    if (bytes) {
        int sparse = 0, k; unsigned flags = 0;
        uint64_t gen = nvn_pool_live(im->pool, &flags, &sparse);
        if (gen && gen == im->pgen && !sparse && !(flags & NVN_MEMORY_POOL_FLAGS_VIRTUAL))
            for (vka_img *o = live_first(im->mem, &k); o; o = live_next(o, im->mem, &k)) {
                if (o == im || o->pool != im->pool || o->is_video || !o->gpu_owned || o->superseded || o->par || o->holds ||
                    o->d.format != im->d.format || (o->d.width == im->d.width && o->d.height == im->d.height) || !vktl_covered(o->L.size, bytes, o->pgen, gen)) continue;
                o->superseded = 1;
            }
    }
    pthread_mutex_unlock(&g_tmu);
}

// Superseded GPU-written images (ported from Peanuts Native 58ed3224, GPL; its DM_VK_IMG_DEAD). A GPU-written image is a prune candidate only under memory pressure, and a
// texture finds an image again only by storage and shape: a game whose dynamic resolution draws its targets at a new size over the same memory (Cult of the Lamb there; Ocarina
// of Time between 797x448 and 1440x810) made an image at every size, and the old ones stayed. Every 60 frames, whatever the cache's limit, a GPU-written image unused for
// VKTL_GPU_FRAMES frames goes when a whole clear of a newer image over the same storage covered all its bytes since its last write (vka_tex_cleared; from Banana Native
// 2c0a99c3, GPL: a newer image made there is no proof the content is gone; Ocarina of Time draws one square target at sizes that change with the camera and returns to old ones). Parked images (refs 0) are left to the park, which lets one go for a new image over its storage. DM_VK_IMG_DEAD=0 (live): counted and logged only
static void img_dead_sweep_locked(uint64_t cur_frame) {
    static uint64_t next;
    if (cur_frame < next) return;
    next = cur_frame + 60;
    int on = VKA_ENV("DM_VK_IMG_DEAD", 1) != 0;
    static prune_ent *dead; static int cap; int nd = 0; uint64_t bd = 0;
    if (cap < g_nlive) { prune_ent *d = realloc(dead, (size_t)(g_nlive + 256) * sizeof *d); if (!d) return; dead = d; cap = g_nlive + 256; }
    uint64_t done_fence = vka_done();
    for (int i = 0; i < g_nlive; i++) {
        vka_img *im = g_live[i];
        if (!im->gpu_owned || !im->refs) continue;
        int busy = im->holds || im->nkids || im->is_video || im->cpu_dirty || im->par;
        int fence_pending = im->last_fence && done_fence < im->last_fence, newer = 0;
        if (busy || fence_pending || !im->last_frame || cur_frame <= im->last_frame || cur_frame - im->last_frame < (uint64_t)VKTL_GPU_FRAMES) continue;   // (the cheap part first)
        // DM_VK_CLEAR_SUPERSEDE (live, default 0 from 2.0.688): 1 lets an image go only when a whole clear of a newer image over its storage covered it since its last write
        // (vka_tex_cleared; Banana Native 2c0a99c3); 0, as 2.0.684: when a newer image over the same storage was used after it. Off by default: one-frame flashes came back with 2.0.685
        if (VKA_ENV("DM_VK_CLEAR_SUPERSEDE", 0)) newer = im->superseded;
        else if (im->mem) { int k; for (vka_img *o = live_first(im->mem, &k); o && !newer; o = live_next(o, im->mem, &k)) newer = o != im && o->last_frame > im->last_frame; }
        if (!vktl_dead_kind(cur_frame, im->last_frame, 1, busy, fence_pending, newer, 0)) continue;
        bd += im->bytes; dead[nd++] = (prune_ent){im, im->last_frame, 1, 0};
    }
    if (!nd) return;
    uint64_t before = g_img_bytes + vka_imem_zbytes();
    // The texture IDs of all of them come from one pass over the registered IDs, as the prune's do. A pass for each image took 1.2 ms of the replay thread: Splatoon Raiders, whose
    // dynamic resolution leaves up to 350 targets a sweep, stood still for 200-440 ms once a second (2026-12-25). DM_VK_IMG_DEAD_MS=<ms> (0: all at once): the most time a frame
    // gives to it, the rest looked at anew in the next frame
    if (on) {
        int ms = vktl_low_ms(VKA_ENV("DM_VK_IMG_DEAD_MS", 0), VKA_ENV("DM_VK_IMG_LOW_MS", 0), g_img_avail);
        if (ms > 0 && nd > 1) qsort(dead, (size_t)nd, sizeof *dead, dead_cmp);
        int ids = prune_collect_ids(dead, nd), k = 0; size_t q = 0; uint64_t t0 = now_ns(), budget = vktl_prune_budget_ns(ms, vka_mem_trim_active() >= 15, 0);
        for (; k < nd && !vktl_budget_spent(budget, k, now_ns() - t0); k++) {   // (collected first: an eviction changes g_live)
            while (ids && q < g_prune_id_count && g_prune_ids[q].candidate < (uint32_t)k) q++;
            for (; ids && q < g_prune_id_count && g_prune_ids[q].candidate == (uint32_t)k; q++) dirty(&g_tdirty, &g_ntd, &g_tdcap, &g_tdflag, 1 << 20, (int)g_prune_ids[q].id);
            img_evict(dead[k].im, !ids);
        }
        if (k < nd) {
            next = cur_frame + 1;
            static uint64_t said; static _Atomic int nw;   // (how far behind it is, every 10 s at most)
            uint64_t t = now_ns();
            if (t - said > 10000000000ull && atomic_fetch_add(&nw, 1) < 64) {
                said = t; uint64_t left = 0; for (int i = k; i < nd; i++) left += (uint64_t)dead[i].im->bytes;
                VLOG("superseded GPU-written images: %d (%.0f MiB) wait for the next frames, %d went in this one's %d ms (DM_VK_IMG_DEAD_MS, DM_VK_IMG_LOW_MS; MemAvailable %.0f MiB)", nd - k, left / 1048576.0, k, ms, g_img_avail / 1048576.0);
            }
        }
        nd = k;
    }
    uint64_t after = g_img_bytes + vka_imem_zbytes();
    if (on) { atomic_fetch_add_explicit(&vka_flash_ev[VFL_EVICTED], (uint32_t)nd, memory_order_relaxed); g_img_evict_n += (uint64_t)nd; g_img_evict_b += before > after ? before - after : 0; }
    static _Atomic int nlog;   // (a line per sweep that found any, the first 64)
    if (atomic_fetch_add(&nlog, 1) < 64)
        VLOG("superseded GPU-written images: %d (%.1f MiB)%s; %d live, %.0f MiB of images (DM_VK_IMG_DEAD=%d)", nd, bd / 1048576.0, on ? ", evicted" : ", kept", g_nlive, after / 1048576.0, on);
}
static void vka_tex_prune_locked(void) {
    uint64_t cur_frame = vka_frame();
    if (!cur_frame) return;
    img_dead_sweep_locked(cur_frame);   // (before the limit: superseded render targets go whatever the cache's size)
    img_limit_update(cur_frame);
    if (g_npark) park_expire(cur_frame);   // (DM_VK_IMG_PARK: parked images past their window go)
    // Once every eligible image was exhausted, another miss in the same frame
    // cannot need another working-set scan to compute the trim or room limit.
    if (g_prune_dry == cur_frame) return;
    vktl_cfg cfg = img_cfg();
    int pinned = g_img_pinned > 0;
    uint64_t ws_bytes = pinned ? 0 : g_img_ws;
    if (pinned) cfg.mb = 0;
    int pressed = g_psi.pressed;
    uint64_t limit_bytes = g_img_lim, total_bytes = g_img_bytes + vka_imem_zbytes();
    // An Android memory warning (vka_mem_trim): the limit comes down to what the last DM_VK_MEM_TRIM_FRAMES frames used (vktl_trim_keep: the prune below keeps those images)
    // for as long as it holds
    gpu_stale_scan(cur_frame);
    int trim = vka_mem_trim_active();
    uint64_t trim_win = vktl_trim_window(VKA_ENV("DM_VK_MEM_TRIM_FRAMES", 0));
    if (trim) {
        uint64_t ws = img_used_bytes(cur_frame, trim_win), floor_ = vktl_trim_floor(ws);
        if (floor_ < limit_bytes) {
            static uint64_t logged; uint64_t t = now_ns();
            if (t - logged > 5000000000ull) { logged = t; VLOG("image cache: Android memory warning: limit %.0f -> %.0f MiB (used in the last %llu frames %.0f MiB, kept: DM_VK_MEM_TRIM_FRAMES), images %.0f MiB", limit_bytes / 1048576.0, floor_ / 1048576.0, (unsigned long long)trim_win, ws / 1048576.0, total_bytes / 1048576.0); }
            limit_bytes = floor_; pressed = 1;
        }
    }
    // Room for a big render target just made (g_room_bytes, DM_VK_ROOM_MB): the limit lower by its size for 120 frames, down to the working set + 64 MiB at most
    int new_target = 0;
    if (g_room_bytes && cur_frame <= g_room_frame + 120) {
        uint64_t ws = img_ws_bytes(cur_frame), floor_ = ws + (64ull << 20);
        uint64_t want = limit_bytes > g_room_bytes ? limit_bytes - g_room_bytes : 0;
        if (want < floor_) want = floor_;
        if (want < limit_bytes) { limit_bytes = want; pressed = 1; new_target = cur_frame == g_room_frame; }
    } else g_room_bytes = 0;
    int keep_recent = !pinned && !trim && !g_room_bytes && g_img_fb_counted && cfg.psi == 1 && VKA_ENV("DM_VK_IMG_FB_AVAIL", 0);
    int keep_min = (!pinned && !trim && !g_room_bytes && !pressed && cfg.psi == 1) ? VKA_ENV("DM_VK_IMG_KEEP_FRAMES", 0) : 0;
    // DM_VK_IMG_EMERG_MB=<MiB> (live, default 0: off; 384 in Alpine's Ocarina of Time bundle on phones of 9 GiB and less): with less MemAvailable than that, neither of the two keeps
    // holds, and the cache comes down to its limit (the working set and 64 MiB). An 8 GB AYN Thor was closed for memory twice at 137-230 MiB available with the images 250-450 MiB
    // over that limit, held by the 30 frame keep (a player's reports, 2026-12-26)
    int emerg_mb = pinned ? 0 : VKA_ENV("DM_VK_IMG_EMERG_MB", 0);
    if (emerg_mb > 0 && g_mem_emerg && g_img_avail && g_img_avail < (uint64_t)emerg_mb << 20) {
        if (keep_recent || keep_min) { static int n; if (n < 8 && ++n) VLOG("image cache: MemAvailable %.0f MiB: images used in the last %d frames go too, down to %.0f MiB of %.0f (DM_VK_IMG_EMERG_MB)", g_img_avail / 1048576.0, keep_min, limit_bytes / 1048576.0, total_bytes / 1048576.0); }
        keep_recent = keep_min = 0;
    }
    if (keep_recent && g_img_recent > ws_bytes) ws_bytes = g_img_recent;
    // DM_VK_PRUNE_MS=<ms> (0, the default: all at once): the most replay-thread time a frame gives to evictions. A prune takes the cache from its limit down a sixteenth,
    // about 900 images in Mario Kart World at a 2300 MiB limit, and that took 0.8-1.2 s in one frame on Turnip (Adreno 740; each race lap met one). With a budget the
    // evictions go on in the next frames (g_prune_more) until the target is reached; the cache is over its limit by what was made meanwhile
    static uint64_t prune_frame, prune_ns, stale_dry_frame; static int g_prune_more;
    // Preserve emergency reclaim on the allocation frame and at RUNNING_CRITICAL.
    uint64_t budget_ns = vktl_prune_budget_ns(vktl_low_ms(VKA_ENV("DM_VK_PRUNE_MS", 0), VKA_ENV("DM_VK_IMG_LOW_MS", 0), g_img_avail), trim >= 15, new_target), t_prune = 0;
    if (emerg_mb > 0 && g_mem_emerg) budget_ns = vktl_emerg_budget_ns(budget_ns, g_img_avail, (uint64_t)emerg_mb << 20);
    if (!budget_ns) g_prune_more = 0;
    uint64_t target = vktl_target(limit_bytes, ws_bytes, &cfg, pressed);
    int prune_due = vktl_prune_due(total_bytes, limit_bytes, target, g_prune_more);
    // Proactive stale GPU-written reaping (DM_VK_IMG_STALE_REAP, live, default 1): already-overwritten GPU images are dead and cost no re-upload, so reap them under a tiny
    // 0.5 ms per-frame budget even while below the cache limit instead of letting 150-265 MiB of dead VRAM pile up and force live CPU textures out.
    int stale_only = !prune_due && g_gstale_n > 0 && stale_dry_frame != cur_frame && VKA_ENV("DM_VK_IMG_STALE_REAP", 1);
    if (!prune_due && !stale_only) { g_prune_more = 0; return; }
    if (!prune_due) g_prune_more = 0;
    uint64_t eff_budget_ns = stale_only ? (budget_ns && budget_ns < 500000ull ? budget_ns : 500000ull) : budget_ns;
    if (eff_budget_ns) {
        if (prune_frame != cur_frame) { prune_frame = cur_frame; prune_ns = 0; }
        if (prune_ns >= eff_budget_ns) return;
        t_prune = now_ns();
    }
    static prune_ent *c; static int ccap; int nc = 0;
    if (ccap < g_nlive) {
        int cap = g_nlive + 256;
        prune_ent *next = realloc(c, (size_t)cap * sizeof *c);
        if (!next) return;
        c = next; ccap = cap;
    }
    uint64_t done_fence = vka_done(); int video = dm_movie_playing();
    // A texture a shader reads only through the pool (a bindless handle from a record in a storage buffer: Ocarina of Time's lightmaps) is never bound by a draw,
    // so its last_frame does not move: evicting it rewrote its slot (redirty_ids), write_tex made it again at the next submission, and the cache evicted and
    // remade thousands of images a second (Turnip under 1 fps, a crash in Qualcomm's driver). An image a live pool slot names is in use: it stays, and a working
    // set over the limit is kept (logged below). Only with DM_VK_EAGER_TEX=1 (default 0): without it no image is made for a slot alone, so nothing to keep
    int pool_keep = !stale_only && VKA_ENV("DM_VK_EAGER_TEX", 0), npool = 0;
    if (pool_keep)
        for (int id = 1; id < g_ntreg; id++) {
            const treg_ent *te = &g_treg[id];
            if (!te->t.serial || (te->t.pool && te->pgen && nvn_pool_live(te->t.pool, NULL, NULL) != te->pgen)) continue;   // (a finalized pool's slot has the null view: treg_dead)
            smap_ent *se = map_get(te->t.serial);
            if (se && se->im && se->im->pool_frame != cur_frame) { se->im->pool_frame = cur_frame; npool++; }
        }
    uint64_t gpu_kept = 0; int ngpu_kept = 0;
    // Protect recent use even under the pinned byte target. The age check uses
    // the latest per-image stamps rather than the sampled working-set byte count.
    // DM_VK_POOL_FB_SAMPLE=<n>: late-test pixel shaders report their pool reads on one frame in n, scattered (vka_draw.c), so an image only a pool read uses is stamped
    // about that often: kept 4n + 2 frames past its last report
    uint64_t pfb_keep = (uint64_t)vka_tex_pfb_sample(); pfb_keep = pfb_keep > 1 ? 4 * pfb_keep + VKTL_KEEP_FRAMES : 0;
    int require_redraw = VKA_ENV("DM_VK_IMG_GPU_REDRAWN", 1);
    for (int i = 0; i < g_nlive; i++) {
        vka_img *im = g_live[i];
        if (im->nkids) continue;   // (a level child's parent: its children see its image)
        if (im->gstale) {
            if (vktl_stale_evictable(cur_frame, im->last_frame, im->holds, im->is_video && video, im->last_fence && done_fence < im->last_fence))
                c[nc++] = (prune_ent){im, im->last_frame, 0, 1};
            continue;
        }
        if (stale_only) continue;
        if (pool_keep && im->pool_frame == cur_frame) continue;
        if (pfb_keep && im->pfb_frame && cur_frame >= im->pfb_frame && cur_frame - im->pfb_frame < pfb_keep) continue;
        if (vktl_skip_ws(&cfg, cur_frame, im->last_frame) ||
            (keep_recent && vktl_keep_recent(cur_frame, im->last_frame)) ||
            (keep_min > 0 && vktl_keep_min((uint64_t)keep_min, cur_frame, im->last_frame))) continue;
        if (trim && vktl_trim_keep(trim_win, cur_frame, im->last_frame)) continue;   // (a memory warning: the images of its window stay, vktl_trim_keep)
        int gpu = im->gpu_owned;
        int allow_gpu = g_psi_shrink && (!require_redraw ||
            vktl_gpu_redrawn(im->last_frame, im->wr_frame, im->wr_prev, VKTL_KEEP_FRAMES));
        if (vktl_evictable(cur_frame, im->last_frame, im->holds, gpu, im->is_video && video, im->last_fence && done_fence < im->last_fence, allow_gpu))
            c[nc++] = (prune_ent){im, im->last_frame, gpu, 0};
        else if (gpu) { gpu_kept += im->bytes; ngpu_kept++; }
    }
    if (stale_only && !nc) { stale_dry_frame = cur_frame; if (eff_budget_ns) prune_ns += now_ns() - t_prune; return; }
    qsort(c, (size_t)nc, sizeof *c, prune_cmp);
    uint64_t bytes_freed = 0; int pruned = 0;
    // An eviction is whole images, so one of them can cross what the target respects: refused when what would be left is under what the policy keeps. A zero-shared image
    // (im->bytes 0, its bytes the shared allocation's, counted once in total_bytes and released with the last image of its create info) is not predicted here: it is never
    // in the working set either (that exclusion ran above), and the working set is what this guard protects. The prerequisite is vktl_sub's: a lone image is the whole cache
    uint64_t last_age = 0;
    int cut = 0;
    int ids_collected = 0;
    size_t next_id = 0;
    for (int k = 0; k < nc && (stale_only ? c[k].stale : (total_bytes > target || c[k].stale)); k++) {
        if (eff_budget_ns && vktl_budget_spent(eff_budget_ns, k, prune_ns + (now_ns() - t_prune))) { cut = 1; break; }
        if (!c[k].stale && vktl_guard_ws(&cfg, pinned, total_bytes, (uint64_t)c[k].im->bytes, ws_bytes)) continue;
        uint64_t before = g_img_bytes + vka_imem_zbytes();
        uint64_t stale_b = c[k].stale ? c[k].im->bytes : 0;
        if (c[k].gpu) {   // redrawn targets come back on their next pass; one-shot maps (DM_VK_IMG_GPU_REDRAWN=0) come back empty
            static _Atomic int ng;
            if (atomic_fetch_add(&ng, 1) < 8) {
                if (require_redraw)
                    VLOG("image cache: idle redrawn GPU target serial %llu %ux%u format %#x evicted (MemAvailable/pressure)",
                         (unsigned long long)c[k].im->serial, c[k].im->w, c[k].im->h, c[k].im->d.format);
                else
                    VRED("image cache: GPU-written image serial %llu %ux%u format %#x evicted under memory pressure: it is made again empty when the game uses it",
                         (unsigned long long)c[k].im->serial, c[k].im->w, c[k].im->h, c[k].im->d.format);
            }
        }
        if (!ids_collected) ids_collected = prune_collect_ids(c, nc) ? 1 : -1;
        if (ids_collected > 0) {
            while (next_id < g_prune_id_count && g_prune_ids[next_id].candidate < (uint32_t)k) next_id++;
            while (next_id < g_prune_id_count && g_prune_ids[next_id].candidate == (uint32_t)k) {
                dirty(&g_tdirty, &g_ntd, &g_tdcap, &g_tdflag, 1 << 20, (int)g_prune_ids[next_id].id);
                next_id++;
            }
        }
        img_evict(c[k].im, ids_collected < 0);
        if (c[k].stale) {
            if (g_gstale_n) g_gstale_n--;
            g_gstale_b = g_gstale_b > stale_b ? g_gstale_b - stale_b : 0;
        }
        uint64_t after = g_img_bytes + vka_imem_zbytes(), b = before > after ? before - after : 0;
        pruned++; bytes_freed += b; total_bytes = after; last_age = cur_frame - c[k].last;   // (skipped candidates break the array's order: not c[pruned - 1])
    }
    if (eff_budget_ns) { prune_ns += now_ns() - t_prune; if (!stale_only) g_prune_more = cut; }
    g_img_evict_n += (uint64_t)pruned; g_img_evict_b += bytes_freed;
    if (pruned) {
        if (stale_only) {
            atomic_fetch_add_explicit(&vka_flash_ev[VFL_EVICTED], (uint32_t)pruned, memory_order_relaxed);
            static _Atomic int ns;
            if (bytes_freed >= (4ull << 20) && atomic_fetch_add(&ns, 1) < 32)
                VLOG("image cache stale reap: evicted %d overwritten GPU images (%.1f MiB freed, %d live remaining, %.1f MiB, limit %.0f MiB)",
                     pruned, bytes_freed / 1048576.0, g_nlive, total_bytes / 1048576.0, limit_bytes / 1048576.0);
        } else {
            static _Atomic int n; static int was_cut;   // (a prune spread over frames is one line, its first)
            int quiet = was_cut; was_cut = cut;
            if (!quiet && atomic_fetch_add(&n, 1) < 128)
                VLOG("image cache pruned: evicted %d images unused for %llu+ frames (%.1f MiB freed, %d live remaining, %.1f MiB, limit %.0f MiB)%s",
                     pruned, (unsigned long long)last_age, bytes_freed / 1048576.0, g_nlive, total_bytes / 1048576.0, limit_bytes / 1048576.0,
                     cut ? "; the frame's budget is spent, the rest in the next frames (DM_VK_PRUNE_MS)" : "");
        }
    }
    if (!stale_only && total_bytes > limit_bytes && !cut) {   // what is left is in use: kept over the limit (logged when the excess first appears and each time it grows by 256 MiB)
        g_prune_dry = cur_frame;
        static uint64_t logged; static _Atomic int n;
        if (total_bytes >= logged + 256 * VKTL_MIB && atomic_fetch_add(&n, 1) < 8) {
            logged = total_bytes;
            VLOG("image cache over its limit: %.0f MiB of images, limit %.0f MiB; the rest was used in the last %d frames, is held, is named by a texture pool slot (%d images) or is GPU-written (%d images, %.0f MiB: its content cannot be uploaded again), so it stays",
                 total_bytes / 1048576.0, limit_bytes / 1048576.0, cfg.psi == 1 ? VKTL_WS_FRAMES : VKTL_KEEP_FRAMES, npool, ngpu_kept, gpu_kept / 1048576.0);
        }
    }
}

// ---------- Level children ----------
// On the Switch textures over the same pool memory are one storage. A texture whose storage is levels k.. of a live image's (nvn_tex_level_of: the same format and the same
// layout level by level) is a child of that image: par's VkImage seen from level k, not an image of its own. Mario Tennis Fever draws its far shadows through a 3584x3584 depth
// texture over level 1 of its 7168x7168 shadow map and samples the map: made an image of its own, the far shadows never reached the map (a tree's shadow half drawn).
// The parent is looked for where its level k would put it (nvn_tex_parent_off, k 1-4), among the live images of that storage address. Only a parent made first, of one layer and
// one sample, not sparse, soft, zero-shared, video or a child itself; it is not evicted while it has children and neither is remade (img_storage_upgrade). Caller holds g_tmu
static vka_img *level_child(const tex_t *t, const vka_fmt *f) {
    if (!t->mem || t->d.target != NVN_TEXTURE_TARGET_2D || !VKA_ENV("DM_VK_LEVEL_SHARE", 1)) return NULL;
    uint32_t cn = t->d.levels ? t->d.levels : 1;
    for (unsigned k = 1; k <= 4; k++) {
        uint64_t off = nvn_tex_parent_off(&t->d, k);
        if (!off || off > (uintptr_t)t->mem) continue;
        const uint8_t *pm = t->mem - off; int lk; unsigned kk = 0;
        for (vka_img *p = live_first(pm, &lk); p; p = live_next(p, pm, &lk)) {
            if (p->par || p->base || p->rs || p->soft || p->m.z || p->is_video || p->pdead || img_pool_dead(p) || p->f.vk != f->vk || p->layers != 1 || p->samples != 1 ||
                k + cn > p->levels || !nvn_tex_level_of(&p->d, &t->d, off, &kk) || kk != k) continue;
            vka_img *c = calloc(1, sizeof *c);
            if (!c) return NULL;
            c->serial = t->serial; c->mem = t->mem; c->d = t->d; c->L = t->L;
            c->img = p->img; c->f = p->f; c->usage = p->usage; c->aspect = p->aspect; c->cflags = p->cflags; c->nvf = p->nvf; memcpy(c->vf, p->vf, sizeof c->vf); c->fl = p->fl;
            c->w = p->w; c->h = p->h; c->depth = p->depth; c->layers = p->layers; c->levels = p->levels; c->samples = p->samples;
            c->refs = 1; c->inited = 1; c->gpu_owned = p->gpu_owned; c->mode = p->mode; c->pool = p->pool; c->pgen = p->pgen; c->pfin = p->pfin;
            c->par = p; c->lvk = k; p->refs++; p->nkids++;
            static _Atomic int n; if (atomic_fetch_add(&n, 1) < 16)
                VLOG("texture serial %llu %ux%u format %#x (%u levels) over level %u of serial %llu's storage (%ux%u, %u levels): that level of its image, not an image of its own (DM_VK_LEVEL_SHARE=0: its own)",
                     (unsigned long long)t->serial, t->d.width, t->d.height, t->d.format, cn, k, (unsigned long long)p->serial, p->w, p->h, p->levels);
            return c;
        }
    }
    return NULL;
}

static vka_img *tex_get(const tex_t *t, VkCommandBuffer cb, int write_first) {
    if (!t || !t->serial || !vka_ok()) return NULL;
    pthread_mutex_lock(&g_tmu);
    smap_ent *e = map_get(t->serial);
    if (e) {
        vka_img *im = e->im;
        if (im) { im->last_frame = vka_frame(); im->last_fence = vka_fence_last(); im->gstale = 0; if (im->gcov_frame) gcov_note(im); }
        uint64_t vep = im && !im->is_video && im->mem ? dm_codec_video_epoch() : 0;
        if (vep && im->vep != vep) {   // (checked again only after a video pool came or went: "Live images" above)
            uint32_t vs = 0; im->vep = vep;
            if (dm_codec_is_video_mem(im->mem, im->L.size, &vs)) {
                im->is_video = 1;
                im->d.flags |= NVN_TEXTURE_FLAGS_LINEAR;
                if (!im->d.stride) im->d.stride = vs ? vs : 7680;
                im->track = 1;
                im->gpu_owned = 0;
                for (int id = 1; id < g_ntreg; id++) {
                    if (g_treg[id].t.serial == t->serial) {
                        g_treg[id].t.d.flags |= NVN_TEXTURE_FLAGS_LINEAR;
                        if (!g_treg[id].t.d.stride) g_treg[id].t.d.stride = im->d.stride;
                    }
                }
                VLOG("texture serial %llu: late video pool detection, marked linear (stride %u)", (unsigned long long)im->serial, im->d.stride);
            }
        }
        pthread_mutex_unlock(&g_tmu);
        return im;
    }
    tex_t t_mod = *t;
    uint32_t vs = 0;
    if (dm_codec_is_video_mem(t->mem, t->L.size, &vs)) {
        t_mod.d.flags |= NVN_TEXTURE_FLAGS_LINEAR;
        if (!t_mod.d.stride) t_mod.d.stride = vs ? vs : 7680;
        t = &t_mod;
    }
    vka_fmt f; vka_img *im = NULL; int throttle = 0;
    if (vka_fmt_of(t->d.format, &f)) {
        // An image whose pool was finalized (img_pool_dead) holds that pool's content. One the GPU drew is taken over by a new texture of the same storage and shape (the GPU
        // draws it again, and a large depth buffer is not made twice), but not one whose content came from the storage: the new pool's storage is the new texture's content,
        // and its pages were never protected for that image, so its tracking would not see the CPU's writes there and it kept the old pool's texels (tiles of the scene
        // before; docs/reference/nvn-objects.md "An image of a finalized pool taken over with its old content")
        int lk; for (vka_img *o = t->mem ? live_first(t->mem, &lk) : NULL, *onext; o && !im; o = onext) {
            onext = live_next(o, t->mem, &lk);
            if (!same_shape(o, t, &f, 1) || (o->base && sparse_gpu(t, &f)) || (img_pool_dead(o) && (!o->gpu_owned || o->mixed))) continue;
            if (!o->refs && (t->has_layout || vksm_get(&g_cpuw, t->serial) || park_cpu_wrote(o, t))) {
                // Retire the rejected parked image from the live index so it cannot block the replacement's upload or mip writeback.
                if (park_drop_locked(o)) g_park_dirty++;
                continue;
            }
            im = o; im->refs++;
            im->fin = 0;   // (a texture object has it)
            if (im->refs == 1 && park_del(im)) g_park_revived++;   // (a parked image taken again: DM_VK_IMG_PARK)
            if (!im->track && !im->gpu_owned && !im->pdead && im->mode == ST_FILL) {   // (diagnostic: a live image uploaded once, taken over by another texture object: the CPU's writes for it are not shown)
                static uint64_t g_fill_share; uint64_t k = ++g_fill_share;
                if (k <= 8 || !(k & (k - 1))) VLOG("texture serial %llu %ux%u format %#x shares image serial %llu, uploaded once from its storage (last used at frame %llu) and not tracked: the CPU's "
                                                   "later writes there are not shown (%llu so far)", (unsigned long long)t->serial, t->d.width, t->d.height, t->d.format, (unsigned long long)im->serial,
                                                   (unsigned long long)im->last_frame, (unsigned long long)k);
            }
            int revived = im->pdead;
            if (revived) {
                im->pdead = 0; im->track = (im->mode == ST_TRACK);
                im->serial = t->serial;
            }
            if (t->pool && (im->pool != t->pool || revived)) { uint64_t fin = nvn_pool_fin(), g = nvn_pool_live(t->pool, NULL, NULL); if (g) { im->pool = t->pool; im->pfin = fin; im->pgen = g; } } }
        if (!im) im = level_child(t, &f);   // (a texture over mip levels of a live image: that image)
        if (im && !im->par) big_share(im, t);   // (another texture object of the same storage and shape: DM_VK_BIGIMG_MB diagnostic)
        uint32_t vmin = 0, base = sparse_sampled(t, &f) ? sparse_base(t->pool, t->mem, &t->d, &t->L, &vmin) : 0;
        int mode = 0;
        int soft = 0;
        uint64_t t_new = 0;
        if (!im) {
            t_new = now_ns();
            vka_tex_prune_locked();
            if (g_npark_keep) park_reused_locked(t->mem, t->L.size);   // (kept parked images over this storage: DM_VK_IMG_PARK_DRAWN_ONCE)
            int cw = cpuw_take(t->serial, 0);
            mode = first_mode(t, &f, cw);
            if (g_tex_preloading && (mode != ST_TRACK || (t->d.flags & (NVN_TEXTURE_FLAGS_IMAGE | NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_SPARSE)) || (!compressed(&f) && !t->has_layout))) {
                if (cw) cpuw_take(t->serial, 1);   // (its first use still finds the CPU's write)
                g_pl_refused++;
                pthread_mutex_unlock(&g_tmu);
                return NULL;
            }
            soft = !base && soft_want(t, &f, mode);
            tex_read_ahead(t, mode, soft);
            g_zwant = mode == ST_ZERO && !(t->d.flags & NVN_TEXTURE_FLAGS_IMAGE) &&
                      !(write_first && VKA_ENV("DM_VK_ZSHARE_WRITE_FIRST", 0));
            im = img_create(t, &f, soft ? soft_levels(d_levels_of(t)) : base);
            g_zwant = 0;
            if (im && soft) soft_note(im, t);   // (a soft texture: from level 1, "Soft textures" above)
        }
        if (im && !im->inited) {
            im->vmin = vmin;
            live_add(im);
            big_note(im, t);
            // Its first content through the upload batch when cb is the replay's (vka_dev.c "Upload batches"): staging that retires on the batch's own completion
            VkCommandBuffer ucb = !ds_here(im, cb) && cb && cb == vka_rp_cb() && vka_up_on() ? vka_up_begin() : VK_NULL_HANDLE;
            img_first_use(im, t, ucb ? ucb : cb, mode);
            if (ucb) { vka_up_point(vka_up_cur(ucb)); vka_up_end(); }   // (an upload of many pieces, upload_mt, checks the batch budget only here)
            throttle = ucb != VK_NULL_HANDLE;
        }
        if (t_new) {
            uint64_t d = now_ns() - t_new;
            atomic_fetch_add_explicit(&g_new_ns, d, memory_order_relaxed); atomic_fetch_add_explicit(&g_new_n, 1, memory_order_relaxed);
            if (!g_tex_preloading) pc_first_draw(t, compressed(&f) || t->has_layout, d);
        }
    }
    if (im) { im->last_frame = vka_frame(); im->last_fence = vka_fence_last(); im->gstale = 0; }
    map_put(t->serial, im);
    pthread_mutex_unlock(&g_tmu);
    if (throttle) vka_up_throttle();
    return im;
}
vka_img *vka_tex_get(const tex_t *t, VkCommandBuffer cb) { return tex_get(t, cb, 0); }
vka_img *vka_tex_get_for_write(const tex_t *t, VkCommandBuffer cb) { return tex_get(t, cb, 1); }
vka_img *vka_tex_acquire(uint64_t serial) {
    pthread_mutex_lock(&g_tmu); smap_ent *e = map_get(serial); vka_img *im = e ? e->im : NULL; if (im) { im->refs++; im->holds++; im->last_frame = vka_frame(); im->last_fence = vka_fence_last(); } pthread_mutex_unlock(&g_tmu); return im;
}
// References to the live images (at most max), for the replayer's dumps; each dropped with vka_tex_drop. Returns how many were taken
int vka_tex_live_refs(vka_img **out, int max) {
    pthread_mutex_lock(&g_tmu); int n = 0;
    for (int i = 0; i < g_nlive && n < max; i++) { vka_img *im = g_live[i]; im->refs++; im->holds++; out[n++] = im; }
    pthread_mutex_unlock(&g_tmu); return n;
}
// (an image made by its holder, frame generation's outputs, starts with a reference and no hold: its last drop finds holds at 0)
void vka_tex_drop(vka_img *im) {
    if (!im) return;
    pthread_mutex_lock(&g_tmu);
    im_unhold_locked(im);
    int was = g_park_ok; if (im->refs == 1 && im->fin) { im->fin = 0; g_park_ok = 1; }   // (its last texture object went while this reference was held: parked now)
    unref_locked(im);
    g_park_ok = was;
    pthread_mutex_unlock(&g_tmu);
}
vka_img *vka_tex_ref(vka_img *im) { if (im) { pthread_mutex_lock(&g_tmu); im->refs++; im->holds++; im->last_fence = vka_fence_last(); pthread_mutex_unlock(&g_tmu); } return im; }
static void wb_cancel_locked(vka_img *im);   // (below, with the copy-back queue)
// The game finalizes a pool: its textures' references go, the ones others took stay until they let go (the present shows the image, a write is queued, a mip child). Until 2.0.813
// the count was forced to 1 and the image freed under them; the present's vka_tex_drop then counted down in freed memory, by then the game's (its heap is the host's malloc):
// Orbitals at the end of its logo film, a pointer 2^32 too low in a list of its own objects (memory.md "An image freed while the present shows it")
void vka_tex_drop_pool(const void *pool) {
    if (!pool) return;
    pthread_mutex_lock(&g_tmu);
    int ndrop = 0, nheld = 0;
    uint64_t bytes_dropped = 0;
    for (int i = 0; i < g_nlive; ) {
        vka_img *im = g_live[i];
        if (im->pool != pool) { i++; continue; }
        bytes_dropped += im->m.size;
        ndrop++;
        if (park_drop_locked(im)) continue;   // (a parked image goes now: unref_locked took it off the live list)
        if (im->wb_pending) { wb_cancel_locked(im); if (im->refs == 1) { unref_locked(im); continue; } im->refs--; }   // (a queued copy-back into storage that is gone, and the reference it took)
        nheld += im->refs > (int)im->smap_n;
        im->pdead = 1; im->track = 0; im->fin = 0;
        live_del(im);   // (held or not, it serves no new texture over this storage)
    }
    size_t serials = vksm_release_pool(&g_smap, pool, unref_locked);   // (mip children too: they are not on the live list)
    if (ndrop || serials) atomic_fetch_add_explicit(&g_tgen, 1, memory_order_release);
    pthread_mutex_unlock(&g_tmu);
    if (ndrop) {
        VLOG("finalized pool %p: evicted %d images (%.1f MiB freed%s)", pool, ndrop, bytes_dropped / 1048576.0, nheld ? ", some once their last user is done" : "");
    }
}

static _Thread_local int t_view_strict;   // set by id_view's class reinterpretation: a format outside the image's list gives NULL (after it is learned) instead of the image's own format, whose class the shader does not read
VkImageView vka_view(vka_img *im, VkFormat fmt, VkImageViewType type, VkImageAspectFlags asp, uint32_t level, uint32_t nlevels, uint32_t layer, uint32_t nlayers, const VkComponentMapping *swz) {
    VkComponentMapping id = {0}; if (!swz) swz = &id;
    pthread_mutex_lock(&g_tmu);
    int listed = img_lists(im, fmt) || fmt == raw_unorm_twin(im->f.vk);
    if (!listed) {   // a format outside the image's format list (img_create): its own format instead; the pair is learned for the images made from now on (Learned view formats)
        int learned = 0;   // (only uncompressed colour formats of one texel size: vl_learn checks the pair)
        if (im->f.kind <= 2 && !compressed(&im->f)) { pthread_mutex_lock(&g_vlmu); learned = vl_learn(im->f.vk, fmt, im->w, im->h); pthread_mutex_unlock(&g_vlmu); }
        if (learned)
            VLOG("image VkFormat %d (NVN %#x, %ux%u) asked for a view as VkFormat %d, which its format list does not have: viewed in its own format; learned (images of this format and size made from now on, and in the next runs, take it)", im->f.vk, im->d.format, im->w, im->h, fmt);
        else { static struct { VkFormat a, b; } seen[32]; static int ns; int k = 0;
            while (k < ns && !(seen[k].a == im->f.vk && seen[k].b == fmt)) k++;
            if (k == ns && ns < 32) { seen[ns].a = im->f.vk; seen[ns++].b = fmt;
                VRED("image VkFormat %d (NVN %#x, %ux%u) asked for a view as VkFormat %d, which its format list does not have: viewed in its own format%s", im->f.vk, im->d.format, im->w, im->h, fmt,
                     VKA_ENV("DM_VK_VIEW_LEARN", 1) ? " (an image made before the pair was learned, or the table is full)" : " (DM_VK_VIEW_LEARN=0)"); } }
        if (t_view_strict) { pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; }
        fmt = im->f.vk;
    }
    // Moved to the front when found: an image shared by many textures (one storage, many views) has a long list, and the draws ask for the same few views again and again
    for (view_ent **pv = &VIEWS(im), *v; (v = *pv); pv = &v->next)
        if (v->f == fmt && v->t == type && v->asp == asp && v->l0 == level && v->nl == nlevels && v->a0 == layer && v->na == nlayers && !memcmp(&v->swz, swz, sizeof *swz)) {
            if (pv != &VIEWS(im)) { *pv = v->next; v->next = VIEWS(im); VIEWS(im) = v; }
            pthread_mutex_unlock(&g_tmu); return v->v; }
    // A view in a format without storage use (an sRGB twin, or the image's own format when its storage use comes through a listed format: EXTENDED_USAGE, img_create)
    // leaves storage out; a view in another format that has it (R32_UINT over RGB9E5, R11G11B10 or RGBA8, bound as a shader image) keeps it (vka_fmtlist.h vkfl_view_usage)
    _Static_assert(VKFL_USAGE_STORAGE == VK_IMAGE_USAGE_STORAGE_BIT && VKFL_FEAT_STORAGE_IMAGE == VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT, "vka_fmtlist.h usage bits");
    VkImageViewUsageCreateInfo vu = {VK_STRUCTURE_TYPE_IMAGE_VIEW_USAGE_CREATE_INFO, .usage = vkfl_view_usage(im->usage, feats(fmt))};
    VkImageViewCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .pNext = vu.usage != im->usage ? &vu : NULL, .image = im->img, .viewType = type, .format = fmt, .components = *swz, .subresourceRange = {asp, level, nlevels, layer, nlayers}};
    VkImageView view = VK_NULL_HANDLE; VkResult r = vk.vkCreateImageView(V.dev, &ci, NULL, &view);
    if (r) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VRED("image view of serial %llu format %d type %d levels %u+%u layers %u+%u: %d", (unsigned long long)im->serial, fmt, type, level, nlevels, layer, nlayers, r); }
    else { view_ent *v = malloc(sizeof *v); *v = (view_ent){VIEWS(im), view, fmt, type, asp, level, nlevels, layer, nlayers, *swz}; VIEWS(im) = v; }
    pthread_mutex_unlock(&g_tmu);
    return view;
}

// Guest storage → image: every level and layer deswizzled (block-linear) or copied by rows (LINEAR, pitch d.stride) into scratch memory, then one copy per piece
static void upload_(vka_img *im, const tex_t *t, VkCommandBuffer cb, uint64_t *nbytes);
// Large block-linear uploads deswizzled on several threads (DM_VK_UPLOAD_MT, live: helper threads, default 3, 0 = on the calling thread only): a texture's pieces (each level
// and layer) are cut into runs of block rows (nvn_deswizzle_rows, at least ~64 KB each) that the helpers and the calling thread take in turn; the copies are recorded after
// all of them, in the same order as before. Only uploads of at least DM_VK_UPLOAD_MT_MIN bytes (default 256 KB): the first uploads of a level's textures came in loading
// frames, 1-93 textures a frame, all deswizzled on the replay thread one after another
typedef struct { const nvn_texdesc *d; const uint8_t *src; uint8_t *dst; size_t pitch; uint32_t lv, ly, y0, y1; _Atomic int *bad; } up_part;   // bad: its piece's flag
// A part is claimed under UP.mu, where the batch is set up (p, next = 0, n) and ended (n = 0), so the count a part is finished against is its own batch's. Until build 615
// it was claimed by compare-and-swap on next with n read before it: a helper that read the last batch's n could claim a part of the next batch once next came back to
// the same index, and compare the done count with the old n; if it finished that batch's last part, nobody woke the uploading thread, which waited for good (Asterwake's
// fix, 2026-12-12: "the upload helper's claim/completion race in up_run (a hang)"). A part is at least ~64 KB of deswizzling, so the lock per part costs nothing
static struct { pthread_mutex_t mu; pthread_cond_t cv, done_cv; _Atomic(up_part *) p; _Atomic uint32_t n, next, done; _Atomic int fail; uint64_t gen; int nth; } UP = {PTHREAD_MUTEX_INITIALIZER, PTHREAD_COND_INITIALIZER, PTHREAD_COND_INITIALIZER};
static pthread_mutex_t g_up_one = PTHREAD_MUTEX_INITIALIZER;   // one parallel upload at a time (another thread's upload runs on its own thread)
static void up_run(void) {   // take parts until none is left
    for (;;) {
        pthread_mutex_lock(&UP.mu);
        uint32_t n = atomic_load(&UP.n), i = atomic_load(&UP.next);
        if (i >= n) { pthread_mutex_unlock(&UP.mu); return; }
        atomic_store(&UP.next, i + 1);
        up_part *q = &atomic_load(&UP.p)[i];
        pthread_mutex_unlock(&UP.mu);
        if (nvn_deswizzle_rows(q->d, q->lv, q->ly, q->src, q->dst, q->pitch, q->y0, q->y1)) { atomic_store(&UP.fail, 1); atomic_store(q->bad, 1); }
        if (atomic_fetch_add(&UP.done, 1) + 1 == n) { pthread_mutex_lock(&UP.mu); pthread_cond_broadcast(&UP.done_cv); pthread_mutex_unlock(&UP.mu); }
    }
}
static void *up_main(void *a) {
    (void)a; pthread_setname_np(pthread_self(), "vk-upload"); vka_fp_host("vk-upload");
    uint64_t seen = 0;
    for (;;) {
        pthread_mutex_lock(&UP.mu); while (UP.gen == seen) pthread_cond_wait(&UP.cv, &UP.mu); seen = UP.gen; pthread_mutex_unlock(&UP.mu);
        up_run();
    }
    return NULL;
}
// 1 = done in parallel (fail: a piece could not be deswizzled); 0 = not here (the caller does it piece by piece)
static int up_parallel(up_part *p, uint32_t n, int *fail) {
    int want = VKA_ENV("DM_VK_UPLOAD_MT", 3); if (want <= 0 || n < 2) return 0;
    if (want > 6) want = 6;
    if (pthread_mutex_trylock(&g_up_one)) return 0;
    while (UP.nth < want) { pthread_t th; if (pthread_create(&th, NULL, up_main, NULL)) break; pthread_detach(th); UP.nth++; }
    if (!UP.nth) { pthread_mutex_unlock(&g_up_one); return 0; }
    pthread_mutex_lock(&UP.mu);
    atomic_store(&UP.fail, 0); atomic_store(&UP.done, 0); atomic_store(&UP.p, p); atomic_store(&UP.next, 0); atomic_store(&UP.n, n); UP.gen++;
    pthread_cond_broadcast(&UP.cv);
    pthread_mutex_unlock(&UP.mu);
    up_run();   // this thread takes parts too
    pthread_mutex_lock(&UP.mu); while (atomic_load(&UP.done) < n) pthread_cond_wait(&UP.done_cv, &UP.mu); atomic_store(&UP.n, 0); pthread_mutex_unlock(&UP.mu);
    *fail = atomic_load(&UP.fail);
    pthread_mutex_unlock(&g_up_one);
    return 1;
}
// The block-linear pieces of a texture of at least DM_VK_UPLOAD_MT_MIN bytes, deswizzled in parallel into their scratch spans and copied; 0 = not taken (the serial path does it)
static int upload_mt(vka_img *im, const tex_t *t, VkCommandBuffer cb, uint64_t *nbytes) {
    const nvn_texdesc *d = &t->d; const vka_fmt *f = &im->f;
    int is3d = d->target == NVN_TEXTURE_TARGET_3D;
    if (vka_nan_on() || im->is_video || (d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)) || f->kind >= 3) return 0;
    uint64_t total = 0; uint32_t npieces = im->levels * im->layers;
    for (uint32_t lv = 0; lv < im->levels; lv++) {
        uint32_t w = im->w >> lv ? im->w >> lv : 1, h = im->h >> lv ? im->h >> lv : 1, z = is3d ? (im->depth >> lv ? im->depth >> lv : 1) : 1;
        total += (uint64_t)((w + f->bw - 1) / f->bw) * f->bpb * ((h + f->bh - 1) / f->bh) * z * im->layers;
    }
    int minb = VKA_ENV("DM_VK_UPLOAD_MT_MIN", 256 << 10);
    if (total < (uint64_t)(minb > 0 ? minb : 1) || npieces > 4096 || VKA_ENV("DM_VK_UPLOAD_MT", 3) <= 0) return 0;
    typedef struct { vka_span s; uint32_t lv, ly, w, h, z, bx, by; size_t pitch; _Atomic int bad; } piece_t;
    piece_t *pc = malloc(npieces * sizeof *pc); up_part *parts = NULL; uint32_t np = 0, cap = 0;
    if (!pc) return 0;
    uint32_t k = 0;
    for (uint32_t lv = 0; lv < im->levels; lv++) {
        if (im->mixed >> lv & 1) continue;   // (a GPU copy's: DM_VK_TEX_MIXED)
        uint32_t w = im->w >> lv ? im->w >> lv : 1, h = im->h >> lv ? im->h >> lv : 1, z = is3d ? (im->depth >> lv ? im->depth >> lv : 1) : 1;
        uint32_t bx = (w + f->bw - 1) / f->bw, by = (h + f->bh - 1) / f->bh; size_t pitch = (size_t)bx * f->bpb, piece = pitch * by * z;
        int rows = nvn_deswizzle_block_rows(d, lv + im->base);   // (the texture's level: image level lv is texture level lv + base, a soft texture's)
        if (rows < 0 || (uint32_t)rows != by) { free(pc); free(parts); return 0; }   // (a shape the serial path reports)
        for (uint32_t ly = 0; ly < im->layers; ly++, k++) {
            piece_t *q = &pc[k]; *q = (piece_t){{0}, lv, ly, w, h, z, bx, by, pitch, 0};
            if (!vka_scratch(piece, 16, &q->s)) goto cut;   // (no scratch: as the serial path, the pieces before it are uploaded)
            // Runs of block rows of at least ~64 KB (all slices of a 3D level in each)
            uint32_t per = (uint32_t)((65536 + pitch * z - 1) / (pitch * z)); if (!per) per = 1;
            for (uint32_t y = 0; y < by; y += per) {
                if (np == cap) { cap = cap ? cap * 2 : 64; up_part *n2 = realloc(parts, cap * sizeof *parts); if (!n2) { free(pc); free(parts); return 0; } parts = n2; }
                parts[np++] = (up_part){d, t->mem, q->s.ptr, pitch, lv + im->base, ly, y, y + per < by ? y + per : by, &q->bad};
            }
        }
    }
cut:;
    int fail = 0;
    if (!up_parallel(parts, np, &fail)) { for (uint32_t i = 0; i < np; i++) if (nvn_deswizzle_rows(parts[i].d, parts[i].lv, parts[i].ly, parts[i].src, parts[i].dst, parts[i].pitch, parts[i].y0, parts[i].y1)) { fail = 1; *parts[i].bad = 1; } }
    free(parts);
    // A piece that could not be deswizzled ends the upload there, as on the serial path: the pieces before it are copied, it and those after it are not
    if (fail) VRED_ONCE("texture serial %llu format %#x target %d: no CPU deswizzle", (unsigned long long)t->serial, d->format, d->target);
    uint64_t bytes = 0;
    for (uint32_t i = 0; i < k; i++) {
        piece_t *q = &pc[i];
        if (atomic_load(&q->bad)) break;
        VkBufferImageCopy c = {q->s.off, q->bx * f->bw, q->by * f->bh, {im->aspect, q->lv, q->ly, 1}, {0, 0, 0}, {q->w, q->h, q->z}};
        vk.vkCmdCopyBufferToImage(cb, q->s.buf, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
        bytes += q->pitch * q->by * q->z;
    }
    free(pc);
    *nbytes = bytes;
    return 1;
}
static int img_own(vka_img *im, VkCommandBuffer cb);
static void upload(vka_img *im, const tex_t *t, VkCommandBuffer cb) {   // (callers hold g_tmu)
    if (im->m.z) img_own(im, cb);   // a CPU write into a zero-shared image's storage (vka_tex_prepare): memory of its own before the upload
    uint64_t t0 = now_ns(), nb = 0; upload_(im, t, cb, &nb);
    atomic_fetch_add_explicit(&g_up_ns, now_ns() - t0, memory_order_relaxed); atomic_fetch_add_explicit(&g_up_bytes, nb, memory_order_relaxed);
}
static void upload_(vka_img *im, const tex_t *t, VkCommandBuffer cb, uint64_t *nbytes) {
    if (!im->vpool && upload_mt(im, t, cb, nbytes)) return;   // (a sparse pool's storage is read through its page table below, never at its address)
    const nvn_texdesc *d = &t->d; const vka_fmt *f = &im->f;
    int linear = im->is_video || (d->flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)), is3d = d->target == NVN_TEXTURE_TARGET_3D;
    if (f->kind >= 3) { VRED_ONCE("depth / stencil textures are not uploaded from guest memory yet (format %#x)", d->format); return; }
    if (linear && (im->levels > 1 || im->layers > 1 || is3d)) { VRED_ONCE("linear texture with levels or layers (format %#x %ux%u): only level 0 uploaded", d->format, d->width, d->height); }
    uint64_t bytes = 0;
    // A sparse pool's texture: gathered from its page table by bands, unmapped ones as zero texels (until 2026-11-03 a copy of its whole range was made first)
    if (im->vpool) { if (!im->vbind) upload_sparse_parts(im, cb, 0, 0, 1, 0); return; }   // (a GPU-written one's content is the GPU's: sparse_bind)
    uint8_t *part = NULL; const uint8_t *src = t->mem;
    for (uint32_t lv = 0; lv < (linear ? 1 : im->levels); lv++) {
        if (im->mixed >> lv & 1) continue;
        uint32_t w = im->w >> lv ? im->w >> lv : 1, h = im->h >> lv ? im->h >> lv : 1, z = is3d ? (im->depth >> lv ? im->depth >> lv : 1) : 1;
        uint32_t bx = (w + f->bw - 1) / f->bw, by = (h + f->bh - 1) / f->bh;
        size_t pitch = (size_t)bx * f->bpb, piece = pitch * by * z;
        for (uint32_t ly = 0; ly < (linear ? 1 : im->layers); ly++) {
            vka_span s; if (!vka_scratch(piece, 16, &s)) { free(part); return; }
            if (linear) { size_t st = im->d.stride ? im->d.stride : d->stride ? d->stride : pitch; for (uint32_t y = 0; y < by; y++) memcpy(s.ptr + y * pitch, src + y * st, pitch); }
            else if (nvn_deswizzle(d, lv + im->base, ly, src, s.ptr, pitch)) { VRED_ONCE("texture serial %llu format %#x target %d: no CPU deswizzle", (unsigned long long)t->serial, d->format, d->target); free(part); return; }   // (image level lv is texture level lv + base: a soft texture's; a sparse pool's go above)
            if (d->format >= 0x79 && d->format <= 0x94 && vka_nan_on()) {   // DM_VK_NANSCAN: all-zero blocks of ASTC textures (an all-zero ASTC block is an error block)
                uint64_t zb = 0, nb = piece / 16; for (uint64_t k = 0; k < nb; k++) if (!mem_any(s.ptr + 16 * k, 16)) zb++;
                const char *dm = getenv("DM_VK_NANSCAN_DUMP"); static _Atomic int nd;   // <format>x<w>: level 0 of such textures written to DM_TEMP (diagnostic, at most 64)
                if (dm && lv == 0 && ly == 0 && (int)strtol(dm, NULL, 16) == d->format && (uint32_t)atoi(strchr(dm, 'x') ? strchr(dm, 'x') + 1 : "0") == im->w && atomic_fetch_add(&nd, 1) < 64) {
                    char fn[512]; snprintf(fn, sizeof fn, "%s/nan-%llu-%#x-%ux%u.blk", getenv("DM_TEMP") ? getenv("DM_TEMP") : "/data/local/tmp", (unsigned long long)t->serial, d->format, w, h);
                    FILE *fo = fopen(fn, "wb"); if (fo) { fwrite(s.ptr, 1, piece, fo); fclose(fo); VLOG("NaN scan: level 0 of serial %llu written to %s", (unsigned long long)t->serial, fn); }
                }
                static _Atomic int nz; if (zb && atomic_fetch_add(&nz, 1) < 64) VLOG("NaN scan: upload of serial %llu format %#x level %u layer %u: %llu of %llu blocks all zero (storage %p)", (unsigned long long)t->serial, d->format, lv, ly, (unsigned long long)zb, (unsigned long long)nb, (const void *)t->mem);
            }
            VkBufferImageCopy c = {s.off, bx * f->bw, by * f->bh, {im->aspect, lv, ly, 1}, {0, 0, 0}, {w, h, z}};
            vk.vkCmdCopyBufferToImage(cb, s.buf, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
            bytes += piece;
            if (!(cb = vka_up_point(cb))) { free(part); *nbytes = bytes; return; }
        }
    }
    free(part);
    *nbytes = bytes;
    static _Atomic int n; if (atomic_fetch_add(&n, 1) < 4) VLOG("texture serial %llu %ux%u format %#x: %llu bytes uploaded from guest memory", (unsigned long long)t->serial, im->w, im->h, d->format, (unsigned long long)bytes);
}

// The object each serial was initialized in (vka_texown.h): a Finalize of a copy of a texture object whose original lives on ends nothing
static nvn_hmap g_tex_own;   // serial -> the texture object nvnTextureInitialize ran on (g_tmu)
static int tex_obj_holds(uintptr_t obj, uint64_t serial) {   // read through the guest's mappings: the game may have freed and unmapped the object
    tex_t seen; dm_guest_read_mapped(&seen, obj, sizeof seen);
    return seen.magic == MAGIC('T', 'E', 'X', 0) && seen.serial == serial;
}
void mtl_tex_init(const tex_t *t) { if (!t || !t->serial) return; pthread_mutex_lock(&g_tmu); vto_own(&g_tex_own, t->serial, t); pthread_mutex_unlock(&g_tmu); }
int mtl_tex_release(tex_t *t) {
    if (!t->serial) return 0;
    pthread_mutex_lock(&g_tmu);
    if (!vto_release(&g_tex_own, t->serial, t, tex_obj_holds)) {
        static _Atomic uint64_t n; uint64_t k = atomic_fetch_add(&n, 1) + 1;
        if (k <= 4 || !(k & (k - 1))) VLOG("texture serial %llu: Finalize of a copy of its texture object, the original still holds it: its image stays (%llu so far)", (unsigned long long)t->serial, (unsigned long long)k);
        pthread_mutex_unlock(&g_tmu); return 0;
    }
    smap_ent *e = map_get(t->serial); vka_img *im = e ? e->im : NULL;
    if (e) map_del(t->serial);
    cpuw_take(t->serial, 0);
    if (im) { im->fin = im->refs > 1; g_park_ok = 1; unref_locked(im); g_park_ok = 0; }   // (DM_VK_IMG_PARK: the image may wait for a texture object of the same storage and shape)
    pthread_mutex_unlock(&g_tmu); return 1;
}
// Linear textures the GPU wrote in this submission. Metal makes a linear texture on the pool buffer, so what the GPU renders there is in guest memory for the CPU to read
// (agl reads small linear render targets back on the CPU, such as a 1x1 R16F one in Donkey Kong Bananza's level); here the image is copied back into the storage
static vka_img **g_wb; static int g_nwb, g_wbcap;
// A linear texture whose GPU writes are copied back into its storage (vka_tex_writeback): one level-free, single-sample colour texture of plain texels
static int img_wb_kind(const vka_img *im) { return (im->d.flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)) && im->mem && im->samples == 1 && im->f.kind < 3 && im->f.bw == 1; }
// Render-written mips of storage-backed 2D block-linear textures, copied back into their storage (tiled_wb_record). Packing on the GPU keeps
// the pool bytes in queue order and makes them visible to guest CPU fence waiters.
static void wb_queue_locked(vka_img *im) {
    if (im->wb_pending) return;
    if (g_nwb == g_wbcap) {
        int cap = g_wbcap ? 2 * g_wbcap : 32;
        vka_img **queue = realloc(g_wb, (size_t)cap * sizeof *queue);
        if (!queue) return;
        g_wb = queue;
        g_wbcap = cap;
    }
    im->wb_pending = 1;
    im->refs++;
    g_wb[g_nwb++] = im;
}

static void wb_cancel_locked(vka_img *im) {
    if (!im->wb_pending) return;
    for (int i = 0; i < g_nwb; i++) {
        if (g_wb[i] != im) continue;
        // Leave the other writes in recording order. Forced eviction drops this reference.
        g_wb[i] = NULL;
        break;
    }
    im->wb_pending = 0;
    im->tiled_wb_levels = 0;
}

static int tiled_wb_kind(const vka_img *im) {
    unsigned pf;
    int sparse;
    unsigned flags = im->d.flags;
    return im->track && im->mem && im->samples == 1 && im->layers == 1
        && im->d.target == NVN_TEXTURE_TARGET_2D && im->w == im->d.width && im->h == im->d.height
        && im->f.kind < 3 && im->f.bw == 1 && im->f.bh == 1
        && im->f.bpb && !(im->f.bpb & (im->f.bpb - 1))
        && !(flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET
                      | NVN_TEXTURE_FLAGS_SPARSE | NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_IMAGE))
        && im->pgen && nvn_pool_live(im->pool, &pf, &sparse) == im->pgen
        && !sparse && !(pf & (NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_VIRTUAL));
}

static VkPipeline g_tiled_wb_pipe;
static VkPipelineLayout g_tiled_wb_layout;
static int tiled_wb_pipeline(void) {
    static int attempted;
    if (attempted) return g_tiled_wb_pipe != VK_NULL_HANDLE;
    attempted = 1;
    VkDescriptorSetLayoutBinding bindings[2] = {
        {0, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
        {1, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_COMPUTE_BIT, NULL},
    };
    VkDescriptorSetLayoutCreateInfo di = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO,
        .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_PUSH_DESCRIPTOR_BIT_KHR,
        .bindingCount = 2, .pBindings = bindings};
    VkDescriptorSetLayout set;
    if (vk.vkCreateDescriptorSetLayout(V.dev, &di, NULL, &set)) return 0;
    VkPushConstantRange push = {VK_SHADER_STAGE_COMPUTE_BIT, 0, 9 * sizeof(uint32_t)};
    VkPipelineLayoutCreateInfo li = {VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO,
        .setLayoutCount = 1, .pSetLayouts = &set, .pushConstantRangeCount = 1, .pPushConstantRanges = &push};
    VkResult rc = vk.vkCreatePipelineLayout(V.dev, &li, NULL, &g_tiled_wb_layout);
    vk.vkDestroyDescriptorSetLayout(V.dev, set, NULL);
    if (rc) return 0;
    VkShaderModuleCreateInfo si = {VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO,
        .codeSize = sizeof SPV_BLOCK_LINEAR, .pCode = SPV_BLOCK_LINEAR};
    VkShaderModule module;
    rc = vk.vkCreateShaderModule(V.dev, &si, NULL, &module);
    if (rc) {
        vk.vkDestroyPipelineLayout(V.dev, g_tiled_wb_layout, NULL);
        g_tiled_wb_layout = VK_NULL_HANDLE;
        return 0;
    }
    VkComputePipelineCreateInfo ci = {VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO,
        .stage = {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO,
                  .stage = VK_SHADER_STAGE_COMPUTE_BIT, .module = module, .pName = "main"},
        .layout = g_tiled_wb_layout};
    rc = vk.vkCreateComputePipelines(V.dev, VK_NULL_HANDLE, 1, &ci, NULL, &g_tiled_wb_pipe);
    vk.vkDestroyShaderModule(V.dev, module, NULL);
    if (rc) {
        g_tiled_wb_pipe = VK_NULL_HANDLE;
        vk.vkDestroyPipelineLayout(V.dev, g_tiled_wb_layout, NULL);
        g_tiled_wb_layout = VK_NULL_HANDLE;
    }
    return rc == VK_SUCCESS;
}

static int mip_wb_kind(const vka_img *im) {
    unsigned pf = 0;
    int sparse = 0;
    return im->d.flags == NVN_TEXTURE_FLAGS_MINIMAL_LAYOUT && im->levels > 1 && im->levels <= 32
        && im->d.target == NVN_TEXTURE_TARGET_2D && !im->d.pkg_layout
        && im->track && im->span && im->from_mem && im->mem
        && im->L.size && im->L.size <= VKTL_PARK_ONCE_MAX && !im->L.tileH && !im->L.tileD
        && im->samples == 1 && im->layers == 1 && im->depth == 1
        && im->w == im->d.width && im->h == im->d.height && im->levels == im->d.levels
        && im->f.kind < 3 && im->f.bw == 1 && im->f.bh == 1 && im->L.bpb == im->f.bpb
        && (im->f.bpb == 1 || im->f.bpb == 2 || im->f.bpb == 4)
        && !im->par && !im->nkids && !im->rs && !im->is_video && !im->wt && !im->vpool && !im->m.z
        && !im->base && !im->soft && (im->usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT)
        && im->pgen && nvn_pool_live(im->pool, &pf, &sparse) == im->pgen
        && !sparse && (pf & NVN_MEMORY_POOL_FLAGS_CPU_CACHED)
        && !(pf & (NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_VIRTUAL));
}

static void redo_add_locked(vka_img *im);
static int tiled_wb_record(VkCommandBuffer cb, vka_img *im, uint32_t levels) {
    int mip_mode = !VKA_ENV("DM_VK_TILED_WB", 0) && VKA_ENV("DM_VK_MIP_WRITEBACK", 0);
    if (mip_mode) {
        if (!mip_wb_kind(im)) return 2;
        // Skip silently if a CPU edit already overwrote this storage since the image's stamp.
        if (nvn_dirty_since_span(im->span, im->mem, im->L.size, im->stamp)) return 2;
        // Reject if any competing GPU-written or active image overlaps; allow older never-written single-level tracked readers and schedule them to refresh.
        uintptr_t a = (uintptr_t)im->mem; uint64_t n = im->L.size;
        for (int i = 0; i < g_nlive; i++) {
            vka_img *other = g_live[i];
            if (other == im || !other->mem || !vktl_ranges_overlap(a, n, (uintptr_t)other->mem, other->L.size)) continue;
            int reader = other->pool == im->pool && other->pgen == im->pgen && other->span == im->span
                && other->track && other->from_mem && other->levels == 1
                && !other->gpu_owned && !other->wr_frame && other->last_frame <= im->wr_frame
                && !other->wt && !other->wb_pending && !other->holds && !other->par && !other->nkids
                && !other->vpool && !other->is_video;
            if (!reader) return 2;
        }
        for (int i = 0; i < g_nlive; i++) {
            vka_img *other = g_live[i];
            if (other != im && other->mem && vktl_ranges_overlap(a, n, (uintptr_t)other->mem, other->L.size) && !other->gpu_owned)
                redo_add_locked(other);
        }
    } else if (!tiled_wb_kind(im)) return 0;
    if (!tiled_wb_pipeline()) return 0;
    VkDeviceSize align = V.props.limits.minStorageBufferOffsetAlignment;
    VkDeviceSize dst_off;
    VkBuffer dst;
    if (!vka_addr((uintptr_t)im->mem, im->L.size, &dst, &dst_off, NULL) || dst_off % 4) {
        static _Atomic unsigned misses;
        if (atomic_fetch_add(&misses, 1) < 8)
            VLOG("block-linear texture %ux%u format %#x: no placed storage at %p", im->w, im->h, im->d.format, im->mem);
        return 0;
    }
    VkDeviceSize dst_base = dst_off / align * align;
    VkDeviceSize dst_bytes = dst_off - dst_base + im->L.size;
    if (dst_bytes > V.props.limits.maxStorageBufferRange) return 0;

    VkBufferImageCopy copies[32];
    uint32_t geometry[32][9], count = 0;
    VkDeviceSize size = 0;
    for (uint32_t lv = 0; lv < im->levels && lv < 32; lv++) {
        if (!(levels & (UINT32_C(1) << lv))) continue;
        uint32_t row, rows, slices, bpb;
        uint64_t base;
        unsigned th, td;
        if (nvn_deswizzle_geom(&im->d, lv, 0, &row, &rows, &slices, &base, &th, &td, &bpb)
            || td || slices != 1 || bpb != im->f.bpb || base % 4) return 0;
        uint32_t gobs = nvn_tex_level_gobs(&im->d, lv);
        uint64_t bytes = (uint64_t)gobs * ((rows + (8u << th) - 1) >> (3 + th)) * (512u << th);
        if (!gobs || base + bytes > im->L.size
            || (bytes / 4 + 63) / 64 > V.props.limits.maxComputeWorkGroupCount[0]) return 0;
        uint32_t pitch = (row + 3) & ~3u;
        size = (size + 15) & ~(VkDeviceSize)15;
        copies[count] = (VkBufferImageCopy){size, pitch / bpb, 0,
            {VK_IMAGE_ASPECT_COLOR_BIT, lv, 0, 1}, {0, 0, 0}, {row / bpb, rows, 1}};
        uint32_t g[] = {size / 4, (dst_off - dst_base + base) / 4, row, pitch / 4, rows,
                        gobs, th, bytes / 4, (uint32_t)nvn_gob_order(&im->d)};
        memcpy(geometry[count++], g, sizeof g);
        size += (VkDeviceSize)pitch * rows;
    }
    vka_span staging;
    if (!count || size > V.props.limits.maxStorageBufferRange
        || !vka_scratch(size, align > 16 ? align : 16, &staging)) return 0;
    for (uint32_t i = 0; i < count; i++) copies[i].bufferOffset += staging.off;

    vka_barrier(cb);
    vk.vkCmdCopyImageToBuffer(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, staging.buf, count, copies);
    VkMemoryBarrier barrier = {VK_STRUCTURE_TYPE_MEMORY_BARRIER,
        .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT};
    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT,
                            0, 1, &barrier, 0, NULL, 0, NULL);
    VkDescriptorBufferInfo buffers[2] = {{staging.buf, staging.off, size}, {dst, dst_base, dst_bytes}};
    VkWriteDescriptorSet writes[2];
    for (uint32_t i = 0; i < 2; i++)
        writes[i] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstBinding = i,
            .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &buffers[i]};
    vk.vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_tiled_wb_pipe);
    vk.vkCmdPushDescriptorSetKHR(cb, VK_PIPELINE_BIND_POINT_COMPUTE, g_tiled_wb_layout, 0, 2, writes);
    for (uint32_t i = 0; i < count; i++) {
        vk.vkCmdPushConstants(cb, g_tiled_wb_layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof geometry[i], geometry[i]);
        vk.vkCmdDispatch(cb, (geometry[i][7] + 63) / 64, 1, 1);
    }
    // Recorded into the replay's own command buffer (also mid-submission, before an OP_COPY_B2B: vka_tex_mip_flush_copy): this push disturbed set 0 of the compute
    // bind point, so the replay must forget its last push. Without this the game's next dispatch with the same descriptors skipped its push (DM_VK_PUSH_DEDUP) or
    // pushed only the changed ones (DM_VK_PUSH_DELTA) and ran on this write-back's buffers: one frame of wrong lighting data (Ocarina of Time's cyan reflection flashes)
    vka_dyn_invalidate();
    im->wb_fence = vka_fence_last();
    static _Atomic unsigned logs;
    unsigned n = atomic_fetch_add(&logs, 1);
    if (n < 16 || !(n & 255))
        VLOG("block-linear write-back #%u serial %llu %ux%u format %#x mips %#x at %p%s",
             n + 1, (unsigned long long)im->serial, im->w, im->h, im->d.format, levels, im->mem, mip_mode ? " (DM_VK_MIP_WRITEBACK)" : "");
    return 1;
}

// ---------- Textures filled in two ways (DM_VK_TEX_MIXED) ----------
// Unreal streams a texture in as a new, larger one: its small levels are copied on the GPU out of the texture it had, its large ones are read from the file into the new one's storage by
// the CPU, before or after that copy. A GPU write made the whole image the GPU's (gpu_owned), so what the CPU read in later was never uploaded: 50 of Orbitals' material textures had
// their large levels empty (a frame capture, 2026-12-26: seven levels of 64 texels and less right, the storage full of the artwork), and its walls, ground and characters were black. With this
// the image keeps the levels copies wrote (im->mixed), and the others go on following the storage: uploads leave a marked level out. A draw, clear or shader store ends it (the image is the
// GPU's then, as before). It stays gpu_owned for everything else: its copied levels are nowhere but in the image, so it is not evicted; and it is not kept for a later texture over
// the same storage (park, tex_get), whose levels are its own. Of one layer, more than one level, a pool the dirty tracking follows
static void redo_add_locked(vka_img *im);
void vka_img_copied(vka_img *im, uint32_t lv, const char *file, int line) {
    if (!im) return;
    uint32_t m = 0;
    if (VKA_ENV("DM_VK_TEX_MIXED", 0) && !im->par && !im->is_video && lv < 32 && im->levels > 1 && im->layers == 1 && im->samples == 1 && im->f.kind < 3 && im->mem && !im->vpool && !im->vbind && !im->soft && !img_pool_dead(im)
        && !(im->d.flags & (NVN_TEXTURE_FLAGS_IMAGE | NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_SPARSE | NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)) && (!im->gpu_owned || im->mixed)
        && nvn_dirty_span(im->mem, im->L.size)) m = im->mixed | 1u << lv;
    vka_img_written_at(im, -1, file, line);
    if (!m) return;
    pthread_mutex_lock(&g_tmu);
    int first = !im->track; im->mixed = m; im->from_mem = 1;
    if (first) redo_add_locked(im);   // (made with its storage still empty: followed from the next prepare on, which reads what is there by then)
    static uint64_t n; if (first || !(m & (m - 1))) { uint64_t k = ++n; if (k <= 4 || !(k & (k - 1))) VLOG("texture serial %llu %ux%u levels %u format %#x: level %u copied on the GPU, the others follow its storage (%llu such so far, DM_VK_TEX_MIXED)", (unsigned long long)im->serial, im->w, im->h, im->levels, im->d.format, lv, (unsigned long long)k); }
    pthread_mutex_unlock(&g_tmu);
}

void vka_img_written_at(vka_img *im, int color_level, const char *file, int line) {
    if (!im) return;
    if (im->par) {
        vka_img_written_at(im->par, color_level >= 0 ? color_level + (int)im->lvk : -1, file, line);
        color_level = -1;   // the Vulkan subresource belongs to the parent
    }
    if (im->is_video) return;
    pthread_mutex_lock(&g_tmu);
    // A zero-shared image must have memory of its own before any write (vka_tex_own at the write's site): this one did not, so every image sharing its memory sees the write
    if (im->m.z) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VRED("zero-shared image serial %llu %ux%u format %#x written at %s:%d without memory of its own (a write path without vka_tex_own): the images that share its memory see the write",
                                                                            (unsigned long long)im->serial, im->w, im->h, im->d.format, file, line); }
    if (!im->gpu_owned && im->m.size >= big_min()) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 64)   // large images: the first GPU write (DM_VK_BIGIMG_MB)
        VLOG("large image serial %llu %ux%u layers %u format %#x (%.1f MiB): first GPU write at frame %llu (%s:%d), sampled by %u draws before, %u other textures over its storage", (unsigned long long)im->serial,
             im->w, im->h, im->layers, im->d.format, im->m.size / 1048576.0, (unsigned long long)vka_frame(), file, line, im->nsamp, im->novl); }
    im->superseded = 0;   // (written again: a clear of another image covered an older content)
    im->gpu_owned = 1; im->gstale = 0; im->mixed = 0;
    { uint64_t f = vka_frame(); if (im->wr_frame != f) { im->wr_run = im->wr_frame && f - im->wr_frame <= VKTL_KEEP_FRAMES ? im->wr_run + 1 : 1; im->wr_prev = im->wr_frame; im->wr_frame = f; } }   // (vka_draw.c pass_redrawn; wr_run: Parked images)
    im->wr_seq++;   // (every GPU write: a 3D texture's 2D-array copy is made again after one, vol2d)
    im->last_fence = vka_fence_last();
    if (img_wb_kind(im)) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 32)   // which GPU writes a copied-back linear texture takes (the copy-back covers the whole image)
        VLOG("linear texture serial %llu %ux%u format %#x: GPU write at frame %llu (%s:%d)%s", (unsigned long long)im->serial, im->w, im->h, im->d.format,
             (unsigned long long)vka_frame(), file, line, im->wb_pending ? ", a copy-back already queued" : ""); }
    if (img_wb_kind(im)) wb_queue_locked(im);   // a linear copy-back, or below the render-written mips of a block-linear texture
    else if (color_level >= 0 && color_level < 32 && V.push_desc
             && VKA_ENV("DM_VK_TILED_WB", 0) && tiled_wb_kind(im)) {   // off by default until the compute pass's GPU cost per submission is measured (DM_VK_TILED_WB=1 on)
        wb_queue_locked(im);
        if (im->wb_pending) im->tiled_wb_levels |= UINT32_C(1) << color_level;
    } else if (V.push_desc && VKA_ENV("DM_VK_MIP_WRITEBACK", 0) && mip_wb_kind(im)) {
        // Small minimally-tiled GPU-painted mip chains (<= 1 MiB, CPU_CACHED): write painted mips back into guest storage so CPU copies/moves see them.
        wb_queue_locked(im);
        if (im->wb_pending) {
            uint32_t mask = im->levels >= 32 ? ~UINT32_C(0) : (UINT32_C(1) << im->levels) - 1u;
            im->tiled_wb_levels |= (color_level >= 0 && color_level < 32) ? (UINT32_C(1) << color_level) : mask;
        }
    }
    pthread_mutex_unlock(&g_tmu);
}
void vka_tex_writeback(VkCommandBuffer cb) {
    pthread_mutex_lock(&g_tmu);
    int any = 0;
    for (int i = 0; i < g_nwb; i++) {
        vka_img *im = g_wb[i];
        if (!im) continue;   // cancelled (wb_cancel_locked); block-linear mips are packed by tiled_wb_record
        im->wb_pending = 0;
        if (im->tiled_wb_levels) {
            int r = tiled_wb_record(cb, im, im->tiled_wb_levels);
            if (r == 1) any = 0;   // its compute pass wrote guest storage: a later linear copy-back takes its own barrier
            else if (r == 0) VRED_ONCE("block-linear texture serial %llu %ux%u format %#x: rendered mips %#x not written back into its storage: the CPU reads what it held",
                           (unsigned long long)im->serial, im->w, im->h, im->d.format, im->tiled_wb_levels);
            im->tiled_wb_levels = 0;
            unref_locked(im);
            continue;
        }
        uint32_t bpb = im->f.bpb, h = im->h; size_t row = im->d.stride ? im->d.stride : (size_t)im->w * bpb;
        // The copy needs the storage in one buffer per region, and a row must not be split: a pool placed by parts, a part joined or given back, or any other split of the run leaves the
        // storage in several segments. Ask per contiguous run of rows (vka_addr_run answers for the segment that holds the address) and copy each run into its own buffer: a run that
        // ends inside a row, or a row not in placed memory at all, is the only case left to refuse.
        size_t align = bpb % 4 ? 4 * (size_t)bpb : bpb;
        VkBufferImageCopy cs[8]; VkBuffer cbuf[8]; int nrun = 0, bad = (im->pgen && nvn_pool_live(im->pool, NULL, NULL) != im->pgen) || row % bpb;
        for (int r = 0; r < (int)h && !bad; ) {
            VkBuffer b = VK_NULL_HANDLE; VkDeviceSize o = 0;
            uint64_t got = vka_addr_run((uint64_t)(uintptr_t)im->mem + (uint64_t)r * row, (uint64_t)row * (h - (uint32_t)r), &b, &o);
            uint64_t rows = got / row;
            if (!got || !rows || !b || o % align) { bad = 1; break; }
            if (rows > h - (uint32_t)r) rows = h - (uint32_t)r;
            if (nrun == (int)(sizeof cs / sizeof *cs)) { bad = 1; break; }
            cs[nrun] = (VkBufferImageCopy){o, (uint32_t)(row / bpb), (uint32_t)rows, {im->aspect, 0, 0, 1}, {0, (int32_t)r, 0}, {im->w, (uint32_t)rows, 1}};
            cbuf[nrun++] = b; r += (int)rows;
        }
        if (bad) { char segs[160]; vka_mem_describe((uint64_t)(uintptr_t)im->mem, segs, sizeof segs);
            VRED_ONCE("linear texture serial %llu (format %#x, row %zu): cannot be copied back into its storage (%s): the CPU reads what it held", (unsigned long long)im->serial, im->d.format, row, segs);
            unref_locked(im); continue; }
        if (!any) { vka_barrier(cb); any = 1; }
        for (int k = 0; k < nrun; k++) vk.vkCmdCopyImageToBuffer(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, cbuf[k], 1, &cs[k]);
        im->wb_fence = vka_fence_last();   // (the submission this copy is recorded in, as vka_img_written's last_fence: vka_wbfollow.h)
        static _Atomic int n; if (atomic_fetch_add(&n, 1) < 4) VLOG("linear texture serial %llu %ux%u format %#x: the GPU's content copied back into its storage", (unsigned long long)im->serial, im->w, h, im->d.format);
        unref_locked(im);
    }
    g_nwb = 0;
    pthread_mutex_unlock(&g_tmu);
}
// Before an OP_COPY_B2B copies a small GPU-painted minimally-tiled mip chain to a new guest address, flush its painted mips
// into its placed source storage so the buffer copy carries the painted levels into the destination.
void vka_tex_mip_flush_copy(VkCommandBuffer cb, uint64_t src, uint64_t n) {
    if (!cb || !n || n > VKTL_PARK_ONCE_MAX || !V.push_desc || !VKA_ENV("DM_VK_MIP_WRITEBACK", 0)) return;
    pthread_mutex_lock(&g_tmu);
    vka_img *hit = NULL;
    int lk;
    for (vka_img *im = live_first((const uint8_t *)(uintptr_t)src, &lk); im; im = live_next(im, (const uint8_t *)(uintptr_t)src, &lk)) {
        if ((uint64_t)(uintptr_t)im->mem == src && im->L.size == n && im->gpu_owned && mip_wb_kind(im)) { hit = im; break; }
    }
    if (hit) {
        uint32_t mask = hit->levels >= 32 ? ~UINT32_C(0) : (UINT32_C(1) << hit->levels) - 1u;
        if (tiled_wb_record(cb, hit, mask) == 1) {
            VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER,
                .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT};
            vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
        }
    }
    pthread_mutex_unlock(&g_tmu);
}
int mtl_tex_gpu_owned(uint64_t serial) {   // hle_nvn.c nvn_ft_poll: the GPU has written the image (render target, copy or clear destination)
    pthread_mutex_lock(&g_tmu); smap_ent *e = map_get(serial); int r = e && e->im && (e->im->gpu_owned || (e->im->par && e->im->par->gpu_owned)); pthread_mutex_unlock(&g_tmu); return r;
}
unsigned mtl_cpu_tex_count(void) {   // live images whose content follows their storage
    pthread_mutex_lock(&g_tmu); unsigned n = 0; for (int i = 0; i < g_nlive; i++) n += g_live[i]->track && !g_live[i]->gpu_owned; pthread_mutex_unlock(&g_tmu); return n;
}
void mtl_pkg_stats(uint64_t *uploads, uint64_t *reuploads) { if (uploads) *uploads = g_st_up[ST_TRACK] + g_st_up[ST_FILL] + g_st_up[ST_SPARSE]; if (reuploads) *reuploads = g_reup; }
// The CPU wrote the texture's storage: uploaded at its first use, or again at the next submission unless the GPU has written it since (then the GPU's content wins)
static uint64_t *g_redo; static int g_nredo, g_redocap;
static void redo_add_locked(vka_img *im) {   // (g_tmu held) its guest storage holds a write the next prepare must read again
    if (im && im->par) im = im->par;   // (a level child's storage is its parent's: the parent is uploaded)
    if (!im || (im->gpu_owned && !im->mixed) || im->cpu_dirty) return;
    im->cpu_dirty = 1;
    if (g_nredo == g_redocap) { g_redocap = g_redocap ? g_redocap * 2 : 64; g_redo = realloc(g_redo, (size_t)g_redocap * sizeof *g_redo); }
    g_redo[g_nredo++] = im->serial;
}
void mtl_tex_cpu_written(const tex_t *t) {
    pthread_mutex_lock(&g_tmu);
    smap_ent *e = map_get(t->serial);
    if (!e) cpuw_take(t->serial, 1);
    else redo_add_locked(e->im);
    pthread_mutex_unlock(&g_tmu);
}

typedef struct {
    vka_img *im;
    uint32_t level, layer;
    int32_t x, y, z;
    uint32_t w, h;
    uint8_t *data;
    size_t size;
    int copied;   // the drain recorded its copy (two copies over the same texels need a barrier between them)
} tex_region_write_t;
// Whether a region copy already recorded in this prepare writes texels this one also writes: the copies must then be separated by a barrier, since a write-after-write hazard
// between two transfer commands has no order of its own (a tile baked twice in one frame must keep the game's order)
static int reg_write_overlap(const tex_region_write_t *a, const tex_region_write_t *b) {
    if (!a->copied || a->im != b->im || a->level != b->level || a->layer != b->layer) return 0;
    return a->x < b->x + (int32_t)b->w && b->x < a->x + (int32_t)a->w && a->y < b->y + (int32_t)b->h && b->y < a->y + (int32_t)a->h;
}
static tex_region_write_t *g_reg_writes;
static int g_nreg_writes, g_reg_writes_cap;

void mtl_tex_write_region(const tex_t *t, unsigned level, unsigned layer0, const NVNcopyRegion *r, const uint8_t *src, size_t row, size_t img) {
    if (!t || !r || !src) return;
    pthread_mutex_lock(&g_tmu);
    smap_ent *e = map_get(t->serial);
    vka_img *im = e ? e->im : NULL;
    if (!im) {
        cpuw_take(t->serial, 1);
        pthread_mutex_unlock(&g_tmu);
        return;
    }
    if (im->gpu_owned || img_pool_dead(im)) {
        pthread_mutex_unlock(&g_tmu);
        return;
    }
    // A texture the game updates through WriteTexels gets its content from those writes (the region copies below, or a whole re-upload): it stops following its pages. Tracking
    // it write-protected the pool memory around it, which is shared with command memory, and a large atlas faulted tens of thousands of times (Splatoon Raiders: 57,000 faults,
    // texture prepare 65-79 ms; untracked 5,900 and 1 ms). Its protected pages fault once each and are not protected again. A game that also fills the texture with plain CPU
    // stores is not followed from here on: if one exists, this is where it shows (the texture stays as WriteTexels left it)
    if (im->track || im->mode == ST_TRACK) { im->track = 0; im->mode = ST_FILL; }
    im->wt = 1;
    const vka_fmt *f = &im->f;
    int nz = r->depth ? r->depth : 1;
    // The raw guest bytes are only the image's texels when no conversion lies between them (depth/stencil, video, a mapped format: the whole-image upload handles those),
    // and only valid Vulkan usage inside the image: otherwise the storage holds the write and the next prepare reads all of it
    uint32_t lw = im->w >> level ? im->w >> level : 1, lh = im->h >> level ? im->h >> level : 1;
    // (an image from a finer texture level, a soft or sparse texture's: im->base, its levels are not the texture's; the whole re-upload maps them)
    if (f->kind >= 3 || im->m.z || im->is_video || im->base || level >= im->levels || layer0 + (unsigned)r->zoffset + (unsigned)nz > im->layers ||
        r->xoffset < 0 || r->yoffset < 0 || r->width <= 0 || r->height <= 0 ||
        (uint64_t)r->xoffset + (uint64_t)r->width > lw || (uint64_t)r->yoffset + (uint64_t)r->height > lh) {
        redo_add_locked(im);
        pthread_mutex_unlock(&g_tmu);
        return;
    }
    uint32_t bx = (r->width + f->bw - 1) / f->bw;
    uint32_t by = (r->height + f->bh - 1) / f->bh;
    size_t row_bytes = (size_t)bx * f->bpb;
    size_t slice_bytes = row_bytes * by;
    size_t src_row = row ? row : row_bytes;
    size_t src_img = img ? img : src_row * by;
    if (!slice_bytes) {
        pthread_mutex_unlock(&g_tmu);
        return;
    }
    for (int z = 0; z < nz; z++) {
        uint8_t *data = malloc(slice_bytes);
        if (!data) {
            // the storage holds the write; the next prepare re-reads all of it. Slices queued before this one stay queued: they are copied first and the re-upload follows
            // in the same order, so the image ends with the storage's content either way
            redo_add_locked(im);
            break;
        }
        for (uint32_t y = 0; y < by; y++) {
            memcpy(data + (size_t)y * row_bytes,
                   src + (size_t)z * src_img + (size_t)y * src_row,
                   row_bytes);
        }
        if (g_nreg_writes == g_reg_writes_cap) {
            g_reg_writes_cap = g_reg_writes_cap ? g_reg_writes_cap * 2 : 32;
            g_reg_writes = realloc(g_reg_writes, (size_t)g_reg_writes_cap * sizeof *g_reg_writes);
        }
        g_reg_writes[g_nreg_writes++] = (tex_region_write_t){
            .im = im,
            .level = level,
            .layer = layer0 + (unsigned)(r->zoffset + z),
            .x = r->xoffset,
            .y = r->yoffset,
            .z = 0,
            .w = (uint32_t)r->width,
            .h = (uint32_t)r->height,
            .data = data,
            .size = slice_bytes,
        };
        im->refs++;
    }
    pthread_mutex_unlock(&g_tmu);
}

// ---------- Descriptor tables ----------
// One update-after-bind set: binding 0 the texture pool (sampled images, up to 2^20), 1 the sampler pool (up to 4096), 2 images (storage). A registration writes its slot at the next
// submission. Nothing draws yet, so no command buffer holds the set while it is written
static samp_par *g_sreg; static int g_nsreg;
static int *g_sdirty; static int g_nsd, g_sdcap;
static uint8_t *g_sdflag;
static VkDescriptorSetLayout g_dsl; static VkDescriptorPool g_dpool; static VkDescriptorSet g_set;
static uint32_t g_ntex_slots, g_nsamp_slots, g_nimg_slots;
typedef struct { samp_par p; VkSampler s; } samp_ent; static samp_ent *g_samp; static int g_nsamp;
static VkSampler *g_sres; static int g_nsres;   // the sampler of each registered ID, found once per registration (sampler_of searches every distinct sampler)
static VkImageView g_null_view;

// ---------- Texture pool reads (DM_VK_POOL_FB) ----------
// A shader whose texture handle the translator could not trace to a slot reads the pool (set 1 binding 0) at an ID the host never sees: agl / gsys lit materials read their
// lightmaps from handles in material records in a storage buffer. A pool slot names only an image already made (write_tex), and no draw binds those textures, so they were
// never made (Ocarina of Time's black walls in Link's house); making an image for every registered texture instead (DM_VK_EAGER_TEX=1) made 6,000 images, 3-4.5 GiB, and
// Android's low-memory killer closed the game (issue #97). Here the GPU reports the IDs it reads: every module made carries vka_spv_pool_fb's code (vka_shader.c hook), which
// sets bit id of a 2^20-bit bitmap (set VKA_POOL_FB_SET binding VKA_POOL_FB_BINDING, a set of its own) before each pool read. Each submission with a draw or dispatch that reads the pool ends with the
// bitmap's first ceil(registered IDs / 8) bytes copied into a host-visible ring slot and then, behind a barrier, the bitmap cleared (vka_tex_pfb_commit); the next vka_tex_prepare after that
// submission's fence takes the slot (pfb_consume_locked). An ID read whose slot holds the null view is written again at this submission with its image made (PFB_WANT:
// write_tex makes it, as a draw's first use would); an ID read whose slot names its image stamps that image used (last_frame, last_fence), so the image cache's LRU prune
// treats pool reads as uses. An image no longer read goes as any other; its slot gets the null view, and a later read makes it again (one frame of the null view). A
// texture first read through the pool reads 0 for the frame that reports it. Memory: the bitmap 128 KiB and the ring 8 x 128 KiB of host-visible memory, a byte per ID.
// The bitmap has a set of its own, bound with the pool's set in one call: in the pool's set (as binding 3 after its 2^20 sampled images, 2^12 samplers and 2^16 storage
// images) Qualcomm's driver never wrote it (0x8034a02c: no bit in 3,602 readbacks; the probe pfbbisect: not written beside 2^20 sampled images, written beside 2^19 or
// fewer, and written in another set), while Turnip did.
// DM_VK_POOL_FB (restart): 1 (default) on, 0 off (the pool's reads name only images made otherwise, as 0.2.2-0.2.7); DM_VK_POOL_FB_EARLY=0: no pixel module gets early
// depth tests (each one that reads the pool then runs its tests after shading). Needs fragmentStoresAndAtomics and update-after-bind storage buffers beyond set 0's
// (a vertex-pipeline module also vertexPipelineStoresAndAtomics, else it reports nothing). Idea and bitmap layout after Anka Native's texture-use feedback (MIT, copyright 2026
// seedds and 2026 EddizEge), which needs a library built with it; here no library change
enum { PFB_BYTES = 1 << 17, PFB_RING = 8, PFB_WANT = 1, PFB_NULL = 2, PFB_MADE = 4 };
static _Atomic int g_pfb = -1;   // -1 not decided; 0 off; 1 on (the bitmap and the ring made)
static vka_span g_pfb_map, g_pfb_ring;
static VkDescriptorSetLayout g_pfb_dsl; static VkDescriptorPool g_pfb_dpool; static VkDescriptorSet g_pfb_set;   // the bitmap's set (made in bindless_init)
static struct { uint64_t fence; uint32_t n; int busy, direct; } g_pfb_r[PFB_RING];   // (under g_tmu)
static VkDescriptorSet g_pfb_direct[PFB_RING];
static int g_pfb_slot = -1;
static _Atomic int g_pfb_any;   // the submission being recorded has a draw or dispatch that reads the pool
static uint32_t *g_pfb_last;   // (under g_tmu) per texture ID: the frame a pool read of it was last reported in
static uint8_t *g_pfb_st;   // (under g_tmu) per texture ID: PFB_WANT, PFB_NULL (its slot was last written with the null view)
static uint64_t g_pfb_nrb, g_pfb_skip, g_pfb_hits, g_pfb_wants, g_pfb_made, g_pfb_made_b, g_pfb_again, g_pfb_logged, g_pfb_ndirect;
static int pfb_avail(void) {
    int v = atomic_load(&g_pfb);
    if (v >= 0) return v;
    static pthread_mutex_t mu = PTHREAD_MUTEX_INITIALIZER;
    pthread_mutex_lock(&mu);
    if ((v = atomic_load(&g_pfb)) >= 0) { pthread_mutex_unlock(&mu); return v; }
    v = VKA_ENV("DM_VK_POOL_FB", 1) != 0 && V.dev && V.uab;
    if (v && !V.fstores) { VRED("texture pool reads: the device has no fragmentStoresAndAtomics: pool reads are not reported (a texture read only through the pool is not made)"); v = 0; }
    if (v) {
        VkPhysicalDeviceVulkan12Properties p12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES};
        VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &p12}; vk.vkGetPhysicalDeviceProperties2(V.pd, &p2);
        if (p12.maxPerStageDescriptorUpdateAfterBindStorageBuffers <= DMSH_VK_STAGE_BINDINGS || p12.maxDescriptorSetUpdateAfterBindStorageBuffers <= DMSH_VK_STAGE_BINDINGS) {
            VRED("texture pool reads: %u / %u update-after-bind storage buffers a stage / a layout leave no room beside set 0's: pool reads are not reported",
                 p12.maxPerStageDescriptorUpdateAfterBindStorageBuffers, p12.maxDescriptorSetUpdateAfterBindStorageBuffers); v = 0; }
        else if (V.props.limits.maxBoundDescriptorSets <= VKA_POOL_FB_SET) { VRED("texture pool reads: %u descriptor sets a pipeline: no room for the bitmap's set; pool reads are not reported", V.props.limits.maxBoundDescriptorSets); v = 0; }
    }
    if (v) {
        VkDeviceSize al = V.sb_align > 256 ? V.sb_align : 256;
        uint8_t *st = calloc(1u << 20, 1);
        if (!st || !vka_static(PFB_BYTES, al, &g_pfb_map) || !vka_static((VkDeviceSize)PFB_BYTES * PFB_RING, al, &g_pfb_ring)) { free(st); VRED("texture pool reads: no memory for the bitmap: not reported"); v = 0; }
        else {
            memset(g_pfb_map.ptr, 0, PFB_BYTES); memset(g_pfb_ring.ptr, 0, (size_t)PFB_BYTES * PFB_RING); g_pfb_st = st;
            // The bitmap's set (set VKA_POOL_FB_SET of every pipeline layout), written once: made here, at device init, before any module or pipeline layout
            VkDescriptorSetLayoutBinding fb = {VKA_POOL_FB_BINDING, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, 1, VK_SHADER_STAGE_ALL, NULL};
            VkDescriptorSetLayoutCreateInfo fli = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .bindingCount = 1, .pBindings = &fb};
            int direct = V.driver_id == VK_DRIVER_ID_MESA_TURNIP && PFB_BYTES % al == 0 && VKA_ENV("DM_VK_POOL_FB_DIRECT", 0);
            uint32_t sets = direct ? PFB_RING + 1 : 1;
            VkDescriptorPoolSize fps = {VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, sets};
            VkDescriptorPoolCreateInfo fpi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .maxSets = sets, .poolSizeCount = 1, .pPoolSizes = &fps};
            VkDescriptorSetAllocateInfo fai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorSetCount = 1, .pSetLayouts = &g_pfb_dsl};
            VkResult r;
            if ((r = vk.vkCreateDescriptorSetLayout(V.dev, &fli, NULL, &g_pfb_dsl)) || (r = vk.vkCreateDescriptorPool(V.dev, &fpi, NULL, &g_pfb_dpool)) ||
                ((fai.descriptorPool = g_pfb_dpool), (r = vk.vkAllocateDescriptorSets(V.dev, &fai, &g_pfb_set)))) {
                VRED("texture pool reads: the bitmap's descriptor set: %d; pool reads are not reported", r); g_pfb_set = VK_NULL_HANDLE; v = 0;
            } else {
                VkDescriptorBufferInfo bi = {g_pfb_map.buf, g_pfb_map.off, PFB_BYTES};
                VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_pfb_set, .dstBinding = VKA_POOL_FB_BINDING, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, .pBufferInfo = &bi};
                vk.vkUpdateDescriptorSets(V.dev, 1, &w, 0, NULL);
                if (direct) {
                    VkDescriptorSetLayout layouts[PFB_RING];
                    for (int i = 0; i < PFB_RING; i++) layouts[i] = g_pfb_dsl;
                    fai.descriptorSetCount = PFB_RING; fai.pSetLayouts = layouts;
                    if (vk.vkAllocateDescriptorSets(V.dev, &fai, g_pfb_direct)) {
                        memset(g_pfb_direct, 0, sizeof g_pfb_direct);
                        VLOG("texture pool reads: direct slots unavailable, using the shared bitmap");
                    } else {
                        bi.buffer = g_pfb_ring.buf;
                        for (int i = 0; i < PFB_RING; i++) {
                            bi.offset = g_pfb_ring.off + (VkDeviceSize)i * PFB_BYTES;
                            w.dstSet = g_pfb_direct[i];
                            vk.vkUpdateDescriptorSets(V.dev, 1, &w, 0, NULL);
                        }
                        VLOG("texture pool reads: direct feedback into %d fence-protected slots", PFB_RING);
                    }
                }
            }
        }
        if (v) VLOG("texture pool reads: the GPU reports the texture IDs shaders read through the pool (a bitmap in descriptor set %d); their images are made when read and kept while read (DM_VK_POOL_FB=0 off)", VKA_POOL_FB_SET);
    }
    atomic_store(&g_pfb, v);
    pthread_mutex_unlock(&mu);
    return v;
}
unsigned vka_tex_pfb_flags(void) {
    if (!pfb_avail()) return 0;
    return (V.vstores ? VKA_PFB_VTX_STORES : 0u) | (VKA_ENV("DM_VK_POOL_FB_EARLY", 1) ? VKA_PFB_EARLY : 0u);
}
int vka_tex_pfb_sample(void) {   // DM_VK_POOL_FB_SAMPLE (vka_shader.c "Texture pool reads"): 1 with the feedback off
    if (atomic_load_explicit(&g_pfb, memory_order_relaxed) <= 0) return 1;
    // Unset: 4 on Turnip, where the late depth test of every instrumented pixel shader drops LRZ: Ocarina of Time's Hyrule Field on the Adreno 740 spent 53 ms of
    // a 113 ms GPU frame in one 960x540 pass with every frame instrumented, 23-33 ms with one in 4 (2026-11-25). 1 elsewhere
    int n = VKA_ENV("DM_VK_POOL_FB_SAMPLE", V.driver_id == VK_DRIVER_ID_MESA_TURNIP ? 4 : 1);
    return n < 1 ? 1 : n > 16 ? 16 : n;
}
void vka_tex_pfb_draw(void) { if (atomic_load_explicit(&g_pfb, memory_order_relaxed) > 0) atomic_store_explicit(&g_pfb_any, 1, memory_order_relaxed); }
static uint64_t g_rec_frame, g_rec_fence; static int g_tex_memo = 1;
void vka_tex_pfb_begin(void) {
    g_rec_frame = vka_frame();
    g_rec_fence = vka_fence_last();
    g_tex_memo = VKA_ENV("DM_VK_TEX_MEMO", 1) != 0;
    g_pfb_slot = -1;
    if (atomic_load(&g_pfb) <= 0 || !g_pfb_direct[0] || atomic_load(&g_pfb_any)) return;
    pthread_mutex_lock(&g_tmu);
    for (int i = 0; i < PFB_RING; i++) if (!g_pfb_r[i].busy) { g_pfb_slot = i; break; }
    pthread_mutex_unlock(&g_tmu);
}
void vka_tex_pfb_commit(VkCommandBuffer cb, uint64_t fence) {
    int slot = g_pfb_slot;
    g_pfb_slot = -1;
    if (!cb || atomic_load(&g_pfb) <= 0 || !atomic_exchange(&g_pfb_any, 0)) return;
    pthread_mutex_lock(&g_tmu);
    uint32_t n = (uint32_t)(((uint64_t)g_ntreg + 31) / 32 * 4), k = PFB_RING; if (n > PFB_BYTES) n = PFB_BYTES;
    if (slot >= 0) {
        // The submission-end host barrier makes these shader writes visible to the reader.
        g_pfb_r[slot] = (typeof(g_pfb_r[0])){fence, n, 1, 1};
        pthread_mutex_unlock(&g_tmu);
        return;
    }
    for (uint32_t i = 0; i < PFB_RING && k == PFB_RING; i++) if (!g_pfb_r[i].busy) k = i;
    if (!n || k == PFB_RING) { g_pfb_skip++; atomic_store(&g_pfb_any, 1); pthread_mutex_unlock(&g_tmu); return; }   // (every slot waiting: the bits stay for the next submission's copy)
    g_pfb_r[k] = (typeof(g_pfb_r[0])){fence, n, 1, 0};
    pthread_mutex_unlock(&g_tmu);
    VkMemoryBarrier b0 = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_SHADER_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT | VK_ACCESS_TRANSFER_WRITE_BIT};
    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &b0, 0, NULL, 0, NULL);
    VkBufferCopy c = {g_pfb_map.off, g_pfb_ring.off + (VkDeviceSize)k * PFB_BYTES, n}; vk.vkCmdCopyBuffer(cb, g_pfb_map.buf, g_pfb_ring.buf, 1, &c);
    // The fill writes what the copy reads (a write-after-read hazard): without this barrier Vulkan lets the two transfers run in any order (a spec fix; Qualcomm's driver
    // reading no IDs has another cause, docs/reference/rendering.md "Texture pool reads report nothing on Qualcomm's driver")
    VkMemoryBarrier bm = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_READ_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT};
    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &bm, 0, NULL, 0, NULL);
    vk.vkCmdFillBuffer(cb, g_pfb_map.buf, g_pfb_map.off, PFB_BYTES, 0);
    VkMemoryBarrier b1 = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_SHADER_READ_BIT | VK_ACCESS_SHADER_WRITE_BIT | VK_ACCESS_HOST_READ_BIT};
    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT | VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &b1, 0, NULL, 0, NULL);
}
static void dirty(int **list, int *n, int *cap, uint8_t **flag, int nslots, int id);
// Texture ID id was read through the pool (caller holds g_tmu)
static void pfb_hit(int id, uint64_t frame, uint64_t fence) {
    if (id <= 0 || id >= g_ntreg || (uint32_t)id >= g_ntex_slots) return;
    if (!g_pfb_last) g_pfb_last = calloc(g_ntex_slots, sizeof *g_pfb_last);
    if (g_pfb_last) g_pfb_last[id] = (uint32_t)frame;   // (zomb_poll_locked: a slot read lately is not emptied)
    const treg_ent *e = &g_treg[id];
    if (!e->t.serial || e->img || (e->t.pool && e->pgen && nvn_pool_live(e->t.pool, NULL, NULL) != e->pgen)) return;   // (a storage image's ID is another table; a finalized pool's: null)
    g_pfb_hits++;
    smap_ent *se = map_get(e->t.serial); vka_img *im = se ? se->im : NULL;
    if (im) { if (im->last_frame < frame) im->last_frame = frame; if (im->last_fence < fence) im->last_fence = fence; im->pfb_frame = frame; im->gstale = 0; if (im->gcov_frame) gcov_note(im); }
    if (im && !(g_pfb_st[id] & PFB_NULL)) return;   // (its slot names its image)
    if (!(g_pfb_st[id] & PFB_WANT)) { g_pfb_st[id] |= PFB_WANT; g_pfb_wants++; }
    dirty(&g_tdirty, &g_ntd, &g_tdcap, &g_tdflag, 1 << 20, id);
}
// DM_VK_POOL_EAGER=1 (experimental, live, default 0). A texture read only through the pool reads black from the submission whose shader set its bit until the prepare that
// finds that submission's fence done: however many submissions the CPU recorded past it before the GPU caught up, up to the readback ring's depth (PFB_RING) on a loading
// spike. With it on, the prepare waits (at most the hang time) for the oldest readback still out instead of only taking those already done, so the image is made about one
// submission after its first pool read. Off by default: the wait stalls the recording thread, on frames that are already long, and it has not been measured on a device
// (after nx2android's Vulkan backend)
static void pfb_consume_locked(void) {
    if (atomic_load(&g_pfb) <= 0) return;
    if (VKA_ENV("DM_VK_POOL_EAGER", 0)) {
        uint64_t oldest = UINT64_MAX;
        for (int k = 0; k < PFB_RING; k++) if (g_pfb_r[k].busy && g_pfb_r[k].fence < oldest) oldest = g_pfb_r[k].fence;
        if (oldest != UINT64_MAX && oldest > vka_done() && oldest <= vka_fence_queued()) {   // (only a submission already queued)
            pthread_mutex_unlock(&g_tmu); vka_wait_done(oldest, vka_hang_ns()); pthread_mutex_lock(&g_tmu); }
    }
    uint64_t done = vka_done(), frame = vka_frame(), fence = vka_fence_last();
    for (int k = 0; k < PFB_RING; k++) {
        if (!g_pfb_r[k].busy || g_pfb_r[k].fence > done) continue;
        uint8_t *bits = g_pfb_ring.ptr + (size_t)k * PFB_BYTES;
        const uint32_t *wd = (const uint32_t *)bits;
        for (uint32_t i = 0, nw = g_pfb_r[k].n / 4; i < nw; i++)
            for (uint32_t x = wd[i]; x; x &= x - 1) pfb_hit((int)(i * 32 + (uint32_t)__builtin_ctz(x)), frame, fence);
        if (g_pfb_r[k].direct) { memset(bits, 0, PFB_BYTES); g_pfb_ndirect++; }
        g_pfb_r[k].busy = 0; g_pfb_nrb++;
    }
    if (g_pfb_nrb >= g_pfb_logged + 1800 || (g_pfb_nrb && !g_pfb_logged)) {
        g_pfb_logged = g_pfb_nrb;
        VLOG("texture pool reads: %llu readbacks (%llu put off, every slot waiting), %llu IDs read in them, %llu slots made for a read (%llu images made, %.1f MiB, %llu of them for an ID made before: evicted and read again)",
             (unsigned long long)g_pfb_nrb, (unsigned long long)g_pfb_skip, (unsigned long long)g_pfb_hits, (unsigned long long)g_pfb_wants, (unsigned long long)g_pfb_made, g_pfb_made_b / 1048576.0, (unsigned long long)g_pfb_again);
        if (g_pfb_direct[0]) VLOG("texture pool reads: %llu direct readbacks without a GPU copy", (unsigned long long)g_pfb_ndirect);
    }
}

static void bindless_init(void) {
    static int done; if (done) return; done = 1;
    if (!V.uab) { VRED("no update-after-bind descriptor indexing: the texture and sampler pools have no tables"); return; }
    VkPhysicalDeviceVulkan12Properties p12 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_PROPERTIES};
    VkPhysicalDeviceProperties2 p2 = {VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2, .pNext = &p12}; vk.vkGetPhysicalDeviceProperties2(V.pd, &p2);
#define MIN(a, b) ((a) < (b) ? (a) : (b))
    // Every pipeline layout holds this set beside set 0, whose combined image samplers and storage images count against the same limits: RESERVE of each is left to set 0
    // (a stage's set-0 range is DMSH_VK_STAGE_BINDINGS bindings; 5 graphics stages)
    enum { RESERVE = 5 * DMSH_VK_STAGE_BINDINGS };
#define HEAD(lim) ((lim) > 2 * RESERVE ? (lim) - RESERVE : (lim) / 2)
    g_ntex_slots = MIN(1u << 20, HEAD(MIN(p12.maxDescriptorSetUpdateAfterBindSampledImages, p12.maxPerStageDescriptorUpdateAfterBindSampledImages)));
    g_nsamp_slots = MIN(4096u, HEAD(MIN(p12.maxDescriptorSetUpdateAfterBindSamplers, p12.maxPerStageDescriptorUpdateAfterBindSamplers)));
    g_nimg_slots = MIN(1u << 16, HEAD(MIN(p12.maxDescriptorSetUpdateAfterBindStorageImages, p12.maxPerStageDescriptorUpdateAfterBindStorageImages)));
#undef HEAD
#undef MIN
    VkDescriptorSetLayoutBinding b[4] = {{0, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, g_ntex_slots, VK_SHADER_STAGE_ALL, NULL}, {1, VK_DESCRIPTOR_TYPE_SAMPLER, g_nsamp_slots, VK_SHADER_STAGE_ALL, NULL},
                                         {2, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, g_nimg_slots, VK_SHADER_STAGE_ALL, NULL}};
    VkDescriptorBindingFlags bf = VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT, bfs[4] = {bf, bf, bf, 0};
    // DM_VK_POOL_MUTABLE (restart): the three tables declared as mutable descriptors of their one type. Turnip loads the descriptors of every binding a pipeline's sets declare ahead of each
    // draw that changes a set (tu6_emit_load_state), up to 1,023 of an array and for each stage: with a table of a million textures that is some 300 KB a draw, for the five it reads.
    // A mutable binding is not loaded ahead; its descriptors, their stride and the shaders are the same
    static const VkDescriptorType mt[3] = {VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, VK_DESCRIPTOR_TYPE_SAMPLER, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE};
    VkMutableDescriptorTypeListEXT ml[3] = {{1, &mt[0]}, {1, &mt[1]}, {1, &mt[2]}}; VkMutableDescriptorTypeCreateInfoEXT mi = {VK_STRUCTURE_TYPE_MUTABLE_DESCRIPTOR_TYPE_CREATE_INFO_EXT, .mutableDescriptorTypeListCount = g_nimg_slots ? 3 : 2, .pMutableDescriptorTypeLists = ml};
    if (V.mutable_desc) for (int i = 0; i < 3; i++) b[i].descriptorType = VK_DESCRIPTOR_TYPE_MUTABLE_EXT;
    VkDescriptorPoolSize ps[4] = {{VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, g_ntex_slots}, {VK_DESCRIPTOR_TYPE_SAMPLER, g_nsamp_slots}, {VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, g_nimg_slots}};
    uint32_t nb = g_nimg_slots ? 3 : 2;
    int pfb = pfb_avail();   // (the pool reads' bitmap has a set of its own, made with it: "Texture pool reads")
    VkDescriptorSetLayoutBindingFlagsCreateInfo bfi = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO, .bindingCount = nb, .pBindingFlags = bfs, .pNext = V.mutable_desc ? &mi : NULL};
    if (V.mutable_desc) for (int i = 0; i < 3; i++) ps[i].type = VK_DESCRIPTOR_TYPE_MUTABLE_EXT;
    VkDescriptorSetLayoutCreateInfo li = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO, .pNext = &bfi, .flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT, .bindingCount = nb, .pBindings = b};
    VkDescriptorPoolCreateInfo pi = {VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO, .flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT, .maxSets = 1, .poolSizeCount = nb, .pPoolSizes = ps, .pNext = V.mutable_desc ? &mi : NULL};
    VkDescriptorSetAllocateInfo ai = {VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO, .descriptorSetCount = 1, .pSetLayouts = &g_dsl};
    VkResult r;
    if ((r = vk.vkCreateDescriptorSetLayout(V.dev, &li, NULL, &g_dsl)) || (r = vk.vkCreateDescriptorPool(V.dev, &pi, NULL, &g_dpool)) || ((ai.descriptorPool = g_dpool), (r = vk.vkAllocateDescriptorSets(V.dev, &ai, &g_set)))) {
        VRED("bindless set (%u textures, %u samplers, %u images): %d", g_ntex_slots, g_nsamp_slots, g_nimg_slots, r); g_set = VK_NULL_HANDLE; return; }
    VLOG("bindless tables: %u textures, %u samplers, %u images (update after bind%s)%s", g_ntex_slots, g_nsamp_slots, g_nimg_slots, V.mutable_desc ? ", mutable: not loaded ahead of each draw" : "", pfb ? "; the pool reads' bitmap in a set of its own" : "");
}
VkDescriptorSet vka_bindless_set(void) { return g_set; }
VkDescriptorSetLayout vka_bindless_layout(void) { return g_dsl; }
VkDescriptorSetLayout vka_pfb_layout(void) { return atomic_load(&g_pfb) > 0 ? g_pfb_dsl : VK_NULL_HANDLE; }
VkDescriptorSet vka_pfb_set(void) {
    if (atomic_load(&g_pfb) <= 0) return VK_NULL_HANDLE;
    return g_pfb_slot >= 0 ? g_pfb_direct[g_pfb_slot] : g_pfb_set;
}

static void dirty(int **list, int *n, int *cap, uint8_t **flag, int nslots, int id) {
    if (!*flag) *flag = calloc((size_t)nslots, 1);
    if ((*flag)[id]) return;
    (*flag)[id] = 1;
    if (*n == *cap) { *cap = *cap ? *cap * 2 : 256; *list = realloc(*list, (size_t)*cap * sizeof **list); }
    (*list)[(*n)++] = id;
}
static void seen_reg(int id);
static void treg(int id, const tex_t *t, const view_t *v, int img) {
    if (id < 0 || id >= (1 << 20)) return;
    pthread_mutex_lock(&g_tmu);
    if (id >= g_ntreg) { int n = g_ntreg ? g_ntreg : 1024; while (n <= id) n *= 2; g_treg = realloc(g_treg, (size_t)n * sizeof *g_treg); memset(g_treg + g_ntreg, 0, (size_t)(n - g_ntreg) * sizeof *g_treg); g_ntreg = n; }
    treg_ent *e = &g_treg[id]; e->t = *t; e->has_v = v != NULL; if (v) e->v = *v; e->img = (uint8_t)img; e->light_prefetched = 0; e->preloaded = 0; e->pgen = nvn_pool_live(t->pool, NULL, NULL);
    e->revision++; seen_reg(id);
    dirty(&g_tdirty, &g_ntd, &g_tdcap, &g_tdflag, 1 << 20, id);
    if (!g_tver) g_tver = calloc(1 << 20, sizeof *g_tver);
    if (g_tver) atomic_store_explicit(&g_tver[id], e->revision, memory_order_release);
    if (!g_tisbuf) g_tisbuf = calloc(1 << 20, 1);
    if (g_tisbuf) atomic_store_explicit(&g_tisbuf[id], (v && v->set_target ? v->target : t->d.target) == NVN_TEXTURE_TARGET_BUFFER, memory_order_release);
    pthread_mutex_unlock(&g_tmu);
}
int vka_tex_id_is_buffer(int id) {   // (no lock: the draw path asks it for every texture binding)
    return id > 0 && id < (1 << 20) && g_tisbuf && atomic_load_explicit(&g_tisbuf[id], memory_order_acquire);
}
void mtl_reg_tex(int id, const tex_t *t, const view_t *v) { treg(id, t, v, 0); }
void mtl_reg_image(int id, const tex_t *t, const view_t *v) { treg(id, t, v, 1); }
void mtl_reg_samp(int id, const samp_par *p) {
    if (id < 0 || id >= 4096 * 4) return;
    pthread_mutex_lock(&g_tmu);
    if (id >= g_nsreg) { int n = g_nsreg ? g_nsreg : 256; while (n <= id) n *= 2; g_sreg = realloc(g_sreg, (size_t)n * sizeof *g_sreg); memset(g_sreg + g_nsreg, 0, (size_t)(n - g_nsreg) * sizeof *g_sreg); g_nsreg = n; }
    if (id < g_nsres) g_sres[id] = VK_NULL_HANDLE;
    g_sreg[id] = *p; dirty(&g_sdirty, &g_nsd, &g_sdcap, &g_sdflag, 4096 * 4, id);
    if (!g_sver) g_sver = calloc(4096 * 4, sizeof *g_sver);
    if (g_sver) atomic_fetch_add_explicit(&g_sver[id], 1, memory_order_release);
    pthread_mutex_unlock(&g_tmu);
}
void mtl_set_tex_pool_n(int n) { (void)n; }

static VkSamplerAddressMode wrap(int w) {
    switch (w) {
    case NVN_WRAP_MODE_REPEAT: return VK_SAMPLER_ADDRESS_MODE_REPEAT; case NVN_WRAP_MODE_MIRRORED_REPEAT: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case NVN_WRAP_MODE_CLAMP_TO_BORDER: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    case NVN_WRAP_MODE_MIRROR_CLAMP: case NVN_WRAP_MODE_MIRROR_CLAMP_TO_EDGE: case NVN_WRAP_MODE_MIRROR_CLAMP_TO_BORDER: return VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE;
    default: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    }
}
static VkSampler sampler_of(const samp_par *p) {
    for (int i = 0; i < g_nsamp; i++) if (!memcmp(&g_samp[i].p, p, sizeof *p)) return g_samp[i].s;
    if (g_nsamp >= (int)g_nsamp_slots) { VRED_ONCE("more than %u distinct samplers", g_nsamp_slots); return VK_NULL_HANDLE; }
    int mip = p->minf >= NVN_MIN_FILTER_NEAREST_MIPMAP_NEAREST;
    float aniso = p->aniso > 1 ? (p->aniso < V.props.limits.maxSamplerAnisotropy ? p->aniso : V.props.limits.maxSamplerAnisotropy) : 1;
    float bias = p->lod_bias, bl = V.props.limits.maxSamplerLodBias; if (bias > bl) bias = bl; if (bias < -bl) bias = -bl;
    int white = p->border[0] > 0.5f && p->border[3] > 0.5f, opaque = p->border[3] > 0.5f;
    VkSamplerCreateInfo ci = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO,
        .magFilter = p->magf == NVN_MAG_FILTER_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
        .minFilter = p->minf == NVN_MIN_FILTER_LINEAR || p->minf == NVN_MIN_FILTER_LINEAR_MIPMAP_NEAREST || p->minf == NVN_MIN_FILTER_LINEAR_MIPMAP_LINEAR ? VK_FILTER_LINEAR : VK_FILTER_NEAREST,
        .mipmapMode = p->minf == NVN_MIN_FILTER_NEAREST_MIPMAP_LINEAR || p->minf == NVN_MIN_FILTER_LINEAR_MIPMAP_LINEAR ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST,
        .addressModeU = wrap(p->ws), .addressModeV = wrap(p->wt), .addressModeW = wrap(p->wr), .mipLodBias = bias,
        .anisotropyEnable = aniso > 1, .maxAnisotropy = aniso, .compareEnable = p->cmp_mode == NVN_COMPARE_MODE_COMPARE_R_TO_TEXTURE,
        .compareOp = p->cmp_func >= 1 && p->cmp_func <= 8 ? (VkCompareOp)(p->cmp_func - 1) : VK_COMPARE_OP_NEVER,
        .minLod = p->lod_min, .maxLod = mip ? p->lod_max : (p->lod_min < 0.25f ? 0.25f : p->lod_min),
        .borderColor = white ? VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE : opaque ? VK_BORDER_COLOR_FLOAT_OPAQUE_BLACK : VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK};
    // Reduction: a filtered sample takes the min or max of the texels it covers instead of their weighted average (NVN 1 min, 2 max: Vulkan's own numbers).
    // samplerFilterMinmax guarantees it for the depth formats and R32_SFLOAT among others (Vulkan 1.2, "Required Format Support"), the formats depth pyramids use
    VkSamplerReductionModeCreateInfo red = {VK_STRUCTURE_TYPE_SAMPLER_REDUCTION_MODE_CREATE_INFO, .reductionMode = (VkSamplerReductionMode)p->reduction};
    if (p->reduction == 1 || p->reduction == 2) {
        if (V.minmax) ci.pNext = &red;
        else VRED_ONCE("sampler reduction mode %d not applied: the device has no samplerFilterMinmax", p->reduction);
    } else if (p->reduction) VRED_ONCE("sampler reduction mode %d not applied: not an NVN reduction mode", p->reduction);
    VkSampler s = VK_NULL_HANDLE;
    if (vk.vkCreateSampler(V.dev, &ci, NULL, &s)) return VK_NULL_HANDLE;
    g_samp = realloc(g_samp, (size_t)(g_nsamp + 1) * sizeof *g_samp); g_samp[g_nsamp++] = (samp_ent){*p, s};
    return s;
}
static VkComponentSwizzle swz1(int n) { return n >= 0 && n <= 5 ? (VkComponentSwizzle)(n + 1) : VK_COMPONENT_SWIZZLE_IDENTITY; }   // NVN ZERO ONE R G B A = Vulkan's minus 1

// The view a registered texture ID stands for: its view_t (levels, layers, format, target, swizzle, depth-stencil mode) over the texture's image. vt: the view type, or -1 for
// the registration's own target; storage: a storage image view (no sRGB decode, no swizzle)
// The attachments of the open render pass (vka_draw.c rp_begin): a sampled view of the same image whose levels start below an attached level and include it is cut to the
// levels below (nvn_mtl.m fb_prepare, "Mip-chain pass sampling the level it renders" in docs/reference/rendering.md). DKB fills its environment cube's mip chain level by level,
// each drawn from the one above through a view of the whole chain; sampling the attached level is a feedback loop Vulkan leaves undefined (on Adreno: NaN texels, which bloom
// spread into white blotches and black speckles over the whole level)
static vka_img *g_fb_im[9]; static uint32_t g_fb_lv[9]; static int g_nfb;
static uint64_t g_fb_bits;
static inline uint64_t fb_bit(const vka_img *im) { return UINT64_C(1) << ((((uint64_t)(uintptr_t)im) * UINT64_C(0x9e3779b97f4a7c15)) >> 58); }
void vka_tex_feedback(vka_img *const *ims, const uint32_t *levels, int n) {
    g_nfb = n > 9 ? 9 : n;
    for (int i = 0; i < g_nfb; i++) { g_fb_im[i] = ims[i]; g_fb_lv[i] = levels[i]; }
    if (V.replay_hot && g_nfb > 1) {
        uint64_t bits = 0;
        for (int i = 0; i < g_nfb; i++) bits |= fb_bit(g_fb_im[i]);
        g_fb_bits = bits;
    }
}
// The component mapping a sampled view of texture registration e takes: its texture view's swizzle, else the texture's own, else alpha one for the formats without alpha
static VkComponentMapping view_swz(const treg_ent *e) {
    const view_t *v = e->has_v ? &e->v : NULL; VkComponentMapping m = {0};
    if (v && v->set_swizzle) m = (VkComponentMapping){swz1(v->swz[0]), swz1(v->swz[1]), swz1(v->swz[2]), swz1(v->swz[3])};
    else if (e->t.set_swz) m = (VkComponentMapping){swz1(e->t.swz & 7), swz1(e->t.swz >> 3 & 7), swz1(e->t.swz >> 6 & 7), swz1(e->t.swz >> 9 & 7)};
    else { int fmt = v && v->set_format ? v->format : e->t.d.format; if (fmt == 0x37 || fmt == 0x6D || fmt == 0x6E || fmt == 0x6F || fmt == 0x70 || (fmt >= 0x71 && fmt <= 0x78) || fmt == 0x99 || fmt == 0x9B) m.a = VK_COMPONENT_SWIZZLE_ONE; }
    return m;
}
static VkImageView view_of(const treg_ent *e, vka_img *im, int vt_want, int storage, VkFormat ovr) {
    vka_fmt f; const view_t *v = e->has_v ? &e->v : NULL;
    if (!vka_fmt_of(v && v->set_format ? v->format : e->t.d.format, &f)) f = im->f;
    uint32_t tl = im->base + im->levels - im->lvk, l0 = v && v->set_levels ? v->base_level : 0, nl = v && v->set_levels && v->nlevels ? v->nlevels : tl > l0 ? tl - l0 : 1;
    if (im->vtrack && !storage && l0 < im->vmin) { uint32_t cut = im->vmin - l0; nl = nl > cut ? nl - cut : 1; l0 = im->vmin; }   // a sparse texture: from its wholly mapped levels
    vksoft_view(im->base, &l0, &nl);   // texture levels → the image's (a sparse texture's left-out levels, a soft texture's level 0)
    l0 += im->lvk;   // (a level child: from its parent's level lvk)
    uint32_t a0, na;
    vka_tex_view_layers(im->layers, v && v->set_target ? v->target : e->t.d.target, v && v->set_layers, v ? v->min_layer : 0, v ? v->nlayers : 0, &a0, &na);
    if (im->d.target == NVN_TEXTURE_TARGET_3D) { a0 = 0; na = 1; }   // a 3D texture's view range names slices (a render target view's), which a 3D view does not take
    if (l0 >= im->levels || a0 >= im->layers) return VK_NULL_HANDLE;
    if (l0 + nl > im->levels) nl = im->levels - l0;
    if (vt_want >= 0 && !storage) for (int i = 0; i < g_nfb; i++) if (g_fb_im[i] == im && g_fb_lv[i] > l0 && g_fb_lv[i] < l0 + nl) {
        static _Atomic int n; if (!atomic_exchange(&n, 1)) VLOG("a pass samples the texture it renders (serial %llu level %u) through levels %u+%u: sampled through the levels below it", (unsigned long long)im->serial, g_fb_lv[i], l0, nl);
        nl = g_fb_lv[i] - l0; }
    int tgt = v && v->set_target ? v->target : e->t.d.target;
    VkComponentMapping m = {0};
    if (storage) nl = 1;
    else m = view_swz(e);
    VkImageViewType vt = vt_want >= 0 ? (VkImageViewType)vt_want : view_type(tgt, na);
    // What the image's type lets the view be (img_create: 3D for a 3D target, 1D for the 1D targets, cube-compatible for square 2D images of whole cubes)
    int img3d = im->d.target == NVN_TEXTURE_TARGET_3D;
    if ((vt == VK_IMAGE_VIEW_TYPE_3D) != img3d || vt == VK_IMAGE_VIEW_TYPE_1D || vt == VK_IMAGE_VIEW_TYPE_1D_ARRAY) return VK_NULL_HANDLE;   // no 1D images (img_create)
    if (vt == VK_IMAGE_VIEW_TYPE_CUBE || vt == VK_IMAGE_VIEW_TYPE_CUBE_ARRAY) {
        if (im->w != im->h || im->layers < 6 || im->layers % 6 || im->samples > 1 || na < 6) return VK_NULL_HANDLE;
        if (vt == VK_IMAGE_VIEW_TYPE_CUBE) na = 6; else na -= na % 6;
    } else if (vt == VK_IMAGE_VIEW_TYPE_1D || vt == VK_IMAGE_VIEW_TYPE_2D) na = 1;
    else if (vt == VK_IMAGE_VIEW_TYPE_3D) { a0 = 0; na = 1; }
    VkImageAspectFlags asp = im->aspect == VK_IMAGE_ASPECT_COLOR_BIT ? VK_IMAGE_ASPECT_COLOR_BIT : e->t.stencil || (v && v->set_dsmode && v->dsmode) ? VK_IMAGE_ASPECT_STENCIL_BIT : im->aspect & VK_IMAGE_ASPECT_DEPTH_BIT ? VK_IMAGE_ASPECT_DEPTH_BIT : VK_IMAGE_ASPECT_STENCIL_BIT;
    return vka_view(im, ovr ? ovr : e->img || storage ? f.vk : f.view, vt, asp, l0, nl, a0, na, storage ? NULL : &m);
}

// DM_VK_IMG_UPGRADE=0: no image intent from a binding: made and kept without storage use, the binding reads as unbound (as before); live
// need: the view format the binding asks for (UNDEFINED: the image's own); storage use through it counts (img_create: EXTENDED_USAGE)
static int storage_able(const vka_img *im, VkFormat need) {
    return !im->no_storage && !im->rs && VKA_ENV("DM_VK_IMG_UPGRADE", 1) && im->aspect == VK_IMAGE_ASPECT_COLOR_BIT &&
           ((feats(im->f.vk) & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT) || (need && (feats(need) & VK_FORMAT_FEATURE_STORAGE_IMAGE_BIT)));
}
// A texture made without NVN's IMAGE flag and then bound to a shader image slot (nvn_mtl.m image_prepare: the binding is the image intent; some engines register a texture with
// RegisterTexture and use its handle in an image slot). Its image was made without storage use (img_create), so the shader's writes went nowhere and what read the texture
// afterwards saw what was there before: DKB's opening area drew purple (a compute pass writing a 1536x864 R11G11B10 target). The image is remade with storage use, its content
// copied, and swapped in place, so every serial and view that shares it follows; the old image goes once the submissions that may use it complete. Not while a thread outside
// recording holds it (the present reads img unlocked): that binding stays unbound and the next one tries again. Caller holds g_tmu; no render pass open in cb
// need: a view format the binding asks for (a texture view in another format of the same texel size, bound as a shader image): an image whose format list lacks it is remade
// the same way, once the pair is learned (img_view_learn), so the view sees the image's bits in that format instead of reading as unbound
static int img_storage_upgrade(vka_img *im, VkCommandBuffer cb, VkFormat need) {
    int listed = !need || img_lists(im, need);
    if ((im->usage & VK_IMAGE_USAGE_STORAGE_BIT) && listed) return 1;
    if (im->par || im->nkids) { VRED_ONCE("texture serial %llu: a level child or its parent bound as a shader image needs remaking with storage use, which they do not take (vka_tex.c level_child): the binding reads as unbound", (unsigned long long)im->serial); return 0; }
    if (!cb || !storage_able(im, need) || im->holds > 1) return 0;
    tex_t t = {0}; t.serial = im->serial; t.mem = im->mem; t.d = im->d; t.d.flags |= NVN_TEXTURE_FLAGS_IMAGE; t.L = im->L;
    vka_img *n = img_create(&t, &im->f, im->base);
    if (!n) return 0;
    if (need && !img_lists(n, need)) {   // the pair is not in the table (full, or DM_VK_VIEW_LEARN=0): the image stays as it is
        g_img_bytes -= n->bytes; img_destroy(n); return 0; }
    if (!(n->usage & VK_IMAGE_USAGE_STORAGE_BIT)) {   // the format's image limits refuse storage at this shape
        VRED("texture serial %llu %ux%u VkFormat %d: bound as a shader image, but the driver has no storage use for it at this shape: its writes go nowhere", (unsigned long long)im->serial, im->w, im->h, im->f.vk);
        g_img_bytes -= n->bytes; img_destroy(n); im->no_storage = 1; return 0; }
    if (!(im->d.flags & NVN_TEXTURE_FLAGS_IMAGE) && !im->vpool && im->depth == 1 && im->samples == 1 && !compressed(&im->f)) {
        pthread_mutex_lock(&g_vlmu); int learned = stl_learn(im->f.vk, im->w, im->h); pthread_mutex_unlock(&g_vlmu);
        if (learned) VLOG("learned storage use: VkFormat %d (%ux%u): future targets of this shape take storage use at creation (DM_VK_IMG_STORAGE_LEARN=0: upgrade on bind)", im->f.vk, im->w, im->h);
    }
    vka_img_barrier(cb, n->img, im->aspect, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
    VkImageCopy c[16]; uint32_t nc = 0;
    for (uint32_t lv = 0; lv < im->levels && nc < 16; lv++) {
        VkImageSubresourceLayers sr = {im->aspect, lv, 0, im->layers};
        c[nc++] = (VkImageCopy){sr, {0, 0, 0}, sr, {0, 0, 0}, {im->w >> lv ? im->w >> lv : 1, im->h >> lv ? im->h >> lv : 1, im->depth >> lv ? im->depth >> lv : 1}};
    }
    vk.vkCmdCopyImage(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, n->img, VK_IMAGE_LAYOUT_GENERAL, nc, c);
    vka_barrier(cb);
    VkImage oi = im->img; vka_imem od = im->m; void *ov = im->views; uint64_t ob = im->bytes;
    im->img = n->img; im->m = n->m; im->views = NULL; im->usage = n->usage; im->cflags = n->cflags; im->nvf = n->nvf; memcpy(im->vf, n->vf, sizeof im->vf); im->bytes = n->bytes; im->fl = n->fl;   // (the new image's list whole: its learned formats too, need among them)
    n->img = oi; n->m = od; n->views = ov; n->bytes = ob; g_img_bytes -= ob;
    if (im->holds) { n->zold = im->zold; im->zold = n; }
    else vka_after(vka_fence_last() + 1, img_destroy, n);
    // Views made of the old image are gone with it: the recording memo (g_tgen) and the registered pool slots that name the image are made again
    atomic_fetch_add_explicit(&g_tgen, 1, memory_order_release);
    int named = 0;
    for (int id = 1; id < g_ntreg; id++) { smap_ent *e = g_treg[id].t.serial ? map_get(g_treg[id].t.serial) : NULL; if (e && e->im == im) { dirty(&g_tdirty, &g_ntd, &g_tdcap, &g_tdflag, 1 << 20, id); named++; } }
    atomic_fetch_add_explicit(&vka_flash_ev[VFL_REMADE], 1, memory_order_relaxed);
    static _Atomic int k; if (atomic_fetch_add(&k, 1) < 16)
        VLOG("texture serial %llu %ux%u format %#x (VkFormat %d) flags %#x: bound as a shader image %s, remade with storage use%s (content copied, %d texture IDs rewritten)",
             (unsigned long long)im->serial, im->w, im->h, im->d.format, im->f.vk, im->d.flags, listed ? "without the image flag" : "through a view in another format", listed ? "" : " and that format in its list", named);
    return 2;   // (2: im->img was swapped; rewrite_pool_slots_now)
}

// A shader-image binding's view format need, when it is another uncompressed format of im's texel size that im's format list lacks: the pair is learned for every size of
// image-intent textures (vl_formats), and need is returned for the caller to remake im with it (img_storage_upgrade). UNDEFINED: none needed, or the pair cannot be listed
static VkFormat img_view_learn_fmt(VkFormat need, vka_img *im) {
    if (!need || need == im->f.vk || im->f.kind > 2 || compressed(&im->f)) return VK_FORMAT_UNDEFINED;
    pthread_mutex_lock(&g_tmu); int listed = img_lists(im, need); pthread_mutex_unlock(&g_tmu);
    if (listed) return VK_FORMAT_UNDEFINED;
    pthread_mutex_lock(&g_vlmu);
    int ok = vl_pair_ok(im->f.vk, need);
    if (ok && vl_learn(im->f.vk, need, 0, 0))
        VLOG("image VkFormat %d (NVN %#x, %ux%u) bound as a shader image through a view as VkFormat %d: learned for image-intent textures of that format at every size", im->f.vk, im->d.format, im->w, im->h, need);
    pthread_mutex_unlock(&g_vlmu);
    return ok ? need : VK_FORMAT_UNDEFINED;
}
static vka_fmt view_fmt(const treg_ent *e, const vka_img *im) {   // the format texture e is viewed in: its texture view's, else its own
    vka_fmt f; const view_t *v = e->has_v ? &e->v : NULL;
    if (!vka_fmt_of(v && v->set_format ? v->format : e->t.d.format, &f)) f = im->f;
    return f;
}
static VkFormat img_view_learn(const treg_ent *e, vka_img *im) { return img_view_learn_fmt(view_fmt(e, im).vk, im); }

// A texture whose pool was finalized since it was registered (or is another pool now, initialized at the same address) is not made or read: the game may have unmapped its
// storage and the pool object (Mario Kart World on the phone, m22 / m23). Its ID gets the null view: sampling a texture of a finalized pool is undefined in NVN, and an ID
// registered again is dirty again. pgen 0: its pool was not live at the registration (registered before the pool's Initialize, or after its Finalize): not dead by this
// test, but storage_mode makes it zero texels while the pool is not live. The caller holds nvn_pool_use from this check until the image is made and uploaded
static int treg_dead(int id, const treg_ent *e) {
    int dead = e->t.pool && e->pgen && nvn_pool_live(e->t.pool, NULL, NULL) != e->pgen;
    if (dead) { static _Atomic int n; if (atomic_fetch_add(&n, 1) < 8) VLOG("texture ID %d (serial %llu, storage %p): its pool %p was finalized after the registration: null view", id, (unsigned long long)e->t.serial, (void *)e->t.mem, (const void *)e->t.pool); }
    return dead;
}
// ---------- The texture preload (DM_VK_TEX_PRELOAD, 2026-12-13) ----------
// A texture the game registers is made at its first use, on the frame path: Ocarina of Time on the AYN Thor Max (build 600) spent 657 ms making new images and 363 ms on
// their first uploads in its 22 frames of 66 ms and more after the first minute, a third and a sixth of their time, once pipeline compiles had left them (build 597). The
// game registers the textures of the areas around the player as it streams them in, before they are drawn. A registered texture whose slot was written while its image was
// not made is queued (write_tex), and vka_tex_prepare makes the queued ones after its own work, while the recording thread has time it would spend waiting for the GPU
// anyway: at most 0.6 of its recent wait for a command buffer slot (vka_exec_slot_ema_ns), and DM_VK_TEX_PRELOAD_MS (default 3) a submission. Each made image's slot is
// marked to be written again, so the next prepare names it. Limits, because making every registered texture (DM_VK_EAGER_TEX) made 6,000 images and 3-4.5 GiB and the
// game was killed: the images made this way and not used since hold at most DM_VK_TEX_PRELOAD_MB (default 256); none is made while MemAvailable (DM_MEM_CLASS_GB applied)
// is under DM_VK_TEX_PRELOAD_AVAIL_MB (default 2048); a texture over 16 MiB is left to its first use (the content check below reads all of an empty one); the image cache evicts an unused one as any other (write_tex's hold on
// it ends with the slot's write), and a registration is preloaded once (treg_ent.preloaded), so one evicted unused is not made again until the game registers it again. Only a
// texture of the game's files whose content will follow the CPU's later writes is made (g_tex_preloading, above): one made before its storage was written stays right.
// DM_VK_TEX_PRELOAD (live, default 0; Alpine's Ocarina of Time bundle 1). Logged as `texture preload:`
// Which textures (build 603). Build 602 made them oldest first, and of 17,542 made in a 9-minute run 1,361 (8 %) were drawn: its 256 MiB of made-and-undrawn was full most of
// the time (held back 20,071 times), 15,749 were evicted unused, the run paged (the four longest frames were the game waiting on major faults), and 286,239 queued textures
// only mapped an image that already lay over their storage. So: the newest registrations first (an area the player is about to enter is registered last), none older than
// DM_VK_TEX_PRELOAD_AGE frames (default 300; it and every older one are left to their first draw); none whose storage an image already covers (its first use shares it, at no
// cost); and none read for nothing: the kind (block-compressed or a packaged layout; no IMAGE / COMPRESSIBLE / SPARSE flags), the pool (CPU-writable, not virtual, tracked) are
// checked first, then the first and last 4 KiB of its finest level must hold data (streamed in, not still on its way), before vka_tex_get reads the rest. One whose data is not
// there yet is tried again twice, after the newer ones. The log's `lead` is the frames from a texture's slot write to its first draw, for the ones drawn
enum { PQN = 8192, PLN = 2048 };
typedef struct { int id; uint32_t rev, frame; uint8_t tries; } pq_ent;
static pq_ent g_pq[PQN]; static unsigned g_pq_head, g_pq_tail;   // replay thread (write_tex, vka_tex_prepare), under g_tmu; [head, tail) oldest to newest (PQN a power of 2: the indices wrap)
static struct { uint64_t serial, frame, bytes; uint32_t qframe; } g_pl[PLN]; static int g_npl;   // made by the preload, not yet used: replay thread
static uint64_t g_pl_shared, g_pl_made, g_pl_made_b, g_pl_used, g_pl_used_b, g_pl_gone, g_pl_gone_b, g_pl_skip_mem, g_pl_pend_b, g_pl_scan_frame;
static uint64_t g_pl_aged, g_pl_kind, g_pl_covered, g_pl_empty, g_pl_retry, g_pl_lead_sum, g_pl_wait_sum;
static uint64_t g_pl_used_n(void) { return g_pl_used; }
static void pq_push(int id, uint32_t rev) {   // caller holds g_tmu
    if (id > 0 && id < g_ntreg) pc_seen(g_treg[id].t.serial);
    if (g_pq_tail - g_pq_head >= PQN) g_pq_head++;   // (full: the oldest goes; it is made at its first use)
    g_pq[g_pq_tail % PQN] = (pq_ent){id, rev, (uint32_t)vka_frame(), 0}; g_pq_tail++;
}
static void pq_push_back(pq_ent q) {   // a retry, below the queued ones (caller holds g_tmu)
    if (g_pq_tail - g_pq_head >= PQN) return;
    g_pq_head--; g_pq[g_pq_head % PQN] = q;
}
// The first and last 4 KiB of the texture's finest level (layer 0) hold data. Caller holds nvn_pool_use (no lock): the storage is read through dm_guest_read_mapped
static int pl_filled(const tex_t *t) {
    uint64_t end = t->d.levels > 1 ? nvn_tex_level_offset(&t->d, 1) : t->L.size;
    if (!end || end > t->L.size) end = t->L.size;
    uint8_t pg[4096]; size_t n = end < sizeof pg ? (size_t)end : sizeof pg;
    uintptr_t a = (uintptr_t)t->mem, b = a + end - n;
    if (dm_guest_unmapped(a, n) || dm_guest_unmapped(b, n)) return 0;
    dm_guest_read_mapped(pg, a, n);
    if (!mem_any(pg, n)) return 0;
    if (b != a) { dm_guest_read_mapped(pg, b, n); if (!mem_any(pg, n)) return 0; }
    return 1;
}
static uint64_t pl_avail_mb(void) {   // MemAvailable in MiB, read at most every 30 frames
    static uint64_t v, at = UINT64_MAX;
    uint64_t f = vka_frame();
    if (at != UINT64_MAX && f < at + 30) return v;
    at = f; char buf[2048]; int fd = open("/proc/meminfo", O_RDONLY | O_CLOEXEC);
    if (fd < 0) return v = UINT64_MAX;
    ssize_t r = read(fd, buf, sizeof buf - 1); close(fd);
    if (r <= 0) return v = UINT64_MAX;
    buf[r] = 0; uint64_t t = meminfo_kb(buf, "MemTotal:"), a = meminfo_kb(buf, "MemAvailable:");
    vka_mc_adjust(&t, &a, 10);
    return v = a >> 10;
}
static void pl_scan_locked(void) {   // once a frame: drop the preloaded images used or evicted since, and sum the rest
    uint64_t f = vka_frame();
    if (g_pl_scan_frame == f) return;
    g_pl_scan_frame = f; uint64_t pend = 0; int k = 0;
    for (int i = 0; i < g_npl; i++) {
        smap_ent *se = map_get(g_pl[i].serial); vka_img *im = se ? se->im : NULL;
        if (!im) { g_pl_gone++; g_pl_gone_b += g_pl[i].bytes; pc_state(g_pl[i].serial, PC_GONE); continue; }
        if (im->last_frame > g_pl[i].frame) { g_pl_used++; g_pl_used_b += g_pl[i].bytes; g_pl_lead_sum += (uint32_t)im->last_frame - g_pl[i].qframe; g_pl_wait_sum += im->last_frame - g_pl[i].frame; continue; }
        pend += g_pl[i].bytes; g_pl[k++] = g_pl[i];
    }
    g_npl = k; g_pl_pend_b = pend;
}
// Seen at an arrival (DM_VK_TEX_SEEN_MS, 2.0.798). The rule above asks for the recording thread's wait on the GPU, which is near 0 since the GPU's work is handed over in parts, and at a
// load screen there is none at all: on 2.0.797 it made 688 images in 11 minutes, 132 of them drawn, while 25,000 were made at their first draw, 400 to 700 of them in the one
// frame a load ended with (0.2 to 0.9 s, 15 to 70 % of it making them). Making every registered one is no way out (8 % are drawn). So the textures a burst made at their first draw
// (SEEN_BURST or more in one frame) are remembered by content (vka_texseen.h), in $DM_TEMP/tex_seen.bin, and while a load screen shows (under SEEN_LIGHT draws in the frame before)
// the registered ones among them are made, for at most DM_VK_TEX_SEEN_MS a frame. They count against DM_VK_TEX_PRELOAD_MB and the memory limit as the others. The first visit
// learns; the next ones gain. Nothing is left out or drawn differently: a texture not made here is made at its first draw as before
// 2.0.798 and 799 took them from a queue like the preload's and kept one set for the whole game: a load registers tens of thousands (64,381 went through 8,192 places at one), so most
// of the next area's were gone from it, and of 5,330 made 495 were drawn, as each area's textures were made at every load. Now the registry itself is walked, and the set is by area
// (vka_tex_seen_area, from the companion's reading of the game; without it the whole game is one area)
enum { SEEN_BURST = 48, SEEN_LIGHT = 200, SEEN_STASH = 4096, SEEN_YOUNG = 45, SEEN_OLD_AFTER = 90 };
typedef struct { uint64_t key; uint32_t at, ep, next; } seen_ent;   // by texture ID: its content key (0: not read yet), the frame + 1 it was registered in, the epoch it was judged in, the frame to look at it again
static seen_ent *g_si; static uint32_t g_seen_ep = 1; static _Atomic uint64_t g_seen_tag; static uint64_t g_seen_tag_had;
void vka_tex_seen_area(const char *area) {   // any thread. "HyruleField_Adult": the part before the first _, as an area's name changes its ending while it loads
    uint64_t h = 0; if (area && *area) h = vts_mix(5, area, strcspn(area, "_/"));
    atomic_store_explicit(&g_seen_tag, h, memory_order_relaxed);
}
static vts_set g_seen; static int g_seen_open; static char g_seen_path[1024];
static uint64_t g_seen_stash[SEEN_STASH], g_seen_sf, g_seen_sns, g_seen_chg_f, g_seen_made, g_seen_made_b, g_seen_known, g_seen_light0; static int g_seen_sn, g_seen_miss[3];   // miss: a burst's known ones, by why they were not there: queued, made and let go, neither
static double seen_ms(void) { return VKA_ENVF("DM_VK_TEX_SEEN_MS", 0.0); }
static void seen_open(void) {
    if (g_seen_open) return;
    g_seen_open = 1; const char *t = getenv("DM_TEMP");
    if (!t || !*t) return;
    snprintf(g_seen_path, sizeof g_seen_path, "%s/tex_seen.bin", t); remove(g_seen_path);   // (798 and 799: one set for all areas)
    snprintf(g_seen_path, sizeof g_seen_path, "%s/tex_seen2.bin", t);
    int n = vts_load(&g_seen, g_seen_path);
    VLOG("textures seen at an arrival: %d known from earlier runs (DM_VK_TEX_SEEN_MS)", n);
}
static uint64_t seen_key(const tex_t *t) {   // 0: nothing there yet. Caller holds nvn_pool_use (storage read as pl_filled reads it)
    uint64_t end = t->d.levels > 1 ? nvn_tex_level_offset(&t->d, 1) : t->L.size;
    if (!end || end > t->L.size) end = t->L.size;
    uint8_t pg[4096]; size_t n = end < sizeof pg ? (size_t)end : sizeof pg;
    uintptr_t a = (uintptr_t)t->mem, b = a + end - n;
    if (!n || dm_guest_unmapped(a, n) || dm_guest_unmapped(b, n)) return 0;
    uint32_t d[8] = {(uint32_t)t->d.format, (uint32_t)t->d.target, t->d.width, t->d.height, t->d.depth, t->d.levels, (uint32_t)t->L.size, 1};
    uint64_t h = vts_mix(1, d, sizeof d);
    dm_guest_read_mapped(pg, a, n); if (!mem_any(pg, n)) return 0;
    h = vts_mix(h, pg, n);
    if (b != a) { dm_guest_read_mapped(pg, b, n); if (!mem_any(pg, n)) return 0; h = vts_mix(h, pg, n); }
    return h ? h : 1;
}
static uint64_t seen_in_area(uint64_t k) { uint64_t t = atomic_load_explicit(&g_seen_tag, memory_order_relaxed); return t ? vts_mix(t, &k, 8) : k; }
static uint32_t g_seen_ser_f[1 << 16]; static uint64_t g_seen_ser[1 << 16];   // (the coverage's note of when a serial was registered, for the burst's line)
static void seen_reg(int id) {   // a texture ID registered (treg, under g_tmu)
    if (!g_si && !(g_si = calloc(1 << 20, sizeof *g_si))) return;
    g_si[id] = (seen_ent){0, (uint32_t)vka_frame() + 1, 0, 0};
    uint64_t sr = g_treg[id].t.serial; if (g_seen_ser[sr & 0xffff] != sr) { g_seen_ser[sr & 0xffff] = sr; g_seen_ser_f[sr & 0xffff] = (uint32_t)vka_frame(); }
}
static uint32_t seen_age(uint64_t serial) { unsigned i = (unsigned)(serial & 0xffff); return g_seen_ser[i] == serial ? (uint32_t)vka_frame() - g_seen_ser_f[i] : 0; }
static void seen_flush(void) {   // a frame's first draws are all in (under g_tmu): a burst is learned
    if (!g_seen_sn) return;
    if (g_seen_sn >= SEEN_BURST) {
        int nw = 0; for (int i = 0; i < g_seen_sn; i++) nw += vts_add(&g_seen, g_seen_stash[i]);
        if (nw) { g_seen_chg_f = vka_frame(); g_seen_ep++; }
        VLOG("textures seen at an arrival: frame %llu made %d of the game's files at their first draw (%.0f ms), %d of them known (%d registered before and not reached, %d made and let go before, %d registered in this frame or the last); %u known now; made while a load showed: %llu (%.1f MiB) so far, %llu used; area %04x",
             (unsigned long long)g_seen_sf, g_seen_sn, g_seen_sns / 1e6, g_seen_sn - nw, g_seen_miss[0], g_seen_miss[1], g_seen_miss[2], g_seen.n, (unsigned long long)g_seen_made, g_seen_made_b / 1048576.0, (unsigned long long)g_pl_used, (unsigned)(g_seen_tag & 0xffff));
    }
    memset(g_seen_miss, 0, sizeof g_seen_miss); g_seen_sn = 0; g_seen_sns = 0;
}
static void seen_first_draw(const tex_t *t, uint64_t ns, int st) {   // under g_tmu, nvn_pool_use held by vka_tex_get's caller
    if (seen_ms() <= 0) return;
    seen_open();
    if (g_seen_sf != vka_frame()) { seen_flush(); g_seen_sf = vka_frame(); }
    if (t->L.size > (16u << 20) || !t->mem || g_seen_sn >= SEEN_STASH) return;
    uint64_t k = seen_key(t); if (!k) return;
    k = seen_in_area(k);
    if (vts_has(&g_seen, k)) g_seen_miss[st == PC_MADE || st == PC_GONE ? 1 : seen_age(t->serial) > 1 ? 0 : 2]++;
    g_seen_stash[g_seen_sn++] = k; g_seen_sns += ns;
}
static int g_seen_pass;   // tex_preload's loop runs for the seen ones
static int g_seen_cur, g_seen_left;   // the walk: the next ID, and how many are left of this frame's lap
static int seen_take(pq_ent *q, treg_ent *ent, uint64_t until) {   // the next known texture that is registered, filled and not made: 1; none this frame, or its time is up: 0. Holds no lock
    uint32_t f = (uint32_t)vka_frame();
    int all = f > g_seen_light0 + SEEN_OLD_AFTER;   // (first what the load registered; then the rest, for an area entered from itself)
    while (now_ns() < until) {
        int id = 0; uint32_t rev = 0; uint64_t k = 0;
        pthread_mutex_lock(&g_tmu);
        for (int n = 0; g_si && g_seen_left > 0 && n < 8192; n++) {
            if (++g_seen_cur >= g_ntreg) g_seen_cur = 1;
            g_seen_left--;
            seen_ent *e = &g_si[g_seen_cur];
            if (!e->at || e->ep == g_seen_ep || e->next > f || (!all && e->at + SEEN_YOUNG < g_seen_light0)) continue;
            treg_ent *r = &g_treg[g_seen_cur];
            if (r->preloaded || r->img || !r->t.serial || !r->t.mem || map_get(r->t.serial) || (e->key && !vts_has(&g_seen, seen_in_area(e->key)))) { e->ep = g_seen_ep; continue; }
            id = g_seen_cur; rev = r->revision; k = e->key; *ent = *r; break;
        }
        int left = g_seen_left;
        pthread_mutex_unlock(&g_tmu);
        if (!id) { if (left <= 0) return 0; continue; }
        nvn_tex_layout(&ent->t.d, &ent->t.L);
        int live = ent->t.L.size && ent->t.L.size <= (16u << 20), wait = 0;
        if (live && !k) {
            nvn_pool_use(1);
            unsigned pf = 0; int sp = 0;
            live = !treg_dead(id, ent) && (!ent->t.pool || (nvn_pool_live(ent->t.pool, &pf, &sp) && !sp)) && !(pf & (NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_VIRTUAL));
            k = live ? seen_key(&ent->t) : 0;
            nvn_pool_use(0);
            wait = live && !k;   // (still on its way from storage: looked at again a few frames on)
        }
        pthread_mutex_lock(&g_tmu);
        if (g_treg[id].revision == rev) { if (wait) g_si[id].next = f + 6; else { g_si[id].key = k; g_si[id].ep = g_seen_ep; } }
        int has = live && k && vts_has(&g_seen, seen_in_area(k));
        pthread_mutex_unlock(&g_tmu);
        if (!has) continue;
        *q = (pq_ent){id, rev, f, 0}; g_seen_known++;
        return 1;
    }
    return 0;
}
static uint64_t seen_budget(void) {   // ns left of this frame's share, 0 outside a load screen; and the set's file, once a burst's textures are 5 s old
    static uint64_t frame, draws0, prev; static int light;
    uint64_t f = vka_frame(), d = vka_exec_draws();
    int begins = 0;
    if (f != frame) { int was = light; prev = d - draws0; light = prev < SEEN_LIGHT; begins = light && !was; draws0 = d; frame = f; g_seen_pass = 0; }
    double ms = seen_ms(); if (ms <= 0) return 0;
    seen_open();
    pthread_mutex_lock(&g_tmu);
    if (g_seen_sn && g_seen_sf != f) seen_flush();
    if (g_seen.changed && g_seen_path[0] && f > g_seen_chg_f + 150) {
        uint64_t t0 = now_ns(); int ok = vts_save(&g_seen, g_seen_path);
        if (!ok) g_seen_path[0] = 0;   // (no room: this run's are kept in memory)
        VLOG("textures seen at an arrival: %u %s (%.1f ms)", g_seen.n, ok ? "kept for the next run" : "could not be written", (now_ns() - t0) / 1e6);
    }
    if (begins) g_seen_light0 = f;
    uint64_t tag = atomic_load_explicit(&g_seen_tag, memory_order_relaxed);
    if (tag != g_seen_tag_had) { g_seen_tag_had = tag; g_seen_ep++; }   // (another area: every one is judged again, by the key it has)
    g_seen_left = g_ntreg;
    int any = g_seen.n && g_si;
    pthread_mutex_unlock(&g_tmu);
    return light && any && !g_seen_pass ? (uint64_t)(ms * 1e6) : 0;
}
static int tex_preload(VkCommandBuffer cb) {   // the recording thread, holding no lock; 1 = an image was made
    static int on = -1; if (on < 0) on = (int)VKA_ENV("DM_VK_TEX_PRELOAD", 0);
    if (!on || !cb) return 0;
    uint64_t slack = vka_exec_slot_ema_ns() * 6 / 10, cap = (uint64_t)(VKA_ENVF("DM_VK_TEX_PRELOAD_MS", 3.0) * 1e6), budget = slack < cap ? slack : cap;
    pthread_mutex_lock(&g_tmu);
    pl_scan_locked();
    int queued = g_pq_tail != g_pq_head, seen = 0;
    uint64_t lim = (uint64_t)VKA_ENV("DM_VK_TEX_PRELOAD_MB", 256) << 20;
    pthread_mutex_unlock(&g_tmu);
    { uint64_t sb = seen_budget(); if (sb) { seen = 1; g_seen_pass = 1; budget = sb; } }   // (a load screen: the known ones, once a frame)
    if (!seen && (!queued || budget < 300000)) return 0;
    if (g_pl_pend_b >= lim || g_npl >= PLN || pl_avail_mb() < (uint64_t)VKA_ENV("DM_VK_TEX_PRELOAD_AVAIL_MB", 2048)) { g_pl_skip_mem++; return 0; }
    uint64_t t0 = now_ns(); int made = 0;
    uint32_t age_max = (uint32_t)VKA_ENV("DM_VK_TEX_PRELOAD_AGE", 300);
    while (now_ns() - t0 < budget) {
        treg_ent ent; int id; pq_ent sq;
        if (seen && !seen_take(&sq, &ent, t0 + budget)) break;
        pthread_mutex_lock(&g_tmu);
        if (!seen && g_pq_tail == g_pq_head) { pthread_mutex_unlock(&g_tmu); break; }
        pq_ent q; if (seen) q = sq; else { q = g_pq[(g_pq_tail - 1) % PQN]; g_pq_tail--; }   // the newest first
        if ((uint32_t)vka_frame() - q.frame > age_max) {   // it and every older one: left to their first draw
            g_pl_aged += g_pq_tail - g_pq_head + 1;
            for (unsigned k = g_pq_head; k != g_pq_tail + 1; k++) { pq_ent a = k == g_pq_tail ? q : g_pq[k % PQN]; if (a.id > 0 && a.id < g_ntreg && g_treg[a.id].revision == a.rev) pc_state(g_treg[a.id].t.serial, PC_AGED); }
            g_pq_tail = g_pq_head; pthread_mutex_unlock(&g_tmu); break;
        }
        id = q.id;
        int ok = id > 0 && id < g_ntreg && g_treg[id].revision == q.rev && !g_treg[id].preloaded && g_treg[id].t.serial && g_treg[id].t.mem && !g_treg[id].img && !map_get(g_treg[id].t.serial);
        if (ok) {
            g_treg[id].preloaded = 1;   // (once a registration: one evicted unused is not made again)
            ent = g_treg[id]; nvn_tex_layout(&ent.t.d, &ent.t.L); vka_fmt f; int lk;
            if (!(ent.t.L.size && ent.t.L.size <= (16u << 20) && ent.t.d.target != NVN_TEXTURE_TARGET_BUFFER && ent.t.d.samples <= 1
                  && !(ent.t.d.flags & (NVN_TEXTURE_FLAGS_IMAGE | NVN_TEXTURE_FLAGS_COMPRESSIBLE | NVN_TEXTURE_FLAGS_SPARSE))
                  && vka_fmt_of(ent.t.d.format, &f) && (compressed(&f) || ent.t.has_layout))) { ok = 0; g_pl_kind++; pc_state(ent.t.serial, PC_KIND); }
            else if (live_first(ent.t.mem, &lk)) { ok = 0; g_pl_covered++; pc_state(ent.t.serial, PC_COVERED); }   // an image over its storage already: its first use shares it
        }
        pthread_mutex_unlock(&g_tmu);
        if (!ok) continue;
        nvn_pool_use(1);
        unsigned pf = 0; int sp = 0;
        int live = !treg_dead(id, &ent) && (!ent.t.pool || (nvn_pool_live(ent.t.pool, &pf, &sp) && !sp))
                   && !(pf & (NVN_MEMORY_POOL_FLAGS_CPU_NO_ACCESS | NVN_MEMORY_POOL_FLAGS_VIRTUAL)) && nvn_dirty_span(ent.t.mem, ent.t.L.size);
        if (!live || !pl_filled(&ent.t)) {
            nvn_pool_use(0);
            pthread_mutex_lock(&g_tmu);
            if (!live) { g_pl_kind++; pc_state(ent.t.serial, PC_KIND); }
            else if (!seen && q.tries < 2 && g_treg[id].revision == q.rev) { g_treg[id].preloaded = 0; q.tries++; pq_push_back(q); g_pl_retry++; }   // (its data not there yet: again after the newer ones)
            else { g_pl_empty++; pc_state(ent.t.serial, PC_EMPTY); }
            pthread_mutex_unlock(&g_tmu);
            continue;
        }
        g_first_sampled = 1;   // (a texture ID in the sampled table: its first use is a sample, as write_tex's)
        g_tex_preloading = 1;
        uint64_t n0 = atomic_load_explicit(&g_new_n, memory_order_relaxed);
        vka_img *im = treg_dead(id, &ent) ? NULL : vka_tex_get(&ent.t, cb);
        int fresh = im && atomic_load_explicit(&g_new_n, memory_order_relaxed) != n0;   // (else an image of the same storage and shape it now shares)
        g_tex_preloading = 0;
        g_first_sampled = 0;
        nvn_pool_use(0);
        if (!im) continue;
        pthread_mutex_lock(&g_tmu);
        dirty(&g_tdirty, &g_ntd, &g_tdcap, &g_tdflag, 1 << 20, id);   // the next prepare writes its slot with the image
        if (fresh) {
            pc_state(ent.t.serial, PC_MADE);
            if (g_npl < PLN) { g_pl[g_npl].serial = im->serial; g_pl[g_npl].frame = vka_frame(); g_pl[g_npl].bytes = im->bytes; g_pl[g_npl].qframe = q.frame; g_npl++; }
            g_pl_made++; g_pl_made_b += im->bytes; g_pl_pend_b += im->bytes; made++; if (seen) { g_seen_made++; g_seen_made_b += im->bytes; }
        } else g_pl_shared++;
        pthread_mutex_unlock(&g_tmu);
        if (g_pl_pend_b >= lim) break;
    }
    static uint64_t logged, log_frame;
    if (made) vka_up_throttle();
    if (made || (logged && vka_frame() >= log_frame + 1800)) {   // (and at least a minute apart once it has made any, so a long run's last figures are logged)
        uint64_t k = made ? ++logged : logged;
        if (k <= 4 || !(k & (k - 1)) || vka_frame() >= log_frame + 1800) {
            log_frame = vka_frame();
            VLOG("texture preload: %llu images made (%.1f MiB) in the recording thread's idle time, %llu used since (%.1f MiB; lead %.0f frames from slot write to first draw, %.0f from made), "
                 "%llu evicted unused (%.1f MiB); %.1f MiB made and not used yet, %u queued; this time %d in %.2f ms of a %.2f ms budget; left to their first draw: %llu aged past %u frames, "
                 "%llu not a file texture or not tracked, %llu with an image over their storage, %llu still empty (%llu retries), %llu content not followed, %llu shared; "
                 "%llu times held back by memory (DM_VK_TEX_PRELOAD)", (unsigned long long)g_pl_made, g_pl_made_b / 1048576.0,
                 (unsigned long long)g_pl_used, g_pl_used_b / 1048576.0, g_pl_used ? (double)g_pl_lead_sum / g_pl_used : 0.0, g_pl_used ? (double)g_pl_wait_sum / g_pl_used : 0.0,
                 (unsigned long long)g_pl_gone, g_pl_gone_b / 1048576.0, g_pl_pend_b / 1048576.0, g_pq_tail - g_pq_head,
                 made, (now_ns() - t0) / 1e6, budget / 1e6, (unsigned long long)g_pl_aged, age_max, (unsigned long long)g_pl_kind, (unsigned long long)g_pl_covered,
                 (unsigned long long)g_pl_empty, (unsigned long long)g_pl_retry, (unsigned long long)g_pl_refused, (unsigned long long)g_pl_shared, (unsigned long long)g_pl_skip_mem);
        }
    }
    return made > 0;
}
// DM_VK_LIGHT_ATLAS_EAGER=1 (live; Alpine's Ocarina of Time bundle, after Asterwake's DM_VK_OOT_LIGHT_ATLAS_PREFETCH): a texture with the shape of a baked-lighting
// atlas (a single-level 2D RGTC2 map, or a three-layer BC6H / BC7 array, sampled only) is made when its pool slot is written. The lit materials read these only through
// the pool, so a slot written before its image exists holds the null view until the GPU's read is reported a frame later (Texture pool reads): in Hyrule Field the
// cliffs flashed dark on the first frames of a new area. A few such textures an area, unlike DM_VK_EAGER_TEX's every texture
static int light_atlas_shape(const treg_ent *e) {
    const nvn_texdesc *d = &e->t.d;
    if (e->img || !e->t.mem || (d->flags && d->flags != NVN_TEXTURE_FLAGS_IMAGE) || d->levels != 1 || d->samples > 1) return 0;
    if (d->target == NVN_TEXTURE_TARGET_2D && d->depth == 1) return d->format == NVN_FORMAT_RGTC2_UNORM;
    return d->target == NVN_TEXTURE_TARGET_2D_ARRAY && d->depth == 3 && (d->format == NVN_FORMAT_BPTC_UFLOAT || d->format == NVN_FORMAT_BPTC_UNORM);
}
static void write_tex(int id, VkCommandBuffer cb, VkWriteDescriptorSet *w, VkDescriptorImageInfo *ii, uint64_t *serial) {   // caller holds g_tmu; it is let go while the image is made. serial: the image's (0: the null view)
    treg_ent ent = g_treg[id], *e = &ent;
    if (e->img && VKA_ENV("DM_VK_IMG_UPGRADE", 1)) e->t.d.flags |= NVN_TEXTURE_FLAGS_IMAGE;   // an image registration is image intent (nvn_mtl.m image_prepare), with or without the texture's IMAGE flag
    // DM_VK_EAGER_TEX=1: the slot's image is made here (and uploaded) when it is not made yet. A texture a shader reads only through the pool (a bindless handle from a
    // record in a storage buffer, as agl / gsys lit materials read their lightmaps) has no other first use, and a slot written while its image is not made stays the null
    // view (reads 0) until something rewrites it (Ocarina of Time's lightmaps: black walls in Link's house). Default 0, only an image already made is named: making one for
    // every registered texture made an image of every texture the game holds in its pools, kept while the pool lives (vka_tex_prune_locked), on top of the pools themselves:
    // Ocarina of Time 6,000 images and 3.1-3.6 GiB of them in Link's house instead of 1,400 and 1.6 GiB, up to 4.5 GiB on a roam, and Android's low-memory killer closed it
    // (docs/reference/rendering.md "Textures read only through the pool were never made", issue #97). Open: make such a texture at its first read through the pool
    // A slot the GPU read through the pool while it held the null view (PFB_WANT, "Texture pool reads") is made here as a first use: the image the read asked for
    int want = g_pfb_st && (g_pfb_st[id] & PFB_WANT), eager = want || VKA_ENV("DM_VK_EAGER_TEX", 0);
    if (!eager && !e->light_prefetched && VKA_ENV("DM_VK_LIGHT_ATLAS_EAGER", 0) && light_atlas_shape(e)) {
        eager = 1;
        g_treg[id].light_prefetched = 1;   // prefetch once per registration; an evicted atlas reloads via PFB_WANT if sampled again
    }
    if (want) g_pfb_st[id] &= (uint8_t)~PFB_WANT;
    vka_img *im = NULL;
    if (eager) {
        pthread_mutex_unlock(&g_tmu);
        nvn_pool_use(1);
        g_first_sampled = !e->img;   // (a texture ID in the sampled table: a first use here is a sample, nvn2_sampled_content)
        im = treg_dead(id, e) ? NULL : vka_tex_get(&e->t, cb);
        g_first_sampled = 0;
        nvn_pool_use(0);
        if (im) { pthread_mutex_lock(&g_tmu); im->holds++; pthread_mutex_unlock(&g_tmu); }
    } else {
        smap_ent *se = e->t.serial ? map_get(e->t.serial) : NULL;
        im = se ? se->im : NULL;
        if (im) im->holds++;
        pthread_mutex_unlock(&g_tmu);
    }
    // (img_storage_upgrade runs without nvn_pool_use: it copies image to image and never reads the storage)
    if (im && e->img && im->m.z) { pthread_mutex_lock(&g_tmu); img_own(im, cb); pthread_mutex_unlock(&g_tmu); }   // (shaders write it: memory of its own first)
    if (im && e->img && !(im->usage & VK_IMAGE_USAGE_STORAGE_BIT)) { pthread_mutex_lock(&g_tmu); img_storage_upgrade(im, cb, VK_FORMAT_UNDEFINED); pthread_mutex_unlock(&g_tmu); }
    if (im && e->img) { VkFormat need = img_view_learn(e, im); if (need) { pthread_mutex_lock(&g_tmu); img_storage_upgrade(im, cb, need); pthread_mutex_unlock(&g_tmu); } }
    VkImageView view = (im && !treg_dead(id, e)) ? view_of(e, im, -1, 0, VK_FORMAT_UNDEFINED) : VK_NULL_HANDLE;
    if (!view) view = g_null_view;
    *serial = view != g_null_view && im ? im->serial : 0;
    pthread_mutex_lock(&g_tmu);
    if (im && view != g_null_view) im->pool_named = 1;   // (a slot names it: let go, it stays as a zombie for the parts that read the slot, zomb_keep_locked)
    if (!im && !eager && !e->img && !e->preloaded && e->t.serial && e->t.mem) pq_push(id, e->revision);   // (not made yet: the texture preload may make it in idle time)
    if (g_pfb_st && !e->img && vkps_current(e->revision, g_treg[id].revision)) {
        if (want && im) { g_pfb_made++; g_pfb_made_b += im->bytes; if (g_pfb_st[id] & PFB_MADE) g_pfb_again++; g_pfb_st[id] |= PFB_MADE; }   // (again: an ID whose image a read made before, evicted since)
    }
    im_unhold_locked(im);
    if (im && e->img) { pthread_mutex_unlock(&g_tmu); vka_img_written(im); pthread_mutex_lock(&g_tmu); }   // an image registration: shaders write it (vka_tex_id_view)
    *ii = (VkDescriptorImageInfo){VK_NULL_HANDLE, view, VK_IMAGE_LAYOUT_GENERAL};
    *w = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_set, .dstBinding = e->img ? 2 : 0, .dstArrayElement = (uint32_t)id, .descriptorCount = 1,
                                .descriptorType = e->img ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = ii};
}

// ---------- What each slot of the pool tables holds ----------
// The pool tables (set 1: the sampled table, binding 0, and the image table, binding 2) are one update-after-bind set that every command buffer in flight reads.
// UPDATE_UNUSED_WHILE_PENDING lets a slot be written while command buffers are pending only when none of them uses it; a shader that reads texture ID i through the pool
// (a bindless handle from memory: GPU-driven materials) uses slot i, and the host cannot know which IDs a pending part reads. Until 2026-11-10 every direct binding of a
// texture (id_view, at each draw or dispatch that named it) wrote its slot with the view in that binding's shape and class: a compute pass that binds a texture as a
// storage image in another format, or a shader that samples it as another type, wrote another view into the slot than a draw before it, and back again at the next
// binding of the first kind, while the parts recorded before were already on the GPU reading that slot. With GPU waits on, Mario Kart World 1.8.0's frames alternate
// between queue 1's render parts and queue 6's compute parts up to six times, each handed to the queue as soon as it is recorded (the GPU idles, so it runs each part
// while the next one, of the other queue, is recorded and rewrites the slots the running one reads). Now a slot holds one view: the texture's own (its registration's
// type, format and range: what write_tex writes at a submission's start), written only when it changes (a first image, an image made again); a binding's own view goes
// only into that draw's descriptors. g_sv: the view each slot was last written with and its image's serial (under g_tmu; a view handle may be reused once its image is
// gone, a serial never is). DM_VK_POOL_SLOT_BIND=1 (live) writes the binding's view as before
static vkps g_sv[3];   // bindings 0 (sampled) and 2 (images) (vka_poolslot.h)
static uint64_t g_slot_bindw;   // slots written with a binding's own view (DM_VK_POOL_SLOT_BIND=1)
void vka_tex_slot_counts(uint64_t *writes, uint64_t *changes) { pthread_mutex_lock(&g_tmu); *writes = g_sv[0].writes + g_sv[2].writes; *changes = g_sv[0].changes + g_sv[2].changes; pthread_mutex_unlock(&g_tmu); }
// Slot id of binding b will hold v: 1 = write it (another view than it holds, or not known yet), 0 = it holds v already. why: 1 a binding, 2 a submission's start
static int slot_put_locked(int b, int id, VkImageView v, uint64_t serial, uint32_t revision, int why) {
    if (b < 0 || b > 2 || id <= 0 || !v) return v != VK_NULL_HANDLE;
    if (!vkps_current(revision, g_treg[id].revision)) return 0;
    if (b == 0 && g_pfb_st) {
        if (v == g_null_view) g_pfb_st[id] |= PFB_NULL;
        else g_pfb_st[id] &= (uint8_t)~PFB_NULL;
    }
    const void *old = NULL;
    if (!vkps_put(&g_sv[b], (uint32_t)id, (const void *)v, serial, &old)) return 0;
    if (old) vka_qtrace(QT_SLOT, (uint64_t)why, 0, (uint64_t)(uintptr_t)old, (uint32_t)b, (uint32_t)id, 0, 0, (const volatile void *)v);
    return 1;
}
// ---------- Per-draw lookups (vka_draw.c) ----------
// A shader's binding names the shape it samples (dim: SPIR-V Dim, array, multisample, sampled type): the view is made in that shape when the image allows it, else none
static int dim_view_type(uint8_t dim) {
    int a = (dim & DMSH_VK_DIM_ARRAY) != 0;
    switch (dim & DMSH_VK_DIM_MASK) {
    case 0: return a ? VK_IMAGE_VIEW_TYPE_1D_ARRAY : VK_IMAGE_VIEW_TYPE_1D;
    case 1: return a ? VK_IMAGE_VIEW_TYPE_2D_ARRAY : VK_IMAGE_VIEW_TYPE_2D;
    case 2: return VK_IMAGE_VIEW_TYPE_3D;
    case 3: return a ? VK_IMAGE_VIEW_TYPE_CUBE_ARRAY : VK_IMAGE_VIEW_TYPE_CUBE;
    default: return -1;
    }
}
// When img_storage_upgrade or img_own swaps im->img mid-submission (id_view, vka_tex_own), redirty_ids only queues im's pool slots for the next submission's vka_tex_prepare:
// a later draw or dispatch of this submission that reads im through another texture ID of the pool (set 1) still sees the old VkImage and misses what was just written to
// the new one (ported from Peanuts Native 27de22c9, GPL; there NBA 2K26's arena probe cube map, upgraded at its first compute write and sampled through set 1 in the same
// submission, was black). Every registered pool slot of im is written now (the caller holds an im->holds reference, not g_tmu)
static void rewrite_pool_slots_now(vka_img *im) {
    if (!g_set || !im) return;
    struct { int id; treg_ent e; } st[64], *list = st; int n = 0, cap = 64;
    pthread_mutex_lock(&g_tmu);
    for (int id = 1; id < g_ntreg; id++) {
        const treg_ent *t = &g_treg[id];
        if (!t->t.serial) continue;
        smap_ent *se = map_get(t->t.serial);
        if (!se || se->im != im) continue;
        if (n == cap) {
            int nc = cap * 2;
            void *p = list == st ? malloc((size_t)nc * sizeof *list) : realloc(list, (size_t)nc * sizeof *list);
            if (!p) break;
            if (list == st) memcpy(p, st, (size_t)n * sizeof *list);
            list = p; cap = nc;
        }
        list[n].id = id; list[n].e = *t; n++;
    }
    pthread_mutex_unlock(&g_tmu);
    enum { BATCH = 64 }; VkWriteDescriptorSet w[BATCH]; VkDescriptorImageInfo ii[BATCH]; int nw = 0;
    for (int k = 0; k < n; k++) {
        int id = list[k].id; const treg_ent *e = &list[k].e;
        if (id >= (int)(e->img ? g_nimg_slots : g_ntex_slots)) continue;
        VkImageView sv = treg_dead(id, e) ? VK_NULL_HANDLE : view_of(e, im, -1, 0, VK_FORMAT_UNDEFINED);
        if (!sv) continue;
        pthread_mutex_lock(&g_tmu);
        int same = g_treg[id].t.serial == e->t.serial && g_treg[id].img == e->img;
        int put = same && slot_put_locked(e->img ? 2 : 0, id, sv, im->serial, e->revision, 1);
        pthread_mutex_unlock(&g_tmu);
        if (!put) continue;
        ii[nw] = (VkDescriptorImageInfo){VK_NULL_HANDLE, sv, VK_IMAGE_LAYOUT_GENERAL};
        w[nw] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_set, .dstBinding = e->img ? 2 : 0, .dstArrayElement = (uint32_t)id, .descriptorCount = 1,
                                       .descriptorType = e->img ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &ii[nw]};
        if (++nw == BATCH) { vk.vkUpdateDescriptorSets(V.dev, (uint32_t)nw, w, 0, NULL); nw = 0; }
    }
    if (nw) vk.vkUpdateDescriptorSets(V.dev, (uint32_t)nw, w, 0, NULL);
    if (list != st) free(list);
}
static VkImageView id_view(int id, VkCommandBuffer cb, uint8_t dim, int storage, vka_img **imo, VkFormat force, vksm_stamp *stamp);
VkImageView vka_tex_id_view(int id, VkCommandBuffer cb, uint8_t dim, int storage, VkImageLayout *layout) {
    if (layout) *layout = VK_IMAGE_LAYOUT_GENERAL;
    return id_view(id, cb, dim, storage, NULL, VK_FORMAT_UNDEFINED, NULL);
}
static int in_fb(const vka_img *im) {
    if (V.replay_hot) {
        if (!g_nfb) return 0;
        if (g_nfb == 1) return g_fb_im[0] == im;
        if (!(g_fb_bits & fb_bit(im))) return 0;
    }
    for (int i = 0; i < g_nfb; i++) if (g_fb_im[i] == im) return 1;
    return 0;
}   // (a view of a pass's own target is cut to its other levels: view_of)
// Texture ID id stands for an image the open pass draws into (any level): 1 = colour attachment, 2 = depth / stencil attachment, 0 = neither. A draw sampling it after a
// game barrier inside the pass (or sampling depth after SetRenderTargets continued the pass) needs the pass ended first (vka_draw.c). An ID whose image is not made yet is
// not one (the pass's attachments were made when it opened; make_images ends the pass for a new one anyway)
int vka_tex_id_in_pass(int id) {
    if (!g_nfb || id <= 0) return 0;
    pthread_mutex_lock(&g_tmu);
    int r = 0;
    if (id < g_ntreg && g_treg[id].t.serial) { smap_ent *e = map_get(g_treg[id].t.serial); if (e && e->im && in_fb(e->im)) r = e->im->f.kind >= 3 ? 2 : 1; }
    pthread_mutex_unlock(&g_tmu);
    return r;
}
// The plane a texture ID of a depth / stencil image reads, as view_of picks its view's aspect: VKDS_STENCIL for a stencil-mode texture or view or an image without depth,
// else VKDS_DEPTH; VKDS_BOTH when not known (vka_draw.c's pass feedback rule, vka_dsplanes.h)
int vka_tex_id_ds_planes(int id) {
    int r = VKDS_BOTH;
    pthread_mutex_lock(&g_tmu);
    if (id > 0 && id < g_ntreg && g_treg[id].t.serial) {
        const treg_ent *e = &g_treg[id]; smap_ent *s = map_get(e->t.serial);
        if (s && s->im && s->im->aspect != VK_IMAGE_ASPECT_COLOR_BIT)
            r = e->t.stencil || (e->has_v && e->v.set_dsmode && e->v.dsmode) || !(s->im->aspect & VK_IMAGE_ASPECT_DEPTH_BIT) ? VKDS_STENCIL : VKDS_DEPTH;
    }
    pthread_mutex_unlock(&g_tmu);
    return r;
}
typedef struct { int id; uint8_t dim, bucket; uint32_t ver, gen, epoch; vka_img *im; VkImageView v; } vmemo;
static vmemo g_vm[8192]; static struct { int id; uint32_t ver; VkSampler s; } g_sm[2048];
static inline vmemo *vm_slot(int id, uint8_t dim) {
    if (V.replay_hot) return &g_vm[(((unsigned)id * 2654435761u) ^ ((unsigned)dim * 40503u)) & 8191];
    return &g_vm[((unsigned)id * 7u + dim) & 2047];
}
static inline int vm_hit(const vmemo *m, int id, uint8_t dim) {
    return m->id == id && m->dim == dim && g_tver && m->ver == atomic_load_explicit(&g_tver[id], memory_order_relaxed)
        && m->gen == atomic_load_explicit(&g_tgen, memory_order_relaxed)
        && (!V.scoped_map || vksm_stamp_valid(g_map_epochs, (vksm_stamp){m->bucket, m->epoch})) && !in_fb(m->im);
}
int vka_tex_id_in_pass_rec(int id, uint8_t dim) {
    if (!g_nfb || id <= 0) return 0;
    if (id < (1 << 20) && g_tex_memo) {
        const vmemo *m = vm_slot(id, dim);
        if (m->id == id && m->dim == dim && g_tver && m->ver == atomic_load_explicit(&g_tver[id], memory_order_relaxed)
            && m->gen == atomic_load_explicit(&g_tgen, memory_order_relaxed)
            && (!V.scoped_map || vksm_stamp_valid(g_map_epochs, (vksm_stamp){m->bucket, m->epoch})) && m->im)
            return in_fb(m->im) ? (m->im->f.kind >= 3 ? 2 : 1) : 0;
    }
    return vka_tex_id_in_pass(id);
}
// Texture ID id shares a serial or overlaps storage with any attachment in rt (for hoisting direct-texture mesh draws past a game barrier: DM_VK_MESH_EMU_HOIST_TEX)
int vka_tex_id_overlaps_rt(int id, const p_set_rt *rt, int has_rt) {
    if (!has_rt || !rt || id <= 0) return 0;
    pthread_mutex_lock(&g_tmu);
    int r = 0;
    if (id < g_ntreg && g_treg[id].t.serial) {
        const tex_t *t = &g_treg[id].t;
        uint64_t tlo = (uint64_t)(uintptr_t)t->mem, thi = tlo && t->L.size ? tlo + t->L.size : 0;
        for (int i = 0; i < rt->n && i < 8 && !r; i++) {
            const tex_t *c = rt->color[i];
            if (!c) continue;
            if (c->serial == t->serial) { r = 1; break; }
            uint64_t clo = (uint64_t)(uintptr_t)c->mem, chi = clo && c->L.size ? clo + c->L.size : 0;
            if (thi && chi && tlo < chi && clo < thi) { r = 1; break; }
        }
        if (!r && rt->depth) {
            const tex_t *d = rt->depth;
            if (d->serial == t->serial) r = 1;
            else {
                uint64_t dlo = (uint64_t)(uintptr_t)d->mem, dhi = dlo && d->L.size ? dlo + d->L.size : 0;
                if (thi && dhi && tlo < dhi && dlo < thi) r = 1;
            }
        }
    }
    pthread_mutex_unlock(&g_tmu);
    return r;
}
// vka_tex_id_view for the recording thread (one thread at a time: the replay worker, or the submitting thread inline), with the memo; storage images take the full path
VkImageView vka_tex_id_view_rec(int id, VkCommandBuffer cb, uint8_t dim, int storage, VkImageLayout *layout) {
    if (layout) *layout = VK_IMAGE_LAYOUT_GENERAL;
    if (storage || id <= 0 || id >= (1 << 20) || !g_tex_memo) return id_view(id, cb, dim, storage, NULL, VK_FORMAT_UNDEFINED, NULL);
    vmemo *m = vm_slot(id, dim);
    if (vm_hit(m, id, dim)) {
        if (m->im && (m->im->last_fence != g_rec_fence || m->im->last_frame != g_rec_frame || m->im->gstale || m->im->gcov_frame)) {
            m->im->last_frame = g_rec_frame; m->im->last_fence = g_rec_fence; m->im->gstale = 0;
            if (m->im->gcov_frame) gcov_note(m->im);
        }
        return m->v;
    }
    uint32_t gen = atomic_load_explicit(&g_tgen, memory_order_acquire), ver = g_tver ? atomic_load_explicit(&g_tver[id], memory_order_acquire) : 0;
    vka_img *im = NULL; vksm_stamp st = {0}; VkImageView v = id_view(id, cb, dim, 0, &im, VK_FORMAT_UNDEFINED, V.scoped_map ? &st : NULL);
    if (im) { im->last_frame = g_rec_frame; im->last_fence = g_rec_fence; }
    if (v && im && g_tver && !in_fb(im)) *m = (vmemo){id, dim, st.bucket, ver, gen, st.value, im, v};
    return v;
}
int vka_tex_id_pending_rec(int id, uint8_t dim) {   // 0 at once when the memo holds the ID (its image was made)
    if (id > 0 && id < (1 << 20) && g_tex_memo && vm_hit(vm_slot(id, dim), id, dim)) return 0;
    return vka_tex_id_pending(id);
}
// ---------- 3D textures sampled as 2D arrays (DM_VK_VOL2D) ----------
// A shader may sample a 3D texture through a 2D-array binding, picking the slice as the layer: Ocarina of Time's layout merge shader (9b310b3349825e9a,
// /Layout2Shader/MergeShader) reads the 128x72x96 R16F fog volumes so (layer from a flat input, c6[0].x choosing the array path). Vulkan has no sampled 2D-array view of a
// 3D image, so the binding read as unbound: zeros, logged as "has no view of shape 0x9". Here level 0 of the 3D image is copied into a 2D-array image of depth layers
// (Vulkan 1.1's 3D <-> 2D-array copy: the depth extent is the layer count), outside the render pass and between full barriers, at its first such use in a frame and again
// after a GPU write into the 3D image was recorded since the copy (wr_seq), and the binding takes a 2D-array view of that copy, with the view's component mapping.
// Its other levels are not copied (a 3D level halves the depth, which a 2D array's layers do not). DM_VK_VOL2D (live, default 1; 0: unbound, as before)
enum { NVOL = 16 };
typedef struct { uint64_t serial; VkImage src; VkFormat fmt, vfmt; VkComponentMapping m; uint32_t w, h, d, seq; VkImage img; VkDeviceMemory mem; VkImageView v; uint64_t copied, last; int laid, flat; } vol_t;   // flat: its first slice alone, every level, as a 2D image
static vol_t g_vol[NVOL]; static int g_nvol; static pthread_mutex_t g_volmu = PTHREAD_MUTEX_INITIALIZER;
static int vol_on(void) { return VKA_ENV("DM_VK_VOL2D", 1) != 0; }
static int vol_dim(uint8_t dim) { return (dim & (DMSH_VK_DIM_MASK | DMSH_VK_DIM_ARRAY | DMSH_VK_DIM_MS | DMSH_VK_DIM_DEPTH)) == (1 | DMSH_VK_DIM_ARRAY); }
// A plain 2D binding of a 3D texture reads its first slice (Mario Kart World's vehicles and characters: d92d9b75e2cc7dad of DrivePassShaderDefault on a 64x64x64 volume of 7 levels; it read
// zeros). Such IDs are noted where the binding finds no view (vka_vol2d_view), so other 2D bindings are not looked at. Its copy is made again after a GPU write and every 600 frames
static int flat_dim(uint8_t dim) { return (dim & (DMSH_VK_DIM_MASK | DMSH_VK_DIM_ARRAY | DMSH_VK_DIM_MS | DMSH_VK_DIM_DEPTH)) == 1; }
static _Atomic int g_flat[32], g_nflat;
static int flat_id(int id) { int n = atomic_load_explicit(&g_nflat, memory_order_acquire); for (int i = 0; i < n && i < 32; i++) if (atomic_load_explicit(&g_flat[i], memory_order_relaxed) == id) return 1; return 0; }
static void flat_want(int id) {   // (g_volmu held)
    int n = atomic_load(&g_nflat); if (n >= 32 || flat_id(id)) return;
    atomic_store(&g_flat[n], id); atomic_store_explicit(&g_nflat, n + 1, memory_order_release);
}
static int vol_kind(int id, uint8_t dim) { return vol_dim(dim) ? 1 : flat_dim(dim) && atomic_load_explicit(&g_nflat, memory_order_relaxed) && flat_id(id) ? 2 : 0; }   // 0 not one, 1 slices as layers, 2 the first slice
static int vol_stale(const vol_t *x, const vka_img *im) { uint64_t fr = vka_frame(); return !x || !x->copied || x->seq != im->wr_seq || (x->flat ? fr - x->copied > 600 : x->copied != fr); }
static void vol_destroy(void *p) { vol_t *x = p; if (x->v) vk.vkDestroyImageView(V.dev, x->v, NULL); if (x->img) vk.vkDestroyImage(V.dev, x->img, NULL); if (x->mem) vk.vkFreeMemory(V.dev, x->mem, NULL); free(x); }
static void vol_retire(vol_t *x) { vol_t *c = malloc(sizeof *c); if (c) { *c = *x; vka_after(vka_fence_last() + 1, vol_destroy, c); } memset(x, 0, sizeof *x); }
// Texture ID id's 3D image and registration, when it is one a 2D-array binding can read through a copy (g_tmu not held); NULL otherwise. Made when not yet made (cb given)
static vka_img *vol_src(int id, VkCommandBuffer cb, treg_ent *eo) {
    pthread_mutex_lock(&g_tmu);
    if (id <= 0 || id >= g_ntreg || !g_treg[id].t.serial) { pthread_mutex_unlock(&g_tmu); return NULL; }
    treg_ent e = g_treg[id];
    int tgt = e.has_v && e.v.set_target ? e.v.target : e.t.d.target;
    vka_img *im = NULL;
    if (!cb) { smap_ent *s = map_get(e.t.serial); im = s ? s->im : NULL; }
    pthread_mutex_unlock(&g_tmu);
    if (tgt != NVN_TEXTURE_TARGET_3D || e.t.d.target != NVN_TEXTURE_TARGET_3D) return NULL;
    if (cb) { nvn_pool_use(1); im = treg_dead(id, &e) ? NULL : vka_tex_get(&e.t, cb); nvn_pool_use(0); }
    if (!im || !im->img || im->d.target != NVN_TEXTURE_TARGET_3D || im->samples > 1 || im->aspect != VK_IMAGE_ASPECT_COLOR_BIT || im->par || im->base || im->rs || im->vpool) return NULL;
    if (im->depth < 1 || im->depth > V.props.limits.maxImageArrayLayers) return NULL;
    // (2026-12-13, build 598) Only volumes up to DM_VK_VOL2D_MAX_TEXELS (default 2,097,152) are copied: the fog volumes this was made for are 128x72x96 (884,736). The
    // same layout merge shader also reads a 512x512x64 RGB10A2 volume (texture ID 850, serial 4258, compute-written) through a 2D-array binding; copied, every frame, the
    // player saw all the foliage white (build 597), and it cost a 64 MiB copy a frame. Past the limit it reads as unbound, as before build 591
    { static long mx = -1; if (mx < 0) mx = VKA_ENV("DM_VK_VOL2D_MAX_TEXELS", 2097152);
      if (mx > 0 && (uint64_t)im->w * im->h * im->depth > (uint64_t)mx) return NULL; }
    *eo = e;
    return im;
}
static vol_t *vol_find(const vka_img *im, int flat) {   // (g_volmu held)
    for (int i = 0; i < g_nvol; i++) if (g_vol[i].img && g_vol[i].src == im->img && g_vol[i].serial == im->serial && g_vol[i].flat == flat) return &g_vol[i];
    return NULL;
}
static vol_t *vol_make(const treg_ent *e, const vka_img *im, int flat) {   // (g_volmu held)
    uint32_t lv = flat ? im->levels : 1, la = flat ? 1 : im->depth;
    vka_fmt f = view_fmt(e, im);
    VkFormat fmt = im->f.vk, vfmt = e->img ? f.vk : f.view;
    if (!(feats(vfmt) & VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT)) return NULL;
    VkImageFormatListCreateInfo fl = {VK_STRUCTURE_TYPE_IMAGE_FORMAT_LIST_CREATE_INFO, .viewFormatCount = 2, .pViewFormats = (VkFormat[]){fmt, vfmt}};
    VkImageCreateInfo ci = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .pNext = vfmt != fmt ? &fl : NULL, .flags = vfmt != fmt ? VK_IMAGE_CREATE_MUTABLE_FORMAT_BIT : 0,
                            .imageType = VK_IMAGE_TYPE_2D, .format = fmt, .extent = {im->w, im->h, 1}, .mipLevels = lv, .arrayLayers = la, .samples = VK_SAMPLE_COUNT_1_BIT,
                            .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, .sharingMode = VK_SHARING_MODE_EXCLUSIVE,
                            .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
    vol_t x = {im->serial, im->img, fmt, vfmt, view_swz(e), im->w, im->h, im->depth, 0, VK_NULL_HANDLE, VK_NULL_HANDLE, VK_NULL_HANDLE, 0, 0, 0, flat};
    VkResult r = vk.vkCreateImage(V.dev, &ci, NULL, &x.img);
    if (!r) {
        VkMemoryRequirements mr; vk.vkGetImageMemoryRequirements(V.dev, x.img, &mr);
        uint32_t ty = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0); if (ty == UINT32_MAX) ty = vka_mem_type(mr.memoryTypeBits, 0, 0);
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = ty};
        r = ty == UINT32_MAX ? VK_ERROR_OUT_OF_DEVICE_MEMORY : vk.vkAllocateMemory(V.dev, &ai, NULL, &x.mem);
        if (!r) r = vk.vkBindImageMemory(V.dev, x.img, x.mem, 0);
    }
    if (!r) {
        VkImageViewCreateInfo vi = {VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO, .image = x.img, .viewType = flat ? VK_IMAGE_VIEW_TYPE_2D : VK_IMAGE_VIEW_TYPE_2D_ARRAY, .format = vfmt, .components = x.m,
                                    .subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, lv, 0, la}};
        r = vk.vkCreateImageView(V.dev, &vi, NULL, &x.v);
    }
    if (r) {
        static _Atomic int k; if (atomic_fetch_add(&k, 1) < 8) VRED("3D texture serial %llu %ux%ux%u (VkFormat %d): its 2D-array copy could not be made (%d): it reads as unbound", (unsigned long long)im->serial, im->w, im->h, im->depth, fmt, r);
        vol_t *c = malloc(sizeof *c); if (c) { *c = x; vol_destroy(c); }
        return NULL;
    }
    int slot = -1;
    for (int i = 0; i < g_nvol; i++) if (!g_vol[i].img) { slot = i; break; }
    if (slot < 0 && g_nvol < NVOL) slot = g_nvol++;
    if (slot < 0) { slot = 0; for (int i = 1; i < NVOL; i++) if (g_vol[i].last < g_vol[slot].last) slot = i; vol_retire(&g_vol[slot]); }   // the least recently bound goes
    g_vol[slot] = x;
    return &g_vol[slot];
}
// 1 when a draw's binding of texture ID id at shape dim reads a 3D texture through a 2D-array copy that has to be made or made again first (outside the pass: vka_draw.c make_images)
int vka_vol2d_pending(int id, uint8_t dim) {
    int kd = vol_kind(id, dim); if (!kd || !vol_on()) return 0;
    if (id > 0 && id < (1 << 20) && g_tex_memo && vm_hit(vm_slot(id, dim), id, dim)) return 0;   // a view of its own (not a 3D texture)
    treg_ent e; vka_img *im = vol_src(id, VK_NULL_HANDLE, &e);
    if (!im) {   // not made yet: made at the refresh when it is a 3D texture
        pthread_mutex_lock(&g_tmu);
        int t3 = id > 0 && id < g_ntreg && g_treg[id].t.serial && g_treg[id].t.d.target == NVN_TEXTURE_TARGET_3D;
        smap_ent *s = t3 ? map_get(g_treg[id].t.serial) : NULL; int made = s && s->im;
        pthread_mutex_unlock(&g_tmu);
        return t3 && !made;
    }
    pthread_mutex_lock(&g_volmu);
    int p = vol_stale(vol_find(im, kd == 2), im);
    pthread_mutex_unlock(&g_volmu);
    return p;
}
void vka_vol2d_refresh(int id, uint8_t dim, VkCommandBuffer cb) {
    int kd = vol_kind(id, dim); if (!cb || !kd || !vol_on()) return;
    treg_ent e; vka_img *im = vol_src(id, cb, &e);
    if (!im) return;
    pthread_mutex_lock(&g_volmu);
    vol_t *x = vol_find(im, kd == 2); if (!x) x = vol_make(&e, im, kd == 2);
    uint64_t fr = vka_frame();
    if (!x || !vol_stale(x, im)) { pthread_mutex_unlock(&g_volmu); return; }
    vka_barrier(cb);   // the work recorded before (writes into the 3D image) before the copy reads it
    if (!x->laid) { vka_img_barrier(cb, x->img, VK_IMAGE_ASPECT_COLOR_BIT, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL); x->laid = 1; }
    VkImageCopy c = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, x->d}, {0, 0, 0}, {x->w, x->h, x->d}};
    VkImageCopy cs[16]; uint32_t nc = 1; cs[0] = c;
    if (x->flat) for (nc = 0; nc < im->levels && nc < 16; nc++) { uint32_t cw = x->w >> nc, ch = x->h >> nc; cs[nc] = (VkImageCopy){{VK_IMAGE_ASPECT_COLOR_BIT, nc, 0, 1}, {0, 0, 0}, {VK_IMAGE_ASPECT_COLOR_BIT, nc, 0, 1}, {0, 0, 0}, {cw ? cw : 1, ch ? ch : 1, 1}}; }
    vk.vkCmdCopyImage(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, x->img, VK_IMAGE_LAYOUT_GENERAL, nc, cs);
    vka_barrier(cb);   // the copy before the draws that sample it
    x->copied = fr; x->seq = im->wr_seq; x->last = fr;
    if (x->flat) { static int nf; if (nf++ < 8) VLOG("3D texture read as a 2D one: its first slice copied, %u levels (texture ID %d, serial %llu, %ux%ux%u, VkFormat %d; DM_VK_VOL2D=0: unbound)", nc, id, (unsigned long long)im->serial, x->w, x->h, x->d, x->vfmt); pthread_mutex_unlock(&g_volmu); return; }
    static int noted; if (!noted++) VLOG("3D texture read as a 2D array: copied into a 2D-array image of its %u slices at its first use in a frame and after GPU writes (first: texture ID %d, serial %llu, %ux%ux%u, VkFormat %d; DM_VK_VOL2D=0: unbound)",
                                         x->d, id, (unsigned long long)im->serial, x->w, x->h, x->d, x->vfmt);
    pthread_mutex_unlock(&g_volmu);
}
// The 2D-array view of texture ID id's copy (after vka_vol2d_refresh in this frame); VK_NULL_HANDLE = none
VkImageView vka_vol2d_view(int id, uint8_t dim) {
    int flat = flat_dim(dim); if ((!vol_dim(dim) && !flat) || !vol_on()) return VK_NULL_HANDLE;
    treg_ent e; vka_img *im = vol_src(id, VK_NULL_HANDLE, &e);
    if (!im) return VK_NULL_HANDLE;
    pthread_mutex_lock(&g_volmu);
    if (flat) flat_want(id);   // (from its next draw on)
    vol_t *x = vol_find(im, flat); VkImageView v = VK_NULL_HANDLE;
    if (x && x->copied) { x->last = vka_frame(); v = x->v; }
    pthread_mutex_unlock(&g_volmu);
    if (v) { pthread_mutex_lock(&g_tmu); im->last_frame = g_rec_frame; im->last_fence = g_rec_fence; pthread_mutex_unlock(&g_tmu); }   // (in use: the cache keeps the 3D image)
    return v;
}
VkSampler vka_samp_id_rec(int id) {
    if (id <= 0 || id >= 4096 * 4 || !g_sver || !g_tex_memo) return vka_samp_id(id);
    uint32_t ver = atomic_load_explicit(&g_sver[id], memory_order_relaxed);
    typeof(g_sm[0]) *m = &g_sm[id & (V.replay_hot ? 2047 : 511)];
    if (m->id == id && m->ver == ver && m->s) return m->s;
    VkSampler sp = vka_samp_id(id);
    m->id = id; m->ver = ver; m->s = sp;
    return sp;
}
// The format of the same texel size and channel layout in numeric class cls (0 float / unorm, 1 uint, 2 sint) for a view that reads a texture as another class, else UNDEFINED
static VkFormat class_twin(VkFormat v, int cls) {
    static const struct { VkFormat f[3]; } t[] = {
        {{VK_FORMAT_R8_UNORM, VK_FORMAT_R8_UINT, VK_FORMAT_R8_SINT}}, {{VK_FORMAT_R8G8_UNORM, VK_FORMAT_R8G8_UINT, VK_FORMAT_R8G8_SINT}},
        {{VK_FORMAT_R8G8B8A8_UNORM, VK_FORMAT_R8G8B8A8_UINT, VK_FORMAT_R8G8B8A8_SINT}},
        {{VK_FORMAT_R16_SFLOAT, VK_FORMAT_R16_UINT, VK_FORMAT_R16_SINT}}, {{VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16_UINT, VK_FORMAT_R16G16_SINT}},
        {{VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16B16A16_UINT, VK_FORMAT_R16G16B16A16_SINT}},
        {{VK_FORMAT_R32_SFLOAT, VK_FORMAT_R32_UINT, VK_FORMAT_R32_SINT}}, {{VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32_UINT, VK_FORMAT_R32G32_SINT}},
        {{VK_FORMAT_R32G32B32A32_SFLOAT, VK_FORMAT_R32G32B32A32_UINT, VK_FORMAT_R32G32B32A32_SINT}},
    };
    for (size_t i = 0; i < sizeof t / sizeof *t; i++) for (int c = 0; c < 3; c++) if (t[i].f[c] == v) return t[i].f[cls];
    if (v == VK_FORMAT_R16_UNORM || v == VK_FORMAT_R16_SNORM) return cls == 1 ? VK_FORMAT_R16_UINT : cls == 2 ? VK_FORMAT_R16_SINT : VK_FORMAT_UNDEFINED;
    if (v == VK_FORMAT_R16G16_UNORM || v == VK_FORMAT_R16G16_SNORM) return cls == 1 ? VK_FORMAT_R16G16_UINT : cls == 2 ? VK_FORMAT_R16G16_SINT : VK_FORMAT_UNDEFINED;
    return VK_FORMAT_UNDEFINED;
}
// The Vulkan format texture ID id is viewed in (its texture view's, else its own), UNDEFINED for none. Not its image's: textures of one memory and shape share an image made in
// the first one's format, so an image's own format can be another texture's (Ocarina of Time's RGB9E5 upscaler input lives in a B10G11R11 image; vka_draw.c NDSR)
VkFormat vka_tex_id_vkfmt(int id) {
    pthread_mutex_lock(&g_tmu);
    VkFormat r = VK_FORMAT_UNDEFINED;
    if (id > 0 && id < g_ntreg && g_treg[id].t.serial) {
        const treg_ent *e = &g_treg[id]; vka_fmt f;
        if (vka_fmt_of(e->has_v && e->v.set_format ? e->v.format : e->t.d.format, &f)) r = f.vk;
    }
    pthread_mutex_unlock(&g_tmu);
    return r;
}
// The numeric class of the format texture ID id is viewed in (its texture view's, else its own): 1 uint, 2 sint, 0 float / normalized / depth / none. A compute shader's float
// storage image bound to an integer one is retyped (vka_draw.c img_masks, vka_shader_img_module) instead of reading it through a float view of the same size (class_twin)
int vka_tex_id_class(int id) {
    pthread_mutex_lock(&g_tmu);
    int r = 0;
    if (id > 0 && id < g_ntreg && g_treg[id].t.serial) {
        const treg_ent *e = &g_treg[id]; vka_fmt f;
        if (vka_fmt_of(e->has_v && e->v.set_format ? e->v.format : e->t.d.format, &f)) r = f.kind == 1 ? 1 : f.kind == 2 ? 2 : 0;
    }
    pthread_mutex_unlock(&g_tmu);
    return r;
}
// vka_tex_id_class for the recording thread: a memo by ID, valid while the ID was not registered again (its version: the class is its registration's format); the draws ask it for each texture they bind (vka_draw.c tex_masks, img_retype)
int vka_tex_id_class_rec(int id) {
    static struct { int id; uint32_t ver; int cls; } m[8192];
    if (id <= 0 || id >= (1 << 20) || !g_tver) return vka_tex_id_class(id);
    uint32_t ver = atomic_load_explicit(&g_tver[id], memory_order_relaxed);
    typeof(m[0]) *e = &m[(unsigned)id & (V.replay_hot ? 8191 : 2047)];
    if (e->id == id && e->ver == ver) return e->cls;
    int c = vka_tex_id_class(id);
    e->id = id; e->ver = ver; e->cls = c;
    return c;
}
// The replay's own storage view of texture ID id's image as R32_UINT, its texels' 32-bit words (a 4-byte colour format without storage use of its own: B10G11R11 on
// Qualcomm's driver), for a host pass that packs the texels itself (vka_draw.c ndsr_fsr). The image's format list learns R32_UINT (remade once, as for a game's own R32_UINT
// view); the bindless table is not written. VK_NULL_HANDLE when the format is not of 4-byte texels or the view cannot be made
VkImageView vka_tex_id_view_bits(int id, VkCommandBuffer cb, VkImageLayout *layout) {
    if (layout) *layout = VK_IMAGE_LAYOUT_GENERAL;
    return id_view(id, cb, 1, 1, NULL, VK_FORMAT_R32_UINT, NULL);   // (dim 1: 2D)
}
static VkImageView id_view(int id, VkCommandBuffer cb, uint8_t dim, int storage, vka_img **imo, VkFormat force, vksm_stamp *stamp) {
    int writes = wbf_view_writes(storage); storage &= VKA_VIEW_STORAGE;   // (VKA_VIEW_RO: a shader image the shader only reads)
    pthread_mutex_lock(&g_tmu);
    if (id <= 0 || id >= g_ntreg || !g_treg[id].t.serial) { pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; }
    treg_ent e = g_treg[id], e0 = e;   // (e0: the registration as it is, for the slot's own view)
    if (stamp) *stamp = vksm_stamp_of(g_map_epochs, e.t.serial);
    if (storage && VKA_ENV("DM_VK_IMG_UPGRADE", 1)) e.t.d.flags |= NVN_TEXTURE_FLAGS_IMAGE;   // bound to an image slot: image intent (img_storage_upgrade)
    pthread_mutex_unlock(&g_tmu);
    nvn_pool_use(1); g_first_sampled = !storage; vka_img *im = treg_dead(id, &e) ? NULL : vka_tex_get(&e.t, cb); g_first_sampled = 0; nvn_pool_use(0);
    if (!im) return VK_NULL_HANDLE;
    pthread_mutex_lock(&g_tmu); im->holds++; pthread_mutex_unlock(&g_tmu);
    int vt = dim_view_type(dim);
    if (vt < 0) { pthread_mutex_lock(&g_tmu); im_unhold_locked(im); pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; }
    if (((dim & DMSH_VK_DIM_MS) != 0) != (im->samples > 1)) { pthread_mutex_lock(&g_tmu); im_unhold_locked(im); pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; }
    // The sampled type must be the view format's class (float / sint / uint): another class is undefined in Vulkan. The view's, not the image's: a texture view may name
    // another format of the same texel size (Ocarina of Time binds RGBA8, R11G11B10 and RGB9E5 targets as r32ui shader images). Judged by the image's format, an RGBA8
    // target's r32ui binding was given an RGBA8_UINT view (no atomics, not the shader's declared format) and an RGB9E5 one nothing
    vka_fmt vf = view_fmt(&e, im);
    int want = dim & DMSH_VK_DIM_SINT ? 2 : dim & DMSH_VK_DIM_UINT ? 1 : 0, have = vf.kind == 1 ? 1 : vf.kind == 2 ? 2 : 0;
    VkFormat ovr = VK_FORMAT_UNDEFINED;
    if (force) {   // (vka_tex_id_view_bits: a colour format of 4-byte texels)
        if (vf.bw != 1 || vf.bh != 1 || vf.bpb != 4 || im->aspect != VK_IMAGE_ASPECT_COLOR_BIT) { pthread_mutex_lock(&g_tmu); im_unhold_locked(im); pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; }
        ovr = force;
    } else if (want != have && !(vf.kind >= 3 && want == 0)) {
        // Another class (a compute pass reading a UINT texture as float, or the reverse: Ocarina of Time's UI pass, R16G16_UINT): a view in the same-size format of the shader's
        // class when the image's format list takes it (learned on first use: vka_view, then the next images of this format and size are made with it). Not the bits' own class
        // otherwise: that reads as unbound
        ovr = class_twin(vf.vk, want);
        if (!ovr || vf.kind > 2) { pthread_mutex_lock(&g_tmu); im_unhold_locked(im); pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; }
    }
    VkFormat need = storage ? img_view_learn_fmt(ovr ? ovr : vf.vk, im) : VK_FORMAT_UNDEFINED;   // (a storage view in a format the image's list lacks: learned, the image remade below)
    if (storage && im->m.z) { pthread_mutex_lock(&g_tmu); int owned = img_own(im, cb); pthread_mutex_unlock(&g_tmu); if (owned == 2) rewrite_pool_slots_now(im); }   // (a shader image: memory of its own before the draw writes it; vka_tex_id_storage_pending ended the pass)
    if (!storage && im->m.size >= big_min()) { pthread_mutex_lock(&g_tmu); im->nsamp++; pthread_mutex_unlock(&g_tmu); }   // (DM_VK_BIGIMG_MB: bound for sampling)
    if (storage && (!(im->usage & VK_IMAGE_USAGE_STORAGE_BIT) || need)) { pthread_mutex_lock(&g_tmu); int ok = img_storage_upgrade(im, cb, need); pthread_mutex_unlock(&g_tmu); if (!ok && !(im->usage & VK_IMAGE_USAGE_STORAGE_BIT)) { pthread_mutex_lock(&g_tmu); im_unhold_locked(im); pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; } if (ok == 2) rewrite_pool_slots_now(im); }
    // Bound as a shader image the shader writes (the binding's DMSH_VK_BF_RW, or a host pass's output): the GPU writes it (nvn_mtl.m mtl_tex_gpu_owned: ShaderWrite usage), so
    // its storage is no longer its content. Without this a CPU write near a tracked image's pages re-uploaded stale storage over what a compute pass wrote (DKB's 1x1 R16F
    // texture, re-uploaded in the level). A shader image only read is not a write (vka_wbfollow.h wbf_view_writes: Mario Tennis Fever's glyph cache)
    if (writes && !im->is_video) vka_img_written(im);
    if (!storage && !(im->usage & VK_IMAGE_USAGE_SAMPLED_BIT)) { pthread_mutex_lock(&g_tmu); im_unhold_locked(im); pthread_mutex_unlock(&g_tmu); return VK_NULL_HANDLE; }
    if (imo) *imo = im;
    // Strict (unbound rather than the image's own format) for a class reinterpretation, and for a shader image in another format than the image's: the shader declares
    // its image format, and the image's own bits in another one are not what it reads or writes
    VkImageView vw; t_view_strict = ovr != VK_FORMAT_UNDEFINED || (storage && vf.vk != im->f.vk); vw = view_of(&e, im, vt, storage, ovr); t_view_strict = 0;
    // The pool table's slot: the texture's own view ("What each slot of the pool tables holds"), written only when it changes
    VkImageView sv = VK_NULL_HANDLE; int bind_view = VKA_ENV("DM_VK_POOL_SLOT_BIND", 0) != 0;
    if (g_set && vw && !force && id > 0 && id < (int)(e0.img ? g_nimg_slots : g_ntex_slots)) sv = bind_view ? vw : treg_dead(id, &e0) ? VK_NULL_HANDLE : view_of(&e0, im, -1, 0, VK_FORMAT_UNDEFINED);
    pthread_mutex_lock(&g_tmu);
    int put = sv && slot_put_locked(e0.img ? 2 : 0, id, sv, im->serial, e0.revision, 1);
    if (bind_view && sv) g_slot_bindw++;
    if (put) {
        VkDescriptorImageInfo di = {VK_NULL_HANDLE, sv, VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet wr = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_set, .dstBinding = e0.img ? 2 : 0, .dstArrayElement = (uint32_t)id, .descriptorCount = 1,
                                   .descriptorType = e0.img ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &di};
        vk.vkUpdateDescriptorSets(V.dev, 1, &wr, 0, NULL);
    }
    im_unhold_locked(im);
    pthread_mutex_unlock(&g_tmu);
    return vw;
}
vka_img *vka_tex_id_img(int id, VkCommandBuffer cb) {   // the image of texture ID id (DM_VK_NANSCAN), NULL = none
    pthread_mutex_lock(&g_tmu);
    if (id <= 0 || id >= g_ntreg || !g_treg[id].t.serial) { pthread_mutex_unlock(&g_tmu); return NULL; }
    treg_ent e = g_treg[id];
    pthread_mutex_unlock(&g_tmu);
    nvn_pool_use(1); vka_img *im = treg_dead(id, &e) ? NULL : vka_tex_get(&e.t, cb); nvn_pool_use(0);
    return im;
}
// DM_VK_NANSCAN_DUMP: level 0 of texture ID id as its storage holds it now (deswizzled), written to DM_TEMP as nan-now-<serial>.blk
void vka_tex_id_dump(int id) {
    pthread_mutex_lock(&g_tmu);
    if (id <= 0 || id >= g_ntreg || !g_treg[id].t.serial) { pthread_mutex_unlock(&g_tmu); return; }
    treg_ent e = g_treg[id];
    pthread_mutex_unlock(&g_tmu);
    vka_fmt f; if (!e.t.mem || !vka_fmt_of(e.t.d.format, &f)) return;
    uint32_t bx = (e.t.d.width + f.bw - 1) / f.bw, by = (e.t.d.height + f.bh - 1) / f.bh; size_t pitch = (size_t)bx * f.bpb, n = pitch * by;
    uint8_t *buf = malloc(n); if (!buf) return;
    nvn_pool_use(1); int bad = treg_dead(id, &e) || (e.t.pool && !nvn_pool_live(e.t.pool, NULL, NULL)) || nvn_deswizzle(&e.t.d, 0, 0, e.t.mem, buf, pitch); nvn_pool_use(0);   // (a finalized pool's storage is not read)
    if (!bad) {
        char fn[512]; snprintf(fn, sizeof fn, "%s/nan-now-%llu.blk", getenv("DM_TEMP") ? getenv("DM_TEMP") : "/data/local/tmp", (unsigned long long)e.t.serial);
        FILE *fo = fopen(fn, "wb"); if (fo) { fwrite(buf, 1, n, fo); fclose(fo); VLOG("NaN scan: texture ID %d serial %llu storage %p (pool flags %#x, layout %d): level 0 as it is now written to %s", id, (unsigned long long)e.t.serial, (void *)e.t.mem, pool_flags(e.t.pool), e.t.has_layout, fn); }
    }
    free(buf);
}
// DM_VK_NANSCAN: texture ID id's storage now against its last upload: changed with the tracker's knowledge (re-uploaded at the next submission) or without it (a missed write)
void vka_tex_id_check(int id) {
    nvn_pool_use(1); pthread_mutex_lock(&g_tmu);
    if (id <= 0 || id >= g_ntreg || !g_treg[id].t.serial) { pthread_mutex_unlock(&g_tmu); nvn_pool_use(0); return; }
    smap_ent *e = map_get(g_treg[id].t.serial); vka_img *im = e ? e->im : NULL;
    if (im && im->track && !im->gpu_owned && im->mem && im->hash && !img_pool_dead(im)) {
        uint64_t h = mem_hash(im->mem, im->L.size); int dirty = nvn_dirty_since_span(im->span, im->mem, im->L.size, im->stamp);
        static _Atomic int n; if (h != im->hash && atomic_fetch_add(&n, 1) < 32) { char why[600]; nvn_dirty_debug(im->span, im->mem, im->L.size, im->stamp, why, sizeof why);
            {   // the mapping's protection as the kernel has it (diagnostic)
                FILE *f = fopen("/proc/self/maps", "re"); char ln[512]; uintptr_t a = (uintptr_t)im->mem;
                while (f && fgets(ln, sizeof ln, f)) { unsigned long lo, hi; if (sscanf(ln, "%lx-%lx", &lo, &hi) == 2 && a >= lo && a < hi) { size_t k = strlen(why); ln[strcspn(ln, "\n")] = 0; snprintf(why + k, sizeof why - k, "; maps: %s", ln); break; } }
                if (f) fclose(f);
            }
            VLOG("NaN scan: texture ID %d serial %llu storage %p+%#llx changed since its upload; the dirty tracker %s: %s", id, (unsigned long long)im->serial, (const void *)im->mem, (unsigned long long)im->L.size, dirty ? "knows (re-upload pending)" : "MISSED it", why); }
    }
    pthread_mutex_unlock(&g_tmu); nvn_pool_use(0);
}
// What texture ID id is, for a report: its texture, the registration's view and the image (or why there is none)
uint64_t vka_tex_id_serial(int id, uint32_t *w, uint32_t *h) {   // texture ID id's registration serial (never reused) and size; 0 = not registered
    uint64_t s = 0;
    pthread_mutex_lock(&g_tmu);
    if (id > 0 && id < g_ntreg && g_treg[id].t.serial) { s = g_treg[id].t.serial; *w = (uint32_t)g_treg[id].t.d.width; *h = (uint32_t)g_treg[id].t.d.height; }
    pthread_mutex_unlock(&g_tmu);
    return s;
}
void vka_tex_id_desc(int id, char *b, size_t n) {
    pthread_mutex_lock(&g_tmu);
    if (id <= 0 || id >= g_ntreg || !g_treg[id].t.serial) { snprintf(b, n, "not registered"); pthread_mutex_unlock(&g_tmu); return; }
    treg_ent e = g_treg[id]; smap_ent *m = map_get(e.t.serial); vka_img *im = m ? m->im : NULL;
    pthread_mutex_unlock(&g_tmu);
    const view_t *v = e.has_v ? &e.v : NULL;
    snprintf(b, n, "serial %llu target %d format %#x %ux%ux%u levels %u flags %#x%s; view target %d layers %u+%u format %#x; image %s %ux%ux%u layers %u usage %#x",
             (unsigned long long)e.t.serial, e.t.d.target, e.t.d.format, e.t.d.width, e.t.d.height, e.t.d.depth, e.t.d.levels, e.t.d.flags, e.img ? " (image slot)" : "",
             v && v->set_target ? v->target : -1, v && v->set_layers ? v->min_layer : 0, v && v->set_layers ? v->nlayers : 0, v && v->set_format ? v->format : 0,
             im ? "made" : m ? "refused" : "not made", im ? im->w : 0, im ? im->h : 0, im ? im->depth : 0, im ? im->layers : 0, im ? im->usage : 0);
}
// DM_VK_TEX_PEEK (vka_draw.c): a texture ID and what it stands for, with the guest storage and the image, to tell which textures share an image
void vka_tex_id_peek(int id, char *b, size_t n) {
    pthread_mutex_lock(&g_tmu);
    if (id <= 0 || id >= g_ntreg || !g_treg[id].t.serial) { snprintf(b, n, "not registered"); pthread_mutex_unlock(&g_tmu); return; }
    treg_ent e = g_treg[id]; smap_ent *m = map_get(e.t.serial); vka_img *im = m ? m->im : NULL;
    uint64_t ims = im ? im->serial : 0; const void *imm = im ? im->mem : NULL; uint32_t iw = im ? im->w : 0, ih = im ? im->h : 0, il = im ? im->layers : 0, iv = im ? im->levels : 0; int fv = im ? (int)im->f.vk : 0;
    pthread_mutex_unlock(&g_tmu);
    const view_t *v = e.has_v ? &e.v : NULL;
    snprintf(b, n, "serial %llu target %d format %#x %ux%ux%u levels %u mem %p; view target %d levels %u+%u layers %u+%u; image %s serial %llu mem %p %ux%u layers %u levels %u vk %d",
             (unsigned long long)e.t.serial, e.t.d.target, e.t.d.format, e.t.d.width, e.t.d.height, e.t.d.depth, e.t.d.levels, (void *)e.t.mem,
             v && v->set_target ? v->target : -1, v && v->set_levels ? v->base_level : 0, v && v->set_levels ? v->nlevels : 0, v && v->set_layers ? v->min_layer : 0, v && v->set_layers ? v->nlayers : 0,
             im ? "made" : m ? "refused" : "not made", (unsigned long long)ims, imm, iw, ih, il, iv, fv);
}
int vka_tex_id_target(int id) {
    pthread_mutex_lock(&g_tmu);
    int t = id > 0 && id < g_ntreg && g_treg[id].t.serial ? (g_treg[id].has_v && g_treg[id].v.set_target ? g_treg[id].v.target : g_treg[id].t.d.target) : -1;
    pthread_mutex_unlock(&g_tmu);
    return t;
}
// 1 when texture ID id's image (or registration) can form a Vulkan cube / cube-array view (square, 6+ layers a multiple of 6, 1 sample, view layers >= 6); 0 otherwise
int vka_tex_id_can_cube(int id) {
    pthread_mutex_lock(&g_tmu);
    int ok = 1;
    if (id > 0 && id < g_ntreg && g_treg[id].t.serial) {
        const treg_ent *e = &g_treg[id]; smap_ent *m = map_get(e->t.serial); const vka_img *im = m ? m->im : NULL;
        uint32_t w = im ? im->w : e->t.d.width, h = im ? im->h : e->t.d.height;
        uint32_t layers = im ? im->layers : (e->t.d.target == NVN_TEXTURE_TARGET_CUBEMAP ? 6 : e->t.d.target == NVN_TEXTURE_TARGET_CUBEMAP_ARRAY || e->t.d.target == NVN_TEXTURE_TARGET_2D_ARRAY ? e->t.d.depth : 1);
        uint32_t samples = im ? im->samples : e->t.d.samples;
        const view_t *v = e->has_v ? &e->v : NULL;
        int target = v && v->set_target ? v->target : e->t.d.target;
        uint32_t a0, na;
        vka_tex_view_layers(layers, target, v && v->set_layers, v ? v->min_layer : 0, v ? v->nlayers : 0, &a0, &na);
        if (im && im->d.target == NVN_TEXTURE_TARGET_3D) na = 1;
        ok = w == h && layers >= 6 && !(layers % 6) && samples <= 1 && na >= 6;
    }
    pthread_mutex_unlock(&g_tmu);
    return ok;
}
// A buffer texture (NVN_TEXTURE_TARGET_BUFFER, as the texture or its view names it) of texture ID id: its storage's guest address, its element count and its NVN format (the
// view's when it sets one). 0 = not a live buffer texture (vka_tbuf.c, which binds them: images are not made of them, img_create_)
int vka_tex_id_buffer(int id, uint64_t *addr, uint32_t *elems, int *format) {
    pthread_mutex_lock(&g_tmu);
    int r = 0;
    if (id > 0 && id < g_ntreg && g_treg[id].t.serial) {
        const treg_ent *e = &g_treg[id];
        int target = e->has_v && e->v.set_target ? e->v.target : e->t.d.target;
        if (target == NVN_TEXTURE_TARGET_BUFFER && e->t.mem && !treg_dead(id, e)) {
            *addr = (uint64_t)(uintptr_t)e->t.mem; *elems = e->t.d.width; *format = e->has_v && e->v.set_format ? e->v.format : e->t.d.format; r = 1;
        }
    }
    pthread_mutex_unlock(&g_tmu);
    return r;
}
int vka_tex_id_storage_pending(int id) {
    pthread_mutex_lock(&g_tmu);
    smap_ent *e = id > 0 && id < g_ntreg && g_treg[id].t.serial ? map_get(g_treg[id].t.serial) : NULL;
    int r = e && e->im && ((!(e->im->usage & VK_IMAGE_USAGE_STORAGE_BIT) && storage_able(e->im, VK_FORMAT_UNDEFINED) && !e->im->holds) || e->im->m.z);   // (a zero-shared image gets memory of its own: outside the pass too)
    pthread_mutex_unlock(&g_tmu);
    return r;
}
int vka_tex_id_pending(int id) {
    pthread_mutex_lock(&g_tmu);
    int r = id > 0 && id < g_ntreg && g_treg[id].t.serial && (g_treg[id].t.d.target != NVN_TEXTURE_TARGET_BUFFER || !VKA_ENV("DM_VK_TBUF", 1)) && !map_get(g_treg[id].t.serial);   // (a buffer texture never gets an image here: vka_tbuf.c)
    pthread_mutex_unlock(&g_tmu);
    return r;
}
VkSampler vka_samp_id(int id) {
    pthread_mutex_lock(&g_tmu);
    VkSampler s = VK_NULL_HANDLE;
    if (id > 0 && id < g_nsreg) {
        if (id >= g_nsres) { int n = g_nsreg; g_sres = realloc(g_sres, (size_t)n * sizeof *g_sres); memset(g_sres + g_nsres, 0, (size_t)(n - g_nsres) * sizeof *g_sres); g_nsres = n; }
        if (!(s = g_sres[id])) s = g_sres[id] = sampler_of(&g_sreg[id]);
    }
    pthread_mutex_unlock(&g_tmu);
    return s;
}
VkSampler vka_samp_default(void) {
    static VkSampler s;
    if (!s) { VkSamplerCreateInfo ci = {VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO, .addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE,
                                         .addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE, .maxLod = 0.25f};
              vk.vkCreateSampler(V.dev, &ci, NULL, &s); }
    return s;
}

// A slot that names an image and gets another one whose first content is not on the GPU yet (DM_VK_POOL_SWAP_LATE, live, default 1; 0 = written at once; ported from
// Asterwake, see "Zombie images"). Every part handed to the GPU reads the pool set when it runs, not when it was recorded, so a part recorded before the one that holds the
// new image's first content samples the new image before that content (Ocarina of Time moves its baked-lighting atlases to new storage and registers them again under the
// same texture IDs every 14-18 frames; Asterwake saw single frames of neon or missing ice on Zora's Domain's pillar in about 1 session in 3). On NVN the registration is safe
// at once, because the new texture's storage holds its texels already. So the prepare leaves such a slot on the image it names (kept alive as a zombie when let go) and marks
// the ID dirty again at every prepare until the parts before the new image's first content are done, then writes it. Nothing waits; after LATE_FRAMES frames it is written
// anyway. Only a texture the game moved: the slot's image has the new one's shape and format and its pool is live; an ID given to another texture gets its new image at once.
// The old image is looked for in the serial map, among the zombies, and (DM_VK_POOL_SWAP_LATE_LIVE, live, default 1) among the live pool-named images: a re-registration lets
// the old serial's map entry go at once while the image lives on for two or three more registrations, and not found there the slot took the new image at once.
// 0 = write the slot now, 1 = put off (the caller marks the ID dirty again), 2 = put off earlier in this same prepare. Caller holds g_tmu. 64 IDs at a time, more are written at once
static struct { int id; uint64_t old, ser, frame, prep; } g_late[64]; static int g_nlate; static uint64_t g_late_n, g_late_gaveup, g_prep_n, g_late_other;
static int slot_late_locked(int id, uint64_t serial) {
    int k = 0; while (k < g_nlate && g_late[k].id != id) k++;
    if (k < g_nlate && g_late[k].prep == g_prep_n) return 2;
    uint64_t old = vkps_serial(&g_sv[0], (uint32_t)id), done = vka_done(), fr = vka_frame();
    smap_ent *se = map_get(serial); vka_img *im = se ? se->im : NULL;
    int late = im && vkps_late(old, serial, im->first_fence, done), on = VKA_ENV("DM_VK_POOL_SWAP_LATE", 1) != 0;
    if (k < g_nlate) {   // put off at an earlier prepare
        if (g_late[k].ser != serial) { g_late[k].ser = serial; g_late[k].frame = fr; }   // (registered again meanwhile: the wait is for this image's content now)
        if (late && on && fr < g_late[k].frame + LATE_FRAMES) { g_late[k].prep = g_prep_n; return 1; }
        if (late) g_late_gaveup++;
        g_late[k] = g_late[--g_nlate];
        return 0;
    }
    if (!late || !on) return 0;
    vka_img *o = NULL; smap_ent *os = map_get(old); if (os) o = os->im;
    for (int z = 0; !o && z < g_nzomb; z++) if (g_zomb[z].im->serial == old) o = g_zomb[z].im;
    int live_scan = VKA_ENV("DM_VK_POOL_SWAP_LATE_LIVE", 1);
    for (int i = 0; !o && live_scan && i < g_nlive; i++) if (g_live[i]->serial == old && g_live[i]->pool_named && !g_live[i]->par) o = g_live[i];
    int moved = o && o->d.format == im->d.format && o->d.target == im->d.target && o->d.width == im->d.width && o->d.height == im->d.height &&
                o->d.depth == im->d.depth && o->d.levels == im->d.levels && !img_pool_dead(o);
    if (!moved) {
        uint64_t n = ++g_late_other;
        if (n <= 8 || !(n & (n - 1))) VLOG("pool slot %d: a new image (serial %llu, %ux%u format %#x) replaces serial %llu (%s): written at once, the ID went to another texture (%llu so far)",
                                           id, (unsigned long long)serial, im->w, im->h, im->d.format, (unsigned long long)old,
                                           !o ? "not found" : img_pool_dead(o) ? "its pool was finalized" : "another shape or format", (unsigned long long)n);
        return 0;
    }
    if (g_nlate >= 64) return 0;
    g_late[g_nlate].id = id; g_late[g_nlate].old = old; g_late[g_nlate].ser = serial; g_late[g_nlate].frame = fr; g_late[g_nlate++].prep = g_prep_n;
    uint64_t n = ++g_late_n;
    if (n <= 4 || !(n & (n - 1))) VLOG("pool slot %d: a new image (serial %llu, %ux%u format %#x) replaces the one it names (serial %llu) while fences %llu to %llu are not done: written once they are, "
                                       "so no part on the GPU samples it before its first content (%llu so far, %llu written after %d frames without that; %llu images kept past their release; DM_VK_POOL_SWAP_LATE=0 writes at once)",
                                       id, (unsigned long long)serial, im->w, im->h, im->d.format, (unsigned long long)old, (unsigned long long)(done + 1), (unsigned long long)(im->first_fence - 1),
                                       (unsigned long long)n, (unsigned long long)g_late_gaveup, LATE_FRAMES, (unsigned long long)g_zomb_n);
    return 1;
}
// The images kept past their release (zomb_keep_locked) whose frames are over and whose slot no put-off write waits on: destroyed once the parts recorded so far are done
//
// A slot may still name such an image then (2.0.765): the "null view" this file speaks of is VK_NULL_HANDLE (g_null_view is never made), and flush_texture_slots writes no slot
// without a view, so neither a finalized texture's ID nor an evicted image's was ever cleared: it named the old image until the game registered another one there. A shader that reads the ID went on reading memory given back to the kernel. Ocarina of Time in the Market (2.0.763, AYN Thor Max, 2026-12-24): the kernel
// logged GPU page faults (read, at one address in a hole between live buffers) frame after frame for up to a second, one of them 90 ms before a frame of white mist and a GPU
// hang of 340 ms. On NVN the descriptor still reads the texture's storage, so the image stays while a slot names it, up to DM_VK_POOL_SLOT_KEEP_MB (live, default 64, 32 with RAM saver) of them;
// past that the oldest that no shader read in the last 120 frames go (pfb_hit; every one of them past four times the limit), their slots given the null descriptor first (V.null_desc). 0: that at once; -1: gone without a look at the slots, as before
enum { ZOMB_EVERY = 4, ZOMB_READ = 120 };
static uint64_t g_zslot_n, g_zslot_null, g_zslot_free;
static int zomb_cmp(const void *a, const void *b) { uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b; return x < y ? -1 : x > y; }
static void zomb_slots_null_locked(uint64_t serial) {   // every slot that names the image gets the null descriptor (the image lives until the parts recorded so far are done)
    for (int b = 0; b < 3; b += 2) for (uint32_t id = 1; id < g_sv[b].n; id++) {
        if (g_sv[b].e[id].serial != serial) continue;
        VkDescriptorImageInfo ii = {VK_NULL_HANDLE, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_GENERAL};
        VkWriteDescriptorSet w = {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_set, .dstBinding = (uint32_t)b, .dstArrayElement = id, .descriptorCount = 1,
                                  .descriptorType = b ? VK_DESCRIPTOR_TYPE_STORAGE_IMAGE : VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, .pImageInfo = &ii};
        if (vkps_clear(&g_sv[b], id)) { vk.vkUpdateDescriptorSets(V.dev, 1, &w, 0, NULL); g_zslot_null++; if (!b && g_pfb_st) g_pfb_st[id] |= PFB_NULL; }
    }
}
static void zomb_poll_locked(void) {
    uint64_t fr = vka_frame(); int keep_mb = VKA_ENV("DM_VK_POOL_SLOT_KEEP_MB", VKA_ENV("DM_VK_RAM_SAVER", 0) ? 32 : 64), look = keep_mb >= 0 && g_set;
    static uint64_t last; if (look && fr < last + ZOMB_EVERY) return;   // (a look over the table every few frames; each image waits that much longer)
    last = fr;
    static uint64_t *ser; static uint8_t *hit; static int cap; int n = 0;
    if (look && g_nzomb > cap) {
        int c = cap ? cap : 256; while (c < g_nzomb) c *= 2;
        uint64_t *a = realloc(ser, (size_t)c * sizeof *a); if (a) ser = a;
        uint8_t *b = realloc(hit, (size_t)c); if (b) hit = b;
        if (!a || !b) return;   // (looked at again a few frames on)
        cap = c;
    }
    for (int i = 0; look && i < g_nzomb; i++) if (fr >= g_zomb[i].frame + ZOMB_FRAMES) ser[n++] = g_zomb[i].im->serial;
    if (n) { qsort(ser, (size_t)n, sizeof *ser, zomb_cmp); memset(hit, 0, (size_t)n); vkps_named(&g_sv[0], ser, n, hit, g_pfb_last && g_sv[0].n <= g_ntex_slots ? g_pfb_last : NULL, fr > ZOMB_READ ? (uint32_t)fr - ZOMB_READ : 1); vkps_named(&g_sv[2], ser, n, hit, NULL, 0); }
    uint64_t kept = 0, oldest = UINT64_MAX; int nk = 0, nread = 0;
    for (int i = 0; i < g_nzomb;) {
        vka_img *im = g_zomb[i].im; int held = fr < g_zomb[i].frame + ZOMB_FRAMES;
        for (int k = 0; k < g_nlate && !held; k++) held = g_late[k].old == im->serial;
        if (held) { i++; continue; }
        if (look) {
            int k = vkps_find(ser, n, im->serial);
            if (k >= 0 && hit[k]) {
                if (!g_zomb[i].named) g_zslot_n++;
                g_zomb[i].named = hit[k]; nread += hit[k] == 2;
                kept += im->bytes; nk++; if (g_zomb[i].frame < oldest) oldest = g_zomb[i].frame;
                i++; continue;
            }
            if (g_zomb[i].named) g_zslot_free++;   // (its slot went to another texture meanwhile)
        }
        uint64_t f = vka_fence_last() + 1; if (f < im->last_fence) f = im->last_fence;
        vka_after(f, img_destroy, im);
        g_zomb[i] = g_zomb[--g_nzomb];
    }
    while (look && nk && kept > (uint64_t)keep_mb << 20) {   // over the limit: the oldest one goes, its slots empty first
        int any = kept > (uint64_t)keep_mb << 22, o = -1;
        for (int i = 0; i < g_nzomb; i++) if ((g_zomb[i].named == 1 || (any && g_zomb[i].named)) && (o < 0 || g_zomb[i].frame < g_zomb[o].frame)) o = i;
        if (o < 0) break;
        vka_img *im = g_zomb[o].im; if (V.null_desc) zomb_slots_null_locked(im->serial);
        uint64_t f = vka_fence_last() + 1; if (f < im->last_fence) f = im->last_fence;
        kept -= im->bytes < kept ? im->bytes : kept; nk--; vka_after(f, img_destroy, im); g_zomb[o] = g_zomb[--g_nzomb];
    }
    static uint64_t said; static int first;
    if (look && ((g_zslot_n && !first) || fr >= said + 1800)) {
        said = fr; if (g_zslot_n) first = 1;
        if (g_zslot_n) VLOG("pool slots of let-go images up to frame %llu: %llu images were still named by a slot when they were to go (before 2.0.765 a shader could read their freed memory); %d kept now (%d read lately), %.1f of %d MiB, "
                            "the oldest %llu frames, %llu let go once their slot went to another texture, %llu slots emptied over the limit (DM_VK_POOL_SLOT_KEEP_MB)", (unsigned long long)fr,
                            (unsigned long long)g_zslot_n, nk, nread, kept / 1048576.0, keep_mb, (unsigned long long)(oldest == UINT64_MAX ? 0 : fr - oldest), (unsigned long long)g_zslot_free,
                            (unsigned long long)g_zslot_null);
    }
}

typedef struct { uint64_t serial; uint32_t revision; } pending_texture_slot;

// Preparing a later texture can release g_tmu. Validate each queued write
// under the lock when both the memo and the Vulkan descriptor are committed.
static void flush_texture_slots(VkWriteDescriptorSet *writes, const pending_texture_slot *pending, int count) {
    uint32_t n = 0;
    for (int i = 0; i < count; i++) {
        const VkWriteDescriptorSet *w = &writes[i];
        if (w->pImageInfo->imageView && slot_put_locked((int)w->dstBinding, (int)w->dstArrayElement,
                                                       w->pImageInfo->imageView, pending[i].serial, pending[i].revision, 2))
            writes[n++] = *w;
    }
    if (n) vk.vkUpdateDescriptorSets(V.dev, n, writes, 0, NULL);
}

// ---------- Texture audit (DM_VK_TEX_AUDIT, diagnostic) ----------
// The tracking trusts write faults: the CPU's write into a tracked texture's storage faults, the page is marked, and the next prepare uploads the image again. Nothing on Android
// checked that this holds: the "missed" count of the [nvn] packaged textures line was a stub that always said 0 (the Metal host's DM_NVN_DIRTYCHECK compares a full hash at each
// use the tracking calls clean). DM_VK_TEX_AUDIT=1 (live, default 0) compares, for the images drawn in about the last second whose content came from their storage, the sampled
// hash of the storage now (au_hash) with the one taken of what their last upload read (au_take). A storage that changed while the tracking says it was not written, or one that
// changed under an image uploaded once (ST_FILL, or a compressed texture filled from storage still empty), seen again AU_CONFIRM frames later with no upload between and no GPU
// write over it still to be taken in, is a change the image does not show (au_step). Each is logged in red (the first 32, then powers of two) with the texture's shape and how
// its content was taken; DM_VK_TEX_AUDIT=2 also uploads it again (and tracks it from then on where its pool is tracked), so the picture shows whether those changes are what is
// wrong. DM_VK_TEX_AUDIT_MB (live, default 32): the storage audited a frame, round robin over the live images. Opened 2026-12-14 for Ocarina of Time's ground (its note)
static uint64_t g_au_checked, g_au_bytes, g_au_ns, g_au_frames, g_au_miss[3], g_au_fixed, g_au_frame, g_au_log_frame; static int g_au_cur;
uint64_t mtl_pkg_miss(void) { return g_au_miss[0]; }   // the packaged textures line's "missed": tracked textures whose storage changed unseen, counted only with DM_VK_TEX_AUDIT on
static int au_gw_pending(const vka_img *im) {   // a GPU write over its storage that its last upload did not take in, still to be done or taken (caller holds g_tmu)
    uint64_t a = (uint64_t)(uintptr_t)im->mem, b = a + im->L.size;
    for (int i = 0; i < g_ngw; i++) if (g_gw[i].lo < b && a < g_gw[i].hi && g_gw[i].seq > im->gw_seen) return 1;
    return 0;
}
static void tex_audit(VkCommandBuffer cb, int *did_gpu) {   // once a frame, from the prepare (caller holds g_tmu and nvn_pool_use)
    int lvl = au_level(); uint64_t frame = vka_frame();
    if (lvl <= 0 || frame == g_au_frame || !g_nlive) return;
    g_au_frame = frame; g_au_frames++;
    static const char *const kind_name[3] = {"tracked", "uploaded once", "compressed, filled from its storage while empty"};
    uint64_t t0 = now_ns(), budget = (uint64_t)(VKA_ENVF("DM_VK_TEX_AUDIT_MB", 32.0) * 1048576.0), used = 0;
    for (int n = 0; n < g_nlive && used < budget; n++) {
        if (g_au_cur >= g_nlive) g_au_cur = 0;
        vka_img *im = g_live[g_au_cur++];
        if (!im->au_set || !im->from_mem || !im->mem || im->gpu_owned || im->vpool || im->vbind || im->par || im->is_video || im->m.z || im->wt || im->pdead || img_pool_dead(im)) continue;
        uint64_t drawn = im->last_frame > im->pfb_frame ? im->last_frame : im->pfb_frame;
        if (drawn + 30 < frame) continue;   // (drawn in about the last second: what is on the screen)
        if (im->track && im->span && nvn_dirty_since_span(im->span, im->mem, im->L.size, im->stamp)) continue;   // (written and seen: the prepare uploads it)
        if (dm_guest_unmapped((uintptr_t)im->mem, im->L.size)) continue;
        used += im->L.size; g_au_checked++;
        uint64_t h = au_hash(im->mem, im->L.size);
        int same = h == im->au_h;
        if (!au_step(&im->au_strike, &im->au_sframe, same, !same && au_gw_pending(im), frame)) continue;
        int kind = im->track ? 0 : im->mode == ST_FILL ? 1 : 2;
        g_au_miss[kind]++;
        uint64_t all = g_au_miss[0] + g_au_miss[1] + g_au_miss[2];
        if (all <= 32 || !(all & (all - 1)))
            VRED("texture audit: texture serial %llu %ux%ux%u layers %u levels %u format %#x flags %#x target %d (%s%s): its storage changed after its upload at frame %llu and its image "
                 "did not take it in (changed at frame %llu or before, still so at %llu; last drawn at %llu; storage %p+%#llx; tracking stamp %llu, write clock now %llu)%s (%llu so far)",
                 (unsigned long long)im->serial, im->w, im->h, im->depth, im->layers, im->levels, im->d.format, im->d.flags, im->d.target, kind_name[kind], im->soft ? ", without its finest level" : "",
                 (unsigned long long)im->au_frame, (unsigned long long)im->au_sframe, (unsigned long long)frame, (unsigned long long)drawn, (const void *)im->mem, (unsigned long long)im->L.size,
                 (unsigned long long)im->stamp, (unsigned long long)nvn_dirty_now(), lvl >= 2 ? "; uploaded again (DM_VK_TEX_AUDIT=2)" : "", (unsigned long long)all);
        if (lvl >= 2) {   // as the prepare's own re-uploads do (its first loop): the storage again, tracked from now on where its pool is
            tex_t t = {0}; t.serial = im->serial; t.d = im->d; t.L = im->L; t.mem = (uint8_t *)im->mem;
            nvn_tex_layout(&t.d, &t.L);
            if (!im->track && (im->span = nvn_dirty_span(t.mem, t.L.size))) im->track = 1;
            if (im->track) upload_tracked(im, &t, cb, 0); else upload_fill(im, &t, cb);
            g_au_fixed++; g_reup++; *did_gpu = 1;
        } else { im->au_h = h; im->au_strike = 0; }   // (counted once: the next change of the same storage is counted again)
    }
    g_au_bytes += used; g_au_ns += now_ns() - t0;
    if (frame >= g_au_log_frame + 1800) {
        g_au_log_frame = frame;
        VLOG("texture audit up to frame %llu: %llu checks of images drawn in the last second (%.0f MiB of their storage, a sixteenth of it read; %.2f ms a frame); storage changes their "
             "image did not take in: tracked %llu, uploaded once %llu, compressed filled while empty %llu; uploaded again %llu (DM_VK_TEX_AUDIT=2)",
             (unsigned long long)frame, (unsigned long long)g_au_checked, g_au_bytes / 1048576.0, g_au_frames ? g_au_ns / 1e6 / (double)g_au_frames : 0.0,
             (unsigned long long)g_au_miss[0], (unsigned long long)g_au_miss[1], (unsigned long long)g_au_miss[2], (unsigned long long)g_au_fixed);
    }
}

// The prepare's walks over every live image (some 4,000 in Mario Kart World, at each of a frame's 4 submissions) read a few words of each, spread over a structure far larger
// than a cache line: the lines an image of ten places on needs are asked for now, so the walk seldom waits for memory (2026-12-22)
static inline void img_ahead(const vka_img *im) {
    __builtin_prefetch(&im->mem); __builtin_prefetch(&im->L.size); __builtin_prefetch(&im->gpu_owned); __builtin_prefetch(&im->track); __builtin_prefetch(&im->wbf_waiting);
    __builtin_prefetch(&im->from_mem); __builtin_prefetch(&im->vtrack); __builtin_prefetch(&im->pool); __builtin_prefetch(&im->vep);
}
// Where vka_tex_prepare's time goes (2.0.726; the replay thread's alone): locks, the pool reads' textures, the prune, re-uploads, GPU writes landed, the scan of written pages.
// In heavy scenes it is time the GPU stands idle (a submission's first draws come after it): 6-10 ms a frame while an area streams, 1-2 otherwise (Ocarina of Time, 2.0.725)
enum { TPN = 9 };
static uint64_t g_tpt[TPN], g_tpt_at, g_scan_full, g_scan_part;
#define TPT(k) do { uint64_t t_ = now_ns(); g_tpt[k] += t_ - g_tpt_at; g_tpt_at = t_; } while (0)
static int tex_prepare_(VkCommandBuffer cb);
int vka_tex_prepare(VkCommandBuffer cb) { g_tpt_at = now_ns(); int r = tex_prepare_(cb); TPT(8); return r; }
void vka_tex_prepare_report(uint64_t f, double nf) {
    static uint64_t p[TPN], sf, sp; double m[TPN], s = 0;
    for (int i = 0; i < TPN; i++) { m[i] = (double)(g_tpt[i] - p[i]) / 1e6 / nf; p[i] = g_tpt[i]; s += m[i]; }
    if (s >= 0.5) VLOG("texture prepare up to frame %llu, a frame: %.1f ms = locks %.1f + textures read through the pool %.1f + prune %.1f + re-uploads %.1f + GPU writes landed %.1f + written pages looked for %.1f and uploaded %.1f + slots %.1f + preload %.1f; every live texture looked at %.1f times, "
                       "those over what changed %.1f",
                       (unsigned long long)f, s, m[0], m[1], m[2], m[3], m[4], m[5], m[6], m[7], m[8], (double)(g_scan_full - sf) / nf, (double)(g_scan_part - sp) / nf);
    sf = g_scan_full; sp = g_scan_part;
}
static int tex_prepare_(VkCommandBuffer cb) {
    int did_gpu = 0;
    bindless_init();
    nvn_pool_use(1);   // the re-uploads below read guest storage: no pool is finalized (and unmapped) under them. Taken before g_tmu, as write_tex does
    pthread_mutex_lock(&g_tmu);
    TPT(0);
    pfb_consume_locked();   // the texture IDs read through the pool in submissions done: their images stamped used, null slots written again with their images ("Texture pool reads")
    TPT(1);
    vka_tex_prune_locked();   // (the limit measured again every 60 frames; nothing to do under it)
    TPT(2);
    int n_up = 0;
    for (int i = 0; i < g_nredo; i++) {   // CPU writes to textures that already have an image (WriteTexels): from now on they follow their storage
        smap_ent *e = map_get(g_redo[i]); vka_img *im = e ? e->im : NULL;
        if (!im || !im->cpu_dirty) continue;
        im->cpu_dirty = 0;
        if ((im->gpu_owned && !im->mixed) || img_pool_dead(im)) continue;
        tex_t t = {0}; t.serial = im->serial; t.d = im->d; t.L = im->L; t.mem = (uint8_t *)im->mem;
        nvn_tex_layout(&t.d, &t.L);
        if (im->vtrack) { sparse_refresh(im, cb); g_reup++; n_up++; continue; }
        if (!im->wt && !im->track && (im->span = nvn_dirty_span(t.mem, t.L.size))) im->track = 1;
        if (im->track) upload_tracked(im, &t, cb, 0); else upload_fill(im, &t, cb);
        g_reup++; n_up++;
    }
    g_nredo = 0;
    if (n_up) did_gpu = 1;
    int any_rw = 0;
    if (n_up && g_nreg_writes) vka_barrier(cb);   // the whole-image uploads above before the region copies below, which may write the same texels
    for (int i = 0; i < g_nreg_writes; i++) {
        tex_region_write_t *w = &g_reg_writes[i];
        vka_img *im = w->im;
        if (!im->gpu_owned && !img_pool_dead(im)) {
            vka_span s;
            if (vka_scratch(w->size, 16, &s)) {
                for (int j = 0; j < i; j++) if (reg_write_overlap(&g_reg_writes[j], w)) { vka_barrier(cb); break; }
                memcpy(s.ptr, w->data, w->size);
                VkBufferImageCopy c = {
                    .bufferOffset = s.off,
                    .bufferRowLength = 0,
                    .bufferImageHeight = 0,
                    .imageSubresource = {
                        .aspectMask = im->aspect,
                        .mipLevel = w->level,
                        .baseArrayLayer = w->layer,
                        .layerCount = 1,
                    },
                    .imageOffset = {w->x, w->y, w->z},
                    .imageExtent = {w->w, w->h, 1},
                };
                vk.vkCmdCopyBufferToImage(cb, s.buf, im->img, VK_IMAGE_LAYOUT_GENERAL, 1, &c);
                w->copied = 1;
                any_rw = 1;
                atomic_fetch_add_explicit(&g_up_bytes, w->size, memory_order_relaxed);
                g_reup++;
                static int n_rw_log;
                if (n_rw_log++ < 16) VLOG("region write serial %llu: %ux%u at [%d,%d] level %u layer %u (%zu bytes copied to image)",
                                         (unsigned long long)im->serial, w->w, w->h, w->x, w->y, w->level, w->layer, w->size);
            } else redo_add_locked(im);   // no staging: the storage holds the write, read it again at the next prepare
        }
        free(w->data);
        unref_locked(im);
    }
    g_nreg_writes = 0;
    if (any_rw) { vka_barrier(cb); did_gpu = 0; }
    TPT(3);
    // GPU writes whose submission is done: the images over them that did not get their bytes are uploaded again (see gw_t above)
    gml_poll();
    if (vka_nan_on()) { watch_scan(cb); did_gpu = 1; }
    static uint64_t nprep, kinds[4], ntake; nprep++;
    if (vka_nan_on()) { for (int i = 0; i < g_ngw; i++) if (g_gw[i].fence && g_gw[i].fence <= vka_done()) kinds[g_gw[i].kind]++;
        if (nprep % 600 == 0) VLOG("NaN scan: GPU writes into guest memory done so far: %llu copies, %llu fills, %llu inline updates, %llu stores / texture → buffer copies (%llu pages from raw global memory logs, %llu logs full, %llu without a log); textures re-uploaded after them %llu", (unsigned long long)kinds[0], (unsigned long long)kinds[1], (unsigned long long)kinds[2], (unsigned long long)kinds[3], (unsigned long long)g_gml_pages, (unsigned long long)g_gml_full, (unsigned long long)g_gml_none, (unsigned long long)g_gw_late); }
    (void)ntake;
    if (g_ngw) {
        // The images whose content comes from their storage, by start address, searched for each done write (hundreds a frame, thousands of images). The live images with
        // storage are kept sorted by address while none joins or leaves (g_live_gen; an image's storage address never changes): each submission with a done write sorted
        // all of them again (DM_VK_GW_SORT_KEEP, live, default 1; 0: filtered and sorted at each, as before). Which of them take part (from_mem, gpu_owned, vpool, a dead
        // pool can change) is checked at each use, and the scan's reach (maxsz) is the largest of those that take part, as before; images at one address keep an order qsort
        // does not promise either way
        static vka_img **by; static int bycap, nall; static uint64_t by_gen = ~0ull; int nby = 0; uint64_t maxsz = 0, done = vka_done(); int k = 0, any = 0;
        int keep = VKA_ENV("DM_VK_GW_SORT_KEEP", 1) != 0;
        #define GW_TAKES(im) ((im)->from_mem && (!(im)->gpu_owned || (im)->mixed) && (im)->mem && !(im)->vpool && !img_pool_dead(im))
        for (int i = 0; i < g_ngw && !any; i++) any = g_gw[i].fence && g_gw[i].fence <= done;
        if (any) {
            if (bycap < g_nlive) { bycap = g_nlive + 256; by = realloc(by, (size_t)bycap * sizeof *by); by_gen = ~0ull; }
            if (keep) {
                if (by_gen != g_live_gen) { nall = 0; for (int j = 0; j < g_nlive; j++) if (g_live[j]->mem) by[nall++] = g_live[j]; qsort(by, (size_t)nall, sizeof *by, img_by_mem); by_gen = g_live_gen; }
                nby = nall; for (int j = 0; j < nby; j++) { if (j + 10 < nby) img_ahead(by[j + 10]); if (GW_TAKES(by[j]) && by[j]->L.size > maxsz) maxsz = by[j]->L.size; }
            } else {
                by_gen = ~0ull;
                for (int j = 0; j < g_nlive; j++) { vka_img *im = g_live[j]; if (GW_TAKES(im)) { by[nby++] = im; if (im->L.size > maxsz) maxsz = im->L.size; } }
                qsort(by, (size_t)nby, sizeof *by, img_by_mem);
            }
        }
        for (int i = 0; i < g_ngw; i++) {
            gw_t *w = &g_gw[i];
            if (!w->fence || w->fence > done) { g_gw[k++] = *w; continue; }
            int lo = 0, hi = nby;   // the first image starting at or after the write's end
            while (lo < hi) { int m = (lo + hi) / 2; if ((uint64_t)(uintptr_t)by[m]->mem < w->hi) lo = m + 1; else hi = m; }
            for (int j = lo - 1; j >= 0 && (uint64_t)(uintptr_t)by[j]->mem + maxsz > w->lo; j--) {
                vka_img *im = by[j]; uint64_t a = (uint64_t)(uintptr_t)im->mem;
                if (w->lo >= a + im->L.size || im->gw_seen >= w->seq || (im->gpu_owned && !im->mixed)) continue;
                if (keep && !GW_TAKES(im)) continue;
                tex_t t = {0}; t.serial = im->serial; t.d = im->d; t.L = im->L; t.mem = (uint8_t *)im->mem;
                if (im->track) upload_tracked(im, &t, cb, 0); else upload_fill(im, &t, cb);
                did_gpu = 1;
                g_gw_late++; if (g_gw_late <= 8 || !(g_gw_late & (g_gw_late - 1))) VLOG("textures re-uploaded after a GPU write into their storage: %llu (uploads that applied pending GPU writes: %llu; pages raw global memory stores wrote: %llu)", (unsigned long long)g_gw_late, (unsigned long long)g_gw_over, (unsigned long long)g_gml_pages);
                if (g_gw_late <= 8) VLOG("texture serial %llu %ux%u format %#x: a GPU write into its storage (%s %#llx+%#llx) is done, re-uploaded", (unsigned long long)im->serial, im->w, im->h, im->d.format,
                                          w->kind == GW_COPY ? "copy" : w->kind == GW_FILL ? "fill" : w->kind == GW_UPDATE ? "inline update" : "store", (unsigned long long)w->lo, (unsigned long long)(w->hi - w->lo));
            }
            free(w->data);
        }
        #undef GW_TAKES
        g_ngw = k;
    }
    TPT(4);
    // Tracked images whose pages the CPU wrote since their last upload (a write to a protected page moves the dirty clock, so nothing is scanned while it stands still)
    // Sparse pools' textures also when a mapping request came since (the page table's generation moved)
    // Video pictures: the scan below runs when a picture was written into a video pool or a pool came or went since the last one (before 2026-11-10 every live image
    // was asked dm_codec_is_video_mem, a lock and 64 slots, at every submission to find that out, and again in the scan: "Live images" above); an image is asked again
    // only after a pool came or went (vka_img.vep). The counts are read before the scan, so a picture written during it moves them for the next submission
    static uint64_t seen, vseen, vw_seen, ve_seen; uint64_t now = nvn_dirty_now(), vnow = nvn_sparse_gen(), vw = dm_codec_video_writes(), ve = dm_codec_video_epoch();
    int vid_new = vw != vw_seen || ve != ve_seen;
    static int g_wbf_wait; static uint64_t g_wbf_up, g_wbf_waits; int g_wbf_on = VKA_ENV("DM_VK_WB_FOLLOW", 1) != 0; uint64_t done = vka_done();   // g_wbf_wait: a GPU-written linear texture waited for its copy-back in the last scan
    // DM_VK_DIRTY_SPANS=1 (live, default 0; Ocarina of Time's bundle 1; 2.0.727): every live texture is asked once a frame; at a frame's later submissions only those over the
    // address ranges written since the last look (nvn_dirty_changes). While an area streams in, the clock moves before nearly each of the frame's ten submissions, and asking about
    // 2,100 textures each time took 5-9 ms a frame with the GPU idle. The frame's one look at all of them also bounds what the ranges could miss (a texture that was the GPU's
    // when it was written, a range noted late) to a frame
    static uint64_t chg_at, full_frame = ~0ull, full_now; static uintptr_t iv[64][2]; static struct { uint64_t lo, hi; } *lvr; static int lvrcap; static uint64_t lvr_gen = ~0ull;
    #define LVR_OF(im, l, h) do { const vka_img *q_ = (im); if (q_->vpool) { l = 0; h = UINT64_MAX; } else { l = (uint64_t)(uintptr_t)q_->mem; h = l + q_->L.size; } } while (0)   /* (a sparse pool's texture is written at other addresses than its own: always asked) */
    int spans = VKA_ENV("DM_VK_DIRTY_SPANS", 0) != 0, niv = -1, part = 0; uint64_t iv_lo = UINT64_MAX, iv_hi = 0;
    if (spans && vnow == vseen && !vid_new && vka_frame() == full_frame) {
        niv = nvn_dirty_changes(&chg_at, iv, 64);
        part = niv >= 0;
        for (int i = 0; i < niv; i++) { if (iv[i][0] < iv_lo) iv_lo = iv[i][0]; if (iv[i][1] > iv_hi) iv_hi = iv[i][1]; }
        if (niv > 0) {
            if (lvrcap < g_nlive) { void *n = realloc(lvr, (size_t)(g_nlive + 512) * sizeof *lvr); if (n) { lvr = n; lvrcap = g_nlive + 512; } else part = 0; }
            if (part && lvr_gen != g_live_gen) { for (int i = 0; i < g_nlive; i++) { if (i + 10 < g_nlive) __builtin_prefetch(&g_live[i + 10]->mem); LVR_OF(g_live[i], lvr[i].lo, lvr[i].hi); } lvr_gen = g_live_gen; }
            g_scan_part++;
        }
    }
    if (spans && !part) { chg_at = nvn_dirty_changes_head(); now = nvn_dirty_now(); }   // (the head before the clock: a write between the two is looked at again)
    int full_scan = !part && (now != (spans ? full_now : seen) || vnow != vseen || vid_new);   // (else the scan runs only for the images that waited for a copy-back: vka_wbfollow.h wbf_visit)
    if (full_scan) { g_scan_full++; full_frame = vka_frame(); full_now = now; }
    if (full_scan || niv > 0 || g_wbf_wait) {
        int waits = g_wbf_wait;
        seen = now; vseen = vnow; vw_seen = vw; ve_seen = ve; g_wbf_wait = 0;
        for (int i = 0; i < g_nlive; i++) {
            if (part) {   // (an image that left the list in this loop moved the others: their own fields then)
                uint64_t lo, hi; int hit = 0;
                if (niv > 0 && lvr_gen == g_live_gen) { lo = lvr[i].lo; hi = lvr[i].hi; } else LVR_OF(g_live[i], lo, hi);
                if (lo < iv_hi && hi > iv_lo) for (int v = 0; v < niv && !hit; v++) hit = lo < iv[v][1] && hi > iv[v][0];
                if (!hit && !(waits && g_live[i]->wbf_waiting)) continue;
            } else if (i + 10 < g_nlive) img_ahead(g_live[i + 10]);
            vka_img *im = g_live[i];
            if (!part && !wbf_visit(full_scan, im->wbf_waiting)) continue;
            im->wbf_waiting = 0;   // (set again below while it still waits)
            if (img_pool_dead(im)) continue;
            if (!im->is_video && im->mem && im->vep != ve) {
                uint32_t vs = 0; im->vep = ve;
                if (dm_codec_is_video_mem(im->mem, im->L.size, &vs)) {
                    im->is_video = 1;
                    im->d.flags |= NVN_TEXTURE_FLAGS_LINEAR;
                    if (!im->d.stride) im->d.stride = vs;
                    im->track = 1;
                    im->gpu_owned = 0;
                    for (int id = 1; id < g_ntreg; id++) {
                        if (g_treg[id].t.serial == im->serial) {
                            g_treg[id].t.d.flags |= NVN_TEXTURE_FLAGS_LINEAR;
                            if (!g_treg[id].t.d.stride) g_treg[id].t.d.stride = vs;
                        }
                    }
                    VLOG("texture serial %llu: late video pool detection in prepare, marked linear (stride %u)", (unsigned long long)im->serial, vs);
                }
            }
            if (im->is_video && im->mem) {
                uint64_t vg = dm_codec_video_gen(im->mem);
                if (vg != im->vgen) {
                    im->vgen = vg;
                    tex_t t = {0}; t.serial = im->serial; t.d = im->d; t.L = im->L; t.mem = (uint8_t *)im->mem;
                    upload(im, &t, cb);
                    did_gpu = 1;
                    g_reup++;
                    continue;
                }
            }
            if (im->vbind && im->mem) { if (nvn_sparse_since(im->vpool, (uint64_t)(uintptr_t)im->mem, im->L.size, im->vgen, im->stamp)) { sparse_bind(im, cb, 0); did_gpu = 1; } continue; }   // (GPU-written: binds only)
            if (im->vtrack && !im->gpu_owned && im->mem) {
                if (!nvn_sparse_since(im->vpool, (uint64_t)(uintptr_t)im->mem, im->L.size, im->vgen, im->stamp)) continue;
                sparse_refresh(im, cb);
                did_gpu = 1;
                if (g_reup++ < 8) VLOG("sparse texture serial %llu %ux%u format %#x: its mappings or pages changed, re-uploaded", (unsigned long long)im->serial, im->w, im->h, im->d.format);
                continue;
            }
            if (!im->track || !im->mem) continue;
            // A GPU-written image's content is the GPU's, except a linear one's once its copy-back has run: then the CPU's later writes to the storage are uploaded (vka_wbfollow.h:
            // Mario Tennis Fever clears its 8192x2048 R8 glyph cache on the GPU and rasterizes glyphs into it on the CPU; skipped, every text box was blank). While the copy-back
            // is queued or on the GPU the image waits, and the scan runs again at the next prepare even if the CPU writes nothing more (g_wbf_wait)
            if (!wbf_follows(im->gpu_owned && !im->mixed, img_wb_kind(im) && g_wbf_on, im->wb_pending, im->wb_fence, done)) {
                if (g_wbf_on && im->gpu_owned && img_wb_kind(im) && (im->wb_pending || done < im->wb_fence)) { g_wbf_wait = 1; im->wbf_waiting = 1; g_wbf_waits++; }
                continue;
            }
            int wbf = im->gpu_owned && !im->mixed;   // (counted below once its pages were found written: DM_VK_WB_FOLLOW's line)
            uint64_t size = im->L.size;
            if (!im->span) im->span = nvn_dirty_span(im->mem, size);
            if (!nvn_dirty_since_span(im->span, im->mem, size, im->stamp)) continue;
            if (!wbf && !im->refs && park_drop_locked(im)) { g_park_dirty++; i--; continue; }   // (a parked image whose storage the CPU wrote: the next texture object reads the storage; i--: the live list moved another image here)
            if (img_edges_clean(im)) continue;
            size_t lo, hi;
            if (!nvn_dirty_bounds_since(im->span, im->mem, size, im->stamp, &lo, &hi)) continue;
            TPT(5);
            tex_t t = {0}; t.serial = im->serial; t.d = im->d; t.L = im->L; t.mem = (uint8_t *)im->mem;
            if (wbf) { uint64_t k = ++g_wbf_up; if (k <= 4 || !(k & (k - 1))) VLOG("texture serial %llu %ux%u format %#x: the CPU wrote it after its copy-back, its written part uploaded (%llu so far; %llu scans waited for a copy-back; DM_VK_WB_FOLLOW=0 turns this off)",
                                                                         (unsigned long long)im->serial, im->w, im->h, im->d.format, (unsigned long long)k, (unsigned long long)g_wbf_waits); }
            int rows = VKA_ENV("DM_VK_ROWS", 1);
            if (rows && upload_rows_tracked(im, &t, cb, lo, hi)) { did_gpu = 1; TPT(6); continue; }
            int br = upload_bands_tracked(im, &t, cb, lo, hi, im->stamp);
            if (br == 1) { did_gpu = 1; if (g_reup++ < 8) VLOG("texture serial %llu %ux%u format %#x: the bands of its storage that changed re-uploaded", (unsigned long long)im->serial, im->w, im->h, im->d.format); TPT(6); continue; }
            if (br == 2) { TPT(6); continue; }
            upload_tracked(im, &t, cb, 0);
            did_gpu = 1;
            if (g_reup++ < 8) VLOG("texture serial %llu %ux%u format %#x flags %#x target %d: its storage changed, re-uploaded", (unsigned long long)im->serial, im->w, im->h, im->d.format, im->d.flags, im->d.target);
            TPT(6);
        }
    }
    TPT(5);
    tex_audit(cb, &did_gpu);   // (DM_VK_TEX_AUDIT: after the prepare's own re-uploads, which took new hashes)
    nvn_pool_use(0);   // (write_tex takes it again for each ID, after letting g_tmu go: never twice on one thread)
    if (!g_set) { g_ntd = g_nsd = 0; if (g_tdflag) memset(g_tdflag, 0, 1 << 20); if (g_sdflag) memset(g_sdflag, 0, 4096 * 4); pthread_mutex_unlock(&g_tmu); return did_gpu; }
    enum { BATCH = 64 }; VkWriteDescriptorSet w[BATCH]; VkDescriptorImageInfo ii[BATCH]; int nw = 0;
    pending_texture_slot pending[BATCH];
    int late[64], nlate = 0; g_prep_n++;   // (slot_late_locked: at most 64 put off at a time)
    for (int k = 0; k < g_ntd; k++) {
        int id = g_tdirty[k]; g_tdflag[id] = 0;
        if (id >= (int)(g_treg[id].img ? g_nimg_slots : g_ntex_slots)) { VRED_ONCE("texture ID %d beyond the table", id); continue; }
        pending[nw].revision = g_treg[id].revision;
        write_tex(id, cb, &w[nw], &ii[nw], &pending[nw].serial);
        if (!w[nw].dstBinding && pending[nw].serial) { int l = slot_late_locked(id, pending[nw].serial); if (l == 1 && nlate < 64) late[nlate++] = id; if (l) continue; }   // (its slot keeps the image it names until a later prepare)
        if (++nw == BATCH) { flush_texture_slots(w, pending, nw); nw = 0; }
    }
    g_ntd = 0;
    flush_texture_slots(w, pending, nw);
    for (int k = 0; k < nlate; k++) dirty(&g_tdirty, &g_ntd, &g_tdcap, &g_tdflag, 1 << 20, late[k]);   // (looked at again at the next prepare)
    zomb_poll_locked();
    nw = 0;
    for (int k = 0; k < g_nsd; k++) {
        int id = g_sdirty[k]; g_sdflag[id] = 0;
        if (id >= (int)g_nsamp_slots) { VRED_ONCE("sampler ID %d beyond the table (%u)", id, g_nsamp_slots); continue; }
        VkSampler s = sampler_of(&g_sreg[id]); if (!s) continue;
        ii[nw] = (VkDescriptorImageInfo){s, VK_NULL_HANDLE, VK_IMAGE_LAYOUT_UNDEFINED};
        w[nw] = (VkWriteDescriptorSet){VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, .dstSet = g_set, .dstBinding = 1, .dstArrayElement = (uint32_t)id, .descriptorCount = 1, .descriptorType = VK_DESCRIPTOR_TYPE_SAMPLER, .pImageInfo = &ii[nw]};
        if (++nw == BATCH) { vk.vkUpdateDescriptorSets(V.dev, (uint32_t)nw, w, 0, NULL); nw = 0; }
    }
    g_nsd = 0;
    if (nw) vk.vkUpdateDescriptorSets(V.dev, (uint32_t)nw, w, 0, NULL);
    pthread_mutex_unlock(&g_tmu);
    TPT(7);
    if (tex_preload(cb)) did_gpu = 1;   // (after the prepare's own work, in the time it would wait for the GPU)
    pthread_mutex_lock(&g_tmu); pc_log(); pthread_mutex_unlock(&g_tmu);
    return did_gpu;
}

// ---------- The frame capture (vka_capture.c, DM_NVN_CAPTURE) and its replayer (vka_replay.c) ----------
// Read under the texture lock: a registry entry (0 = none registered at id; *n = the table's size), a sampler entry, whether the CPU wrote a serial before its image existed,
// and an image a texture would share at its first use (same storage and shape: vka_tex_get), with a reference the caller drops (vka_tex_drop)
int vka_cap_treg(int id, tex_t *t, view_t *v, uint8_t *has_v, uint8_t *img, int *n) {
    pthread_mutex_lock(&g_tmu);
    if (n) *n = g_ntreg;
    int ok = id >= 0 && id < g_ntreg && g_treg[id].t.serial;
    if (ok) { *t = g_treg[id].t; *v = g_treg[id].v; *has_v = g_treg[id].has_v; *img = g_treg[id].img; }
    pthread_mutex_unlock(&g_tmu);
    return ok;
}
int vka_cap_sreg(int id, samp_par *p, int *n) {
    static const samp_par zero;
    pthread_mutex_lock(&g_tmu);
    if (n) *n = g_nsreg;
    int ok = id >= 0 && id < g_nsreg && memcmp(&g_sreg[id], &zero, sizeof zero);
    if (ok) *p = g_sreg[id];
    pthread_mutex_unlock(&g_tmu);
    return ok;
}
int vka_cap_cpuw(uint64_t serial) {
    pthread_mutex_lock(&g_tmu);
    int r = vksm_get(&g_cpuw, serial) != NULL;
    pthread_mutex_unlock(&g_tmu);
    return r;
}
vka_img *vka_cap_shared(const tex_t *t) {
    vka_fmt f; vka_img *im = NULL;
    if (!t || !t->mem || !vka_fmt_of(t->d.format, &f)) return NULL;
    pthread_mutex_lock(&g_tmu);
    for (int i = 0; i < g_nlive && !im; i++) if (same_shape(g_live[i], t, &f, 0)) { im = g_live[i]; im->refs++; }
    pthread_mutex_unlock(&g_tmu);
    return im;
}
// ---------- CPU texel reads (nvnTextureReadTexels; the Mac's is mtl_read_texels in nvn_mtl.m) ----------
// The game reads a texture's texels into its own memory. Two sources:
// - the GPU never wrote it: its guest storage holds the content, read (and de-swizzled) there;
// - the GPU wrote it (render target, copy destination, shader image): copied back from its Vulkan image.
// Android used to leave the destination unwritten: Pokémon Pokopia's sky was black (it reads back a GPU-written 30x16 texture). DM_VK_READTEXELS=0: the old behaviour
static pthread_mutex_t g_rtmu = PTHREAD_MUTEX_INITIALIZER;
static VkCommandPool g_rtpool; static VkCommandBuffer g_rtcb; static VkFence g_rtfe; static VkBuffer g_rtbuf; static VkDeviceMemory g_rtmem; static void *g_rtmap; static VkDeviceSize g_rtsize;
static int rt_buf(VkDeviceSize n) {   // the host-visible buffer the GPU copies into, grown to n bytes (under g_rtmu)
    if (g_rtsize >= n) return 1;
    if (g_rtbuf) { vk.vkDestroyBuffer(V.dev, g_rtbuf, NULL); vk.vkFreeMemory(V.dev, g_rtmem, NULL); g_rtbuf = VK_NULL_HANDLE; g_rtmem = VK_NULL_HANDLE; g_rtsize = 0; }
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = n, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    if (vk.vkCreateBuffer(V.dev, &bi, NULL, &g_rtbuf)) { g_rtbuf = VK_NULL_HANDLE; return 0; }
    VkMemoryRequirements mr; vk.vkGetBufferMemoryRequirements(V.dev, g_rtbuf, &mr);
    uint32_t t = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, 0);
    if (t == UINT32_MAX) t = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, 0);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = t};
    if (t == UINT32_MAX || vk.vkAllocateMemory(V.dev, &ai, NULL, &g_rtmem) || vk.vkBindBufferMemory(V.dev, g_rtbuf, g_rtmem, 0) || vk.vkMapMemory(V.dev, g_rtmem, 0, VK_WHOLE_SIZE, 0, &g_rtmap)) {
        if (g_rtmem) vk.vkFreeMemory(V.dev, g_rtmem, NULL);
        vk.vkDestroyBuffer(V.dev, g_rtbuf, NULL); g_rtbuf = VK_NULL_HANDLE; g_rtmem = VK_NULL_HANDLE; return 0;
    }
    g_rtsize = n; return 1;
}
// Copies region r of the image's level / layers into dst: one copy submitted once the queue is idle (so the GPU's writes are done), then waited for. 0 = not done
static int rt_gpu(vka_img *im, unsigned level, unsigned layer0, const NVNcopyRegion *r, uint8_t *dst, size_t row, size_t img, size_t wb, size_t hb, int nz) {
    uint32_t lv = level;
    if (!vka_img_lv(im, &lv) || im->samples > 1 || (im->aspect & ~(VkImageAspectFlags)VK_IMAGE_ASPECT_COLOR_BIT)) return 0;
    int bw, bh, gbpb = nvn_fmt_bpb(im->d.format, &bw, &bh);
    if (gbpb != im->f.bpb || bw != im->f.bw || bh != im->f.bh) return 0;   // the image is not in the guest's bytes (a substituted format)
    int is3d = im->d.target == NVN_TEXTURE_TARGET_3D;
    VkDeviceSize n = (VkDeviceSize)wb * hb * nz;
    pthread_mutex_lock(&g_rtmu);
    int ok = 0;
    if (!g_rtpool) { VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = V.qf};
                     if (vk.vkCreateCommandPool(V.dev, &pi, NULL, &g_rtpool)) g_rtpool = VK_NULL_HANDLE; }
    if (g_rtpool && !g_rtcb) { VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g_rtpool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
                               if (vk.vkAllocateCommandBuffers(V.dev, &ai, &g_rtcb)) g_rtcb = VK_NULL_HANDLE; }
    if (!g_rtfe) { VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO}; if (vk.vkCreateFence(V.dev, &fi, NULL, &g_rtfe)) g_rtfe = VK_NULL_HANDLE; }
    VkCommandBuffer cb = g_rtcb; VkFence fe = g_rtfe;
    if (cb && fe && rt_buf(n) && vka_queue_idle()) {
        if (!vk.vkResetCommandBuffer(cb, 0) && !vk.vkResetFences(V.dev, 1, &fe)) {
            VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
            vk.vkBeginCommandBuffer(cb, &bi);
            VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT, .dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT};
            vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
            VkBufferImageCopy c[64]; int nc = 0;
            for (int z = 0; z < nz && nc < 64; z++) {
                uint32_t sl = is3d ? 0 : layer0 + (uint32_t)r->zoffset + (uint32_t)z;
                if (!is3d && sl >= im->layers) break;
                c[nc++] = (VkBufferImageCopy){(VkDeviceSize)z * wb * hb, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, lv, sl, 1},
                                              {r->xoffset, r->yoffset, is3d ? r->zoffset + z : 0}, {(uint32_t)r->width, (uint32_t)(r->height > 0 ? r->height : 1), 1}};
            }
            if (nc) vk.vkCmdCopyImageToBuffer(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, g_rtbuf, (uint32_t)nc, c);
            VkMemoryBarrier hb_ = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
            vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &hb_, 0, NULL, 0, NULL);
            vk.vkEndCommandBuffer(cb);
            VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, .commandBufferCount = 1, .pCommandBuffers = &cb};
            pthread_mutex_lock(&V.qmu); VkResult sr = vk.vkQueueSubmit(V.q, 1, &si, fe); pthread_mutex_unlock(&V.qmu);
            if (nc == nz && !sr && !vk.vkWaitForFences(V.dev, 1, &fe, VK_TRUE, vka_hang_ns())) {
                for (int z = 0; z < nz; z++) for (size_t y = 0; y < hb; y++) memcpy(dst + z * img + y * row, (uint8_t *)g_rtmap + ((size_t)z * hb + y) * wb, wb);
                ok = 1;
            }
        }
    }
    pthread_mutex_unlock(&g_rtmu);
    return ok;
}
// (hle_nvn.c read_texels: the game has waited for the GPU, as NVN requires; row and img are dst's pitches)
void mtl_read_texels(const tex_t *t, unsigned level, unsigned layer0, const NVNcopyRegion *r, uint8_t *dst, size_t row, size_t img) {
    if (!t || !r || !dst || !VKA_ENV("DM_VK_READTEXELS", 1)) return;
    int bw, bh, bpb = nvn_fmt_bpb(t->d.format, &bw, &bh);
    int nz = r->depth > 0 ? r->depth : 1, is3d = t->d.target == NVN_TEXTURE_TARGET_3D;
    if (!bpb || r->width <= 0) return;
    size_t wb = (size_t)((r->width + bw - 1) / bw) * bpb, hb = (size_t)((r->height > 0 ? r->height : 1) + bh - 1) / bh, x0 = (size_t)(r->xoffset / bw) * bpb, y0 = (size_t)r->yoffset / bh;
    vka_img *im = vka_ok() ? vka_tex_acquire(t->serial) : NULL;
    int gpu = im && im->gpu_owned, done = 0; const char *how = "storage";
    if (gpu) { done = rt_gpu(im, level, layer0, r, dst, row, img, wb, hb, nz); how = done ? "image (GPU-written)" : "storage (the GPU-written image could not be copied back)"; }
    if (!done && t->mem) {   // from guest storage
        const uint8_t *mem = t->mem; uint8_t *part = NULL;
        if (t->pool && pool_sparse(t->pool)) {   // through the page table, unmapped pages as 0 (the range itself may be inaccessible)
            if ((part = malloc(t->L.size ? t->L.size : 1))) { nvn_sparse_copy(t->pool, part, (uint64_t)(uintptr_t)t->mem, t->L.size); mem = part; }
        }
        uint32_t lw = t->d.width >> level ? t->d.width >> level : 1, lh = t->d.height >> level ? t->d.height >> level : 1, lz = is3d ? (t->d.depth >> level ? t->d.depth >> level : 1) : 1;
        size_t lp = (size_t)((lw + bw - 1) / bw) * bpb, lr = (lh + bh - 1) / bh;
        if (t->d.flags & (NVN_TEXTURE_FLAGS_LINEAR | NVN_TEXTURE_FLAGS_LINEAR_RENDER_TARGET)) {   // rows at the texture's pitch (level 0, as the uploads take it)
            size_t pitch = t->d.stride ? t->d.stride : lp;
            if (level == 0 && !is3d) {
                for (int z = 0; z < nz; z++) { uint64_t lo = (uint64_t)(layer0 + r->zoffset + z) * t->L.layer_size;
                    for (size_t y = 0; y < hb; y++) { uint64_t so = lo + (y0 + y) * pitch + x0; if (so + wb <= t->L.size) memcpy(dst + z * img + y * row, mem + so, wb); else memset(dst + z * img + y * row, 0, wb); } }
                done = 1;
            }
        } else if (mem) {   // block-linear: the whole level de-swizzled, then the region's rows copied
            uint8_t *lin = malloc(lp * lr * lz); done = lin != NULL;
            for (int z = 0; z < nz && lin; z++) {
                unsigned layer = is3d ? 0 : layer0 + (unsigned)r->zoffset + (unsigned)z;
                if ((is3d && z == 0) || !is3d) if (nvn_deswizzle(&t->d, level, layer, mem, lin, lp)) { done = 0; break; }
                const uint8_t *src = lin + (is3d ? (size_t)(r->zoffset + z) * lp * lr : 0);
                for (size_t y = 0; y < hb && y0 + y < lr; y++) memcpy(dst + z * img + y * row, src + (y0 + y) * lp + x0, wb);
            }
            free(lin);
        }
        free(part);
    }
    if (!done) memset(dst, 0, img * (size_t)(nz - 1) + row * (hb - 1) + wb);   // zeros rather than whatever dst held
    static _Atomic int nl; if (atomic_fetch_add(&nl, 1) < 8)
        VLOG("%sReadTexels: texture serial %llu %ux%ux%u target %d format %#x flags %#x level %u layer %u, region %d,%d,%d %dx%dx%d: read from its %s%s", done ? "" : "[RED] ",
             (unsigned long long)t->serial, t->d.width, t->d.height, t->d.depth, t->d.target, t->d.format, t->d.flags, level, layer0, r->xoffset, r->yoffset, r->zoffset, r->width, r->height, r->depth,
             done ? how : "nothing readable", done ? "" : ": zeros");
    if (im) vka_tex_drop(im);
}
#endif
