// A companion screen's live view of the game's picture (Mario Kart World, KartCompanionView.java), in two streams:
//   PARTS  parts of the window texture (nxhost_lens_set): the place, laps and coins, items
//   MAP    the game's own map picture, drawn by it into a render target before the 2D layer shows it (nxhost_lens_map): a square colour target of 676 x 676
//          (adriadam10's mkw-recomp names that size, runtime/gfx/vk/tex/vk_tex_image.c), noted by the recording thread as a pass begins on one (vka_lens_target)
// While one asks, the present copies them into host-visible buffers in its own command buffer, beside the screenshot's copy, at most hz times a second; the reader takes the
// newest finished copy. Nothing is copied while none asks. The present thread owns the fences: it looks which copies are done before it resets one, so a reader never
// touches Vulkan.
#include "vka.h"
#include "vka_lens.h"
#include <pthread.h>
#include <time.h>
enum { LENS_OUT = 6 << 20 };   // the most bytes a reader is handed, about (KartCompanionView's buffer is 8 MiB)
enum { SLOTS = 4 };   // the present's three frames in flight and the one a reader holds
enum { FREE, WAIT, DONE };
enum { PARTS, MAP, STREAMS };
enum { MAP_SIDE = 676 };
typedef struct { int st, n, fmt, swap, flip, step; uint64_t seq; VkFence fence; lens_px p[LENS_MAX]; VkDeviceSize off[LENS_MAX], size; VkBuffer buf; VkDeviceMemory mem; uint8_t *map; vka_img *held; } slot;
typedef struct { float r[LENS_MAX][4]; int n, step; uint64_t gap, next, seq; slot s[SLOTS]; int rec; } stream;
static pthread_mutex_t g_mu = PTHREAD_MUTEX_INITIALIZER;   // the requests and the slots' states
static stream g_t[STREAMS] = {[PARTS] = {.rec = -1}, [MAP] = {.rec = -1}};
static _Atomic int g_on;   // a bit for each stream asked for
static _Atomic uint64_t g_map_serial;   // the map picture's texture, 0 none seen
static uint64_t ns(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }

static void ask(int k, const float *r, int n, int hz, int step) {
    if (n < 0 || !r || hz <= 0) n = 0;
    if (n > LENS_MAX) n = LENS_MAX;
    pthread_mutex_lock(&g_mu);
    stream *t = &g_t[k];
    if (n) memcpy(t->r, r, sizeof(float) * 4 * (size_t)n);
    t->n = n; t->step = step < 1 ? 1 : step > 8 ? 8 : step; t->gap = n ? 1000000000ull / (uint64_t)hz : 0; t->next = 0;
    if (n) atomic_fetch_or(&g_on, 1 << k); else atomic_fetch_and(&g_on, ~(1 << k));
    pthread_mutex_unlock(&g_mu);
}
// n parts (x, y, w, h each, shares of the picture from its top left), at most hz times a second, every step-th texel; n = 0: none
__attribute__((visibility("default"))) void nxhost_lens_set(const float *r, int n, int hz, int step) { ask(PARTS, r, n, hz, step); }
// The game's map picture, at most hz times a second (0: not)
__attribute__((visibility("default"))) void nxhost_lens_map(int hz) { ask(MAP, (float[4]){0, 0, 1, 1}, hz > 0, hz, 1); }
static long long take(int k, uint8_t *out, size_t cap, int *wh, int max, long long last) {
    int b = -1; long long got = 0;
    pthread_mutex_lock(&g_mu);
    slot *S = g_t[k].s;
    for (int i = 0; i < SLOTS; i++) if (S[i].st == DONE && (b < 0 || S[i].seq > S[b].seq)) b = i;
    if (b >= 0 && (long long)S[b].seq > last) {
        slot *s = &S[b]; size_t o = 0; int ok = s->n <= max;
        for (int i = 0; i < s->n && ok; i++) {
            int w = (s->p[i].w + s->step - 1) / s->step, h = (s->p[i].h + s->step - 1) / s->step;
            if (o + (size_t)w * h * 4 > cap) { ok = 0; break; }
            wh[2 * i] = w; wh[2 * i + 1] = h;
            o += lens_rows(out + o, s->map + s->off[i], s->p[i].w, s->p[i].h, s->step, s->fmt, s->swap, s->flip, k == MAP);
        }
        if (ok) { for (int i = s->n; i < max; i++) wh[2 * i] = wh[2 * i + 1] = 0; got = (long long)s->seq; }
    }
    pthread_mutex_unlock(&g_mu);
    return got;
}
// The newest finished copy after number `last`: its parts one after another as RGBA8 rows into out, their sizes into wh. Its number, or 0 (nothing newer, or it does not fit)
__attribute__((visibility("default"))) long long nxhost_lens_read(uint8_t *out, size_t cap, int *wh, int max, long long last) { return take(PARTS, out, cap, wh, max, last); }
// The same of the map picture, with its alpha as the game drew it
__attribute__((visibility("default"))) long long nxhost_lens_map_read(uint8_t *out, size_t cap, int *wh, int max, long long last) { return take(MAP, out, cap, wh, max, last); }

// Recording thread, as a pass begins: its size and first colour target
void vka_lens_target(uint64_t serial, uint32_t w, uint32_t h, int fmt) {
    if (w != h || w < 300 || w > 1200 || !serial) return;   // (noted whether or not one asks: a map drawn once is found by a companion opened later)
    static uint32_t seen[12]; static int n; int i = 0;   // the square targets, once each: were the map another size, the log says which there are
    while (i < n && seen[i] != (w << 8 | (uint32_t)(fmt & 255))) i++;
    if (i == n && n < 12) { seen[n++] = w << 8 | (uint32_t)(fmt & 255); VLOG("companion view: a square target of %ux%u, VkFormat %d, serial %llu%s", w, h, fmt, (unsigned long long)serial, w == MAP_SIDE ? ": taken as the map" : ""); }
    if (w == MAP_SIDE) atomic_store_explicit(&g_map_serial, serial, memory_order_relaxed);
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
// Present thread, before a frame's fence is reset: the copies whose submission is done. Of the finished ones only the newest is kept
void vka_lens_poll(void) {
    vka_img *drop[STREAMS * SLOTS]; int nd = 0;
    if (!atomic_load_explicit(&g_on, memory_order_relaxed)) { int any = 0; for (int k = 0; k < STREAMS; k++) for (int i = 0; i < SLOTS; i++) any |= g_t[k].s[i].st == WAIT; if (!any) return; }
    pthread_mutex_lock(&g_mu);
    for (int k = 0; k < STREAMS; k++) {
        slot *S = g_t[k].s; int best = -1;
        for (int i = 0; i < SLOTS; i++) {
            if (S[i].st == WAIT && S[i].fence && vk.vkGetFenceStatus(V.dev, S[i].fence) == VK_SUCCESS) { S[i].st = DONE; S[i].fence = VK_NULL_HANDLE; if (S[i].held) { drop[nd++] = S[i].held; S[i].held = NULL; } }
            if (S[i].st == DONE && (best < 0 || S[i].seq > S[best].seq)) best = i;
        }
        for (int i = 0; i < SLOTS; i++) if (S[i].st == DONE && i != best) S[i].st = FREE;
    }
    pthread_mutex_unlock(&g_mu);
    for (int i = 0; i < nd; i++) vka_tex_drop(drop[i]);
}
static int kind(VkFormat f) {
    return f == VK_FORMAT_R8G8B8A8_UNORM || f == VK_FORMAT_R8G8B8A8_SRGB ? LENS_RGBA : f == VK_FORMAT_B8G8R8A8_UNORM || f == VK_FORMAT_B8G8R8A8_SRGB ? LENS_BGRA
         : f == VK_FORMAT_A2B10G10R10_UNORM_PACK32 ? LENS_RGB10 : -1;
}
// One stream's copy of im into a free slot; held: a reference the copy keeps until it is done. 1 = recorded
static int copy(int k, VkCommandBuffer cb, vka_img *im, VkFormat fmt, int cx, int cy, int cw, int ch, vka_img *held) {
    if (!im->inited || im->samples != 1 || im->aspect != VK_IMAGE_ASPECT_COLOR_BIT || !(im->usage & VK_IMAGE_USAGE_TRANSFER_SRC_BIT)) return 0;
    int f = kind(fmt);
    if (f < 0) { VRED_ONCE("companion view: format %d (%s) is not one it takes (RGBA8, BGRA8, RGB10A2)", fmt, k == MAP ? "the map" : "the window texture"); return 0; }
    if (cx < 0 || cy < 0 || cw <= 0 || ch <= 0 || (uint32_t)(cx + cw) > im->w || (uint32_t)(cy + ch) > im->h) { cx = cy = 0; cw = (int)im->w; ch = (int)im->h; }
    uint64_t now = ns(); int b = -1; stream *t = &g_t[k];
    pthread_mutex_lock(&g_mu);
    if (t->n && now >= t->next) for (int i = 0; i < SLOTS; i++) if (t->s[i].st == FREE) { b = i; break; }
    if (b >= 0) {
        slot *s = &t->s[b]; VkDeviceSize o = 0; int flip = vka_origin_ll();
        t->next = now + t->gap - t->gap / 8;   // (a little early: a frame that comes just before its time is taken, not the one after)
        s->n = t->n; s->step = t->step; s->fmt = f; s->swap = k == PARTS && vka_swap_rb(); s->flip = flip;
        for (int i = 0; i < s->n; i++) { s->p[i] = lens_rect(t->r[i], cx, cy, cw, ch, flip); s->off[i] = o; o += (VkDeviceSize)s->p[i].w * s->p[i].h * 4; }
        while (o / ((VkDeviceSize)s->step * s->step) > LENS_OUT) s->step++;   // (a very large picture: fewer texels, so the reader's buffer holds it)
        if (!room(s, o)) { VRED_ONCE("companion view: no host-visible buffer of %llu bytes", (unsigned long long)o); b = -1; }
        else s->held = held;
    }
    pthread_mutex_unlock(&g_mu);
    if (b < 0) return 0;
    slot *s = &t->s[b]; VkBufferImageCopy r[LENS_MAX];
    for (int i = 0; i < s->n; i++) r[i] = (VkBufferImageCopy){s->off[i], 0, 0, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {s->p[i].x, s->p[i].y, 0}, {(uint32_t)s->p[i].w, (uint32_t)s->p[i].h, 1}};
    vka_barrier(cb);
    vk.vkCmdCopyImageToBuffer(cb, im->img, VK_IMAGE_LAYOUT_GENERAL, s->buf, (uint32_t)s->n, r);
    VkMemoryBarrier mb = {VK_STRUCTURE_TYPE_MEMORY_BARRIER, .srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT, .dstAccessMask = VK_ACCESS_HOST_READ_BIT};
    vk.vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT, 0, 1, &mb, 0, NULL, 0, NULL);
    t->rec = b;
    static int told[STREAMS]; if (!told[k]++) VLOG("companion view: %s, %d of %dx%d (VkFormat %d), %llu bytes a copy", k == MAP ? "the map" : "parts of the picture", s->n, cw, ch, fmt, (unsigned long long)s->size);
    return 1;
}
// Present thread, before vkEndCommandBuffer, for the game's own frames (as vka_ctl_shot_record)
void vka_lens_record(VkCommandBuffer cb, vka_img *im, VkFormat fmt, int cx, int cy, int cw, int ch) {
    int on = atomic_load_explicit(&g_on, memory_order_relaxed);
    if (on & 1 << PARTS && im) copy(PARTS, cb, im, fmt ? fmt : im->f.vk, cx, cy, cw, ch, NULL);
    uint64_t serial = on & 1 << MAP ? atomic_load_explicit(&g_map_serial, memory_order_relaxed) : 0;
    if (serial && ns() >= g_t[MAP].next) {
        vka_img *m = vka_tex_acquire(serial);
        if (!m) atomic_compare_exchange_strong(&g_map_serial, &serial, 0);
        else if (!copy(MAP, cb, m, m->f.vk, 0, 0, (int)m->w, (int)m->h, m)) vka_tex_drop(m);
    }
}
// Present thread, after the submission: ok = it went to the queue, with this fence
void vka_lens_done(VkFence fence, int ok) {
    vka_img *drop[STREAMS]; int nd = 0;
    for (int k = 0; k < STREAMS; k++) {
        stream *t = &g_t[k]; if (t->rec < 0) continue;
        slot *s = &t->s[t->rec]; t->rec = -1;
        pthread_mutex_lock(&g_mu);
        if (ok) { s->seq = ++t->seq; s->fence = fence; s->st = WAIT; }
        else if (s->held) { drop[nd++] = s->held; s->held = NULL; }
        pthread_mutex_unlock(&g_mu);
    }
    for (int i = 0; i < nd; i++) vka_tex_drop(drop[i]);
}
