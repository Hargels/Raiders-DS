// SPDX-License-Identifier: GPL-3.0-or-later
// DM_VK_FLASH_LOG=1 (live, off): one- to three-frame flashes in the game's own frames written to the log, each with what the replay did in it and the two frames before that
// can make one (vka_flash.h finds them). A flash is over before a player can say where it was, and nothing else in a log shows it. The present copies 18 rows of the window
// texture, one texel high, into a host-visible buffer in its own command buffer (92 KiB at 1280 wide), and the present thread reads them once that frame's fence is done
#include "vka.h"
#include "vka_flash.h"
#include <stdio.h>
enum { SLOTS = 4, NMARK = 64, NLOG = 120 };
_Atomic uint32_t vka_flash_ev[VFL_NK];
static struct { uint64_t t; uint32_t n[VFL_NK]; } g_mark[NMARK];   // the counts as each present was filled (replay thread; the present thread reads one filled before)
typedef struct { VkBuffer buf; VkDeviceMemory mem; uint8_t *map; VkDeviceSize size; VkFence fence; uint64_t id; int w, fmt, flip, st; } slot;   // st: 0 free, 1 recorded, 2 waiting
static slot g_s[SLOTS]; static int g_rec = -1; static vfl_watch g_w; static uint64_t g_n, g_after, g_next = 600;

void vka_flash_frame(uint64_t ticket) {
    if (!VKA_ENV("DM_VK_FLASH_LOG", 0)) return;
    unsigned k = ticket % NMARK; for (int i = 0; i < VFL_NK; i++) g_mark[k].n[i] = atomic_load_explicit(&vka_flash_ev[i], memory_order_relaxed);
    __atomic_store_n(&g_mark[k].t, ticket, __ATOMIC_RELEASE);
}
static int since(uint64_t a, uint64_t b, uint32_t *d) {   // the counts between presents a and b
    if (__atomic_load_n(&g_mark[a % NMARK].t, __ATOMIC_ACQUIRE) != a || __atomic_load_n(&g_mark[b % NMARK].t, __ATOMIC_ACQUIRE) != b) return 0;
    for (int i = 0; i < VFL_NK; i++) d[i] = g_mark[b % NMARK].n[i] - g_mark[a % NMARK].n[i];
    return 1;
}
static void look(slot *s) {
    vfl_grid g = {.id = s->id};
    for (int y = 0; y < VFL_H; y++) {
        const uint8_t *row = s->map + (size_t)(s->flip ? VFL_H - 1 - y : y) * (size_t)s->w * 4;
        for (int x = 0; x < VFL_W; x++) {
            uint32_t c[3] = {0}, n = 0;
            for (int p = x * s->w / VFL_W; p < (x + 1) * s->w / VFL_W; p += 4, n++) {
                const uint8_t *q = row + (size_t)p * 4;
                if (s->fmt == 2) { uint32_t v; memcpy(&v, q, 4); c[0] += v >> 2 & 255; c[1] += v >> 12 & 255; c[2] += v >> 22 & 255; } else { c[s->fmt ? 2 : 0] += q[0]; c[1] += q[1]; c[s->fmt ? 0 : 2] += q[2]; }
            }
            for (int k = 0; k < 3 && n; k++) g.c[y * VFL_W + x][k] = (uint8_t)(c[k] / n);
        }
    }
    vfl_flash f;
    if (vfl_add(&g_w, &g, &f)) {
        uint32_t d[VFL_NK] = {0}; int ok = f.id > 3 && since(f.id - 3, f.id, d); g_n++; g_after += ok && d[VFL_FORCED];
        if (g_n <= NLOG) VLOG("flash %llu: present %llu, %d frame%s, %d %% of the picture, colour %d,%d,%d -> %d,%d,%d, x %d-%d %% y %d-%d %%; in it and the two before%s: waits released early %u, waits kept past the old limit %u, "
                              "GPU images evicted %u, targets remade %u", (unsigned long long)g_n, (unsigned long long)f.id, f.len, f.len > 1 ? "s" : "", f.cells * 100 / VFL_N, f.was[0], f.was[1], f.was[2], f.is[0], f.is[1], f.is[2],
                              f.x0 * 100 / VFL_W, (f.x1 + 1) * 100 / VFL_W, f.y0 * 100 / VFL_H, (f.y1 + 1) * 100 / VFL_H, ok ? "" : " (not known)", d[VFL_FORCED], d[VFL_KEPT], d[VFL_EVICTED], d[VFL_REMADE]);
    }
    if (s->id >= g_next) { g_next = s->id + 600; VLOG("flashes up to present %llu: %llu, %llu of them after waits released early (DM_VK_FLASH_LOG)", (unsigned long long)s->id, (unsigned long long)g_n, (unsigned long long)g_after); }
}
void vka_flash_poll(void) {   // present thread, before a frame's fence is reset: the finished copies, oldest first
    for (;;) {
        int b = -1; for (int i = 0; i < SLOTS; i++) if (g_s[i].st == 2 && (b < 0 || g_s[i].id < g_s[b].id)) b = i;
        if (b < 0 || vk.vkGetFenceStatus(V.dev, g_s[b].fence) != VK_SUCCESS) return;
        look(&g_s[b]); g_s[b].st = 0; g_s[b].fence = VK_NULL_HANDLE;
    }
}
static int room(slot *s, VkDeviceSize n) {
    if (s->size >= n) return 1;
    if (s->buf) vk.vkDestroyBuffer(V.dev, s->buf, NULL);
    if (s->mem) vk.vkFreeMemory(V.dev, s->mem, NULL);
    s->buf = VK_NULL_HANDLE; s->mem = VK_NULL_HANDLE; s->map = NULL; s->size = 0;
    VkBufferCreateInfo bi = {VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO, .size = n, .usage = VK_BUFFER_USAGE_TRANSFER_DST_BIT};
    if (vk.vkCreateBuffer(V.dev, &bi, NULL, &s->buf)) { s->buf = VK_NULL_HANDLE; return 0; }
    VkMemoryRequirements mr; vk.vkGetBufferMemoryRequirements(V.dev, s->buf, &mr);
    VkMemoryPropertyFlags hc = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    uint32_t t = vka_mem_type(mr.memoryTypeBits, hc | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, 0); if (t == UINT32_MAX) t = vka_mem_type(mr.memoryTypeBits, hc, 0);
    VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = t}; void *m = NULL;
    if (t == UINT32_MAX || vk.vkAllocateMemory(V.dev, &ai, NULL, &s->mem)) s->mem = VK_NULL_HANDLE;
    else if (!vk.vkBindBufferMemory(V.dev, s->buf, s->mem, 0) && !vk.vkMapMemory(V.dev, s->mem, 0, VK_WHOLE_SIZE, 0, &m)) { s->map = m; s->size = n; return 1; }
    if (s->mem) vk.vkFreeMemory(V.dev, s->mem, NULL);
    vk.vkDestroyBuffer(V.dev, s->buf, NULL); s->buf = VK_NULL_HANDLE; s->mem = VK_NULL_HANDLE; return 0;
}
// Present thread, before vkEndCommandBuffer, for the game's own frames (beside vka_lens_record)
void vka_flash_record(VkCommandBuffer cb, vka_img *im, VkFormat fmt, int cx, int cy, int cw, int ch, uint64_t ticket) {
    if (!VKA_ENV("DM_VK_FLASH_LOG", 0) || !im || !im->inited || im->samples != 1 || im->aspect != VK_IMAGE_ASPECT_COLOR_BIT || !(im->usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT)) return;
    if (!fmt) fmt = im->f.vk;
    int f = fmt == VK_FORMAT_R8G8B8A8_UNORM || fmt == VK_FORMAT_R8G8B8A8_SRGB ? 0 : fmt == VK_FORMAT_B8G8R8A8_UNORM || fmt == VK_FORMAT_B8G8R8A8_SRGB ? 1 : fmt == VK_FORMAT_A2B10G10R10_UNORM_PACK32 ? 2 : -1;
    if (f < 0) { VRED_ONCE("flash log: format %d is not one it takes", fmt); return; }
    if (cx < 0 || cy < 0 || cw <= 0 || ch <= 0 || (uint32_t)(cx + cw) > im->w || (uint32_t)(cy + ch) > im->h) { cx = cy = 0; cw = (int)im->w; ch = (int)im->h; }
    if (cw < VFL_W * 4 || ch < VFL_H) return;
    int b = -1; for (int i = 0; i < SLOTS; i++) if (!g_s[i].st) { b = i; break; }
    if (b < 0) return;   // (the watch starts over after the gap)
    slot *s = &g_s[b]; VkDeviceSize row = (VkDeviceSize)cw * 4;
    if (!room(s, row * VFL_H)) return;
    VkBufferImageCopy r[VFL_H];
    for (int y = 0; y < VFL_H; y++) r[y] = (VkBufferImageCopy){row * (VkDeviceSize)y, 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {cx, cy + (2 * y + 1) * ch / (2 * VFL_H), 0}, {(uint32_t)cw, 1, 1}};
    s->w = cw; s->fmt = f; s->flip = vka_origin_ll(); s->id = ticket; s->st = 1; g_rec = b;
    vka_barrier(cb);
    vk.vkCmdCopyImageToBuffer(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, s->buf, VFL_H, r);
    VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
}
void vka_flash_done(VkFence fence, int ok) { if (g_rec < 0) return; slot *s = &g_s[g_rec]; g_rec = -1; s->st = ok ? 2 : 0; s->fence = fence; }
