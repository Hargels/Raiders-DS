// The texture cache's size and eviction policy (vka_tex.c vka_tex_prune_locked), free of Vulkan so the Mac's unit test (dm/host/tests/t_android_texlimit.c) can check it.
// The limit is the most image memory the device can hold without pushing the game or the system out of RAM, measured, not guessed: the images' own bytes plus what the
// process could still allocate (the smaller of Android's MemAvailable less a reserve and the image heap's budget, VK_EXT_memory_budget, less what else uses that heap), never
// under a floor, and no more than what is not the working set while the system stalls on memory (vktl_pressure_limit). DM_VK_IMG_LIMIT_MB replaces the measured
// limit and byte floor. The recent-use check applies to both limits. Eviction is least recently used first: when
// everything over the limit is in use the cache stays over it (a working set larger than the limit would otherwise be uploaded again every frame: the thrash
// docs/reference/memory.md "Texture cache thrash" describes)
#ifndef VKA_TEXLIMIT_H
#define VKA_TEXLIMIT_H
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define VKTL_MIB (1ull << 20)
enum { VKTL_KEEP_FRAMES = 2,      // an image used in the current or the previous frame stays
       VKTL_WS_FRAMES = 8,        // an image used in this frame or the VKTL_WS_FRAMES before it is the scene's working set: the pressure policy never takes it back
       VKTL_GPU_FRAMES = 120 };   // an image whose content is only the GPU's (rendered, not uploaded): kept whatever its age, unless the system is stalling hard on memory; then it goes after this many unused frames and after every image that can be uploaded again
#define VKTL_FLOOR (512 * VKTL_MIB)
#define VKTL_12GB (12 * 1024 * VKTL_MIB)   // the 12 GB class: the reserve rules below treat MemTotal at or under this differently

typedef struct {
    uint64_t mem_total, mem_avail;     // /proc/meminfo MemTotal and MemAvailable (0 = not known)
    uint64_t heap_size;                // the image memory type's heap (0 = not known)
    uint64_t heap_budget, heap_usage;  // VK_EXT_memory_budget for that heap (budget 0 = not available)
    uint64_t img_bytes;                // the cache's own image bytes now (part of mem_total - mem_avail and of heap_usage)
    uint64_t ws_bytes;                 // the bytes of the images of the working set (the scene's, which evicting only uploads again)
    double psi_some10;                 // /proc/pressure/memory "some avg10": the share of the last 10 s some task stalled on memory, in percent (< 0 = not known)
    uint64_t fb_bytes;                 // guest pools mapped from the cache file
    uint64_t recent_bytes;             // images used during the longer file-backed-pool eviction window
} vktl_in;

// The memory-pressure policy (Linux PSI): Android's lmkd kills the foreground game by how long tasks stall on memory, not by how much is free, so the cache follows it too.
//   DM_VK_IMG_PSI = 0  no pressure term (the cache answers to RAM and the heap budget only, with the reserve the build before this rule used)
//   DM_VK_IMG_PSI = 1  the policy below (the default)
// From hold percent of the last 10 s stalled the reserve grows on the 12 GB class (the RAM rule's own cap on growth) and from shrink percent the cache gives back an eighth of
// what is not the working set at each limit update, never under the working set or the floor. Both marks are hysteresis (ease is the way back out), so a spike does not flap the limit:
//   hold 10 % / ease 3 %   a phone that is merely busy (reclaiming page cache, writing swapped pages) sits below the enter mark; the exit mark, plus some RAM actually free
//                          again, is what lets a cache that gave RAM back take it again instead of entering pressure a second time at once
//   shrink 25 %            an eighth back is a change of a few hundred MiB at these sizes; a cache that is genuinely in the way of the system is worth that, and
//                          below 25 % the system is reclaiming what it can and taking the cache's working set away costs more stall than it saves
// The measured PSI of the phone sets these (the `image cache pressure` diagnostic line); they are env-tunable (DM_VK_IMG_PSI_HOLD / _EASE / _SHRINK, percent)
#define VKTL_PSI_HOLD 10.0
#define VKTL_PSI_EASE 3.0
#define VKTL_PSI_SHRINK 25.0
enum { VKTL_PSI_STEP = 8 };          // give back at most an eighth of what is not the working set in one update

// The switches: DM_VK_IMG_RESERVE_MB picks the RAM reserve's rule, DM_VK_IMG_PSI the pressure policy, and the three marks the policy's thresholds
typedef struct { int mb; int psi; double hold, ease, shrink; int saver; } vktl_cfg;   // saver: DM_VK_RAM_SAVER (Game settings > RAM saver: 1; Strong: 2), below
static inline vktl_cfg vktl_cfg_default(void) { vktl_cfg c = {0, 1, VKTL_PSI_HOLD, VKTL_PSI_EASE, VKTL_PSI_SHRINK, 0}; return c; }
// The values an env switch gave, made safe: a mark that is not a finite positive percent, or an ease mark at or above the hold mark, would press and ease on the same
// reading and flap the cache at every update, so the default fills in for it (the thrashed cache is worse than the mark the player asked for). DM_VK_IMG_PSI has two
// policies, 0 and 1, and anything else is the default's
static inline int vktl_mark_ok(double v) { return v > 0.0 && v < 1e9; }   // (NaN and infinity fail both comparisons)
static inline vktl_cfg vktl_cfg_check(vktl_cfg c) {
    if (c.psi != 0 && c.psi != 1) c.psi = 1;
    if (!vktl_mark_ok(c.hold)) c.hold = VKTL_PSI_HOLD;
    if (!vktl_mark_ok(c.ease)) c.ease = VKTL_PSI_EASE;
    if (!vktl_mark_ok(c.shrink)) c.shrink = VKTL_PSI_SHRINK;
    if (c.ease >= c.hold) { c.hold = VKTL_PSI_HOLD; c.ease = VKTL_PSI_EASE; }
    return c;
}

static inline uint64_t vktl_sub(uint64_t a, uint64_t b) { return a > b ? a - b : 0; }
// What RAM keeps free for the game's own growth, the rest of the process and the system.
//   DM_VK_IMG_RESERVE_MB > 0   that many MiB
//   DM_VK_IMG_RESERVE_MB = 0   adaptive (the default): a 32nd, at least 512 MiB, and an eighth on a device of 12 GB or less while the system stalls on memory
//                              (pressed, vktl_psi_update). The eighth is the protection the 12 GB class needs from lmkd; while the system is not stalling it costs the
//                              cache nothing, and a cache made to give back an eighth of a 12 GB phone's RAM to a reserve nothing was asking for evicts and re-uploads the
//                              scene's textures instead (the regression this rule fixes)
// The small reserve is right on purpose: Android keeps MemAvailable low while it has cached apps and compressed swap to give (Mario Kart World runs at 0.7-1 GB of
// it on a 16 GB phone), so a larger reserve would put a game that fits over the limit. With DM_VK_IMG_PSI=0 nothing tells the reserve when the system stalls, so the
// eighth is permanent on that class, as it was before this rule: turning the pressure term off gives the build before it, not a third shape
static inline uint64_t vktl_reserve(uint64_t mem_total, const vktl_cfg *c, int pressed) {
    uint64_t small = mem_total / 32; if (small < 512 * VKTL_MIB) small = 512 * VKTL_MIB;
    if (c->mb > 0) return (uint64_t)c->mb << 20;
    // RAM saver (DM_VK_RAM_SAVER) does NOT change the reserve: a permanent eighth took the cache's headroom on a phone whose MemAvailable is low by design (Android keeps cached apps
    // and zram: 2 GiB of 15 on the test phone), so the limit fell to the images the cache already held and the scene thrashed (OoT castle, 0.1-0.4 fps). The saver's protection
    // is the ceiling (vktl_saver_cap), soft textures and the pressure rule above, which raises the eighth while the system really stalls
    // With the pressure term off, the rule that was there before this one, verbatim: the eighth on the class with no floor on it (a 3 GiB device kept 384 MiB)
    if (!c->psi) return mem_total && mem_total <= VKTL_12GB ? mem_total / 8 : small;
    // What keeps lmkd away where the game itself needs nearly all the RAM the system leaves (Ocarina of Time on an Odin 2 Portal, 11 GiB: the images grew to 3.2 GiB
    // without one prune while MemAvailable stayed above 512 MiB, and lmkd killed the game)
    if (pressed && mem_total && mem_total <= VKTL_12GB) { uint64_t big = mem_total / 8; if (big > small) return big; }
    return small;
}

typedef struct { int pressed; } vktl_psi;   // carried between limit updates: the hysteresis' state
// Enter pressure at hold; leave it under ease, and only with some RAM actually free again (the reserve in force plus 256 MiB), so a cache that gave RAM back is not eased
// into a system that has none. The band between the two marks is what damps the cycle: some avg10 is a 10 s average, so leaving it takes tens of seconds and the cache's own
// regrowth has that long to prove it is harmless. psi < 0 (not known) holds the state it had
static inline int vktl_psi_update(vktl_psi *s, const vktl_cfg *c, double psi, uint64_t mem_total, uint64_t mem_avail) {
    if (!c->psi) { s->pressed = 0; return 0; }
    if (psi < 0) return s->pressed;
    if (!s->pressed) { if (psi >= c->hold) s->pressed = 1; return s->pressed; }
    if (psi < c->ease && mem_avail >= vktl_reserve(mem_total, c, 0) + 256 * VKTL_MIB) s->pressed = 0;
    return s->pressed;
}
// The pressure term: past the shrink mark the cache gives back an eighth of what is not the working set at each update, so the images the scene is using (and would upload
// again at once) always stay. Growth needs no term of its own: entering pressure is what raises the reserve, which is the RAM rule's own cap on growth (vktl_reserve).
// Never under the floor
static inline uint64_t vktl_pressure_limit(uint64_t lim, const vktl_in *in, const vktl_cfg *c, int pressed) {
    if (!pressed || in->psi_some10 < c->shrink || in->img_bytes <= in->ws_bytes) return lim;
    uint64_t l = in->img_bytes - (in->img_bytes - in->ws_bytes) / VKTL_PSI_STEP;
    if (l < lim) lim = l;
    return lim < VKTL_FLOOR ? VKTL_FLOOR : lim;
}
// RAM saver's ceiling on the limit (DM_VK_RAM_SAVER): a quarter of MemTotal (2.7 GiB on 11 GiB, 6 GiB on 24 GiB), a sixth with Strong (DM_VK_RAM_SAVER=2: 1.8 GiB on 11 GiB),
// never under the working set (evicting that only uploads it again) or the floor. 0 = no ceiling (switch off, or MemTotal not known)
static inline uint64_t vktl_saver_cap(const vktl_cfg *c, uint64_t mem_total, uint64_t ws_bytes) {
    if (c->saver <= 0 || !mem_total) return 0;
    uint64_t cap = mem_total / (c->saver >= 2 ? 6 : 4);
    if (cap < ws_bytes) cap = ws_bytes;
    return cap < VKTL_FLOOR ? VKTL_FLOOR : cap;
}
// MemAvailable includes file cache. Discount sizeable guest pools before growing the image cache.
static inline int vktl_fb_counted(const vktl_in *in, const vktl_cfg *c) {
    return c->psi == 1 && in->mem_total && in->mem_avail && in->fb_bytes >= vktl_reserve(in->mem_total, c, 0);
}
enum { VKTL_FB_KEEP_FRAMES = 300 };
static inline int vktl_keep_recent(uint64_t cur, uint64_t last) {
    return last && cur >= last && cur - last <= VKTL_FB_KEEP_FRAMES;
}
// Minimum anti-thrash retention window (DM_VK_IMG_KEEP_FRAMES) for non-stale live images outside trims and memory pressure.
static inline int vktl_keep_min(uint64_t keep_frames, uint64_t cur_frame, uint64_t last_frame) {
    return keep_frames > (uint64_t)VKTL_WS_FRAMES && last_frame && cur_frame >= last_frame && cur_frame - last_frame <= keep_frames;
}
// The limit in bytes; floor when nothing is known
static inline uint64_t vktl_limit(const vktl_in *in, const vktl_cfg *c, int pressed) {
    uint64_t lim = UINT64_MAX;
    if (in->mem_total && in->mem_avail) {
        uint64_t reserve = vktl_reserve(in->mem_total, c, pressed);
        int backed = vktl_fb_counted(in, c);
        uint64_t avail = backed ? vktl_sub(in->mem_avail, in->fb_bytes) : in->mem_avail;
        uint64_t l = in->img_bytes + vktl_sub(avail, reserve);
        if (backed && avail < reserve) {
            uint64_t keep = in->recent_bytes > in->ws_bytes ? in->recent_bytes : in->ws_bytes;
            uint64_t give = (reserve - avail) / 2;
            uint64_t reclaimable = vktl_sub(in->img_bytes, keep);
            l -= give < reclaimable ? give : reclaimable;
        } else if (c->mb > 0 && c->saver >= 2 && c->psi == 1 && avail < reserve) {
            uint64_t give = vktl_sub(vktl_sub(in->img_bytes, in->ws_bytes), 256 * VKTL_MIB);
            uint64_t deficit = reserve - in->mem_avail;
            if (give > deficit) give = deficit;
            if (give > 128 * VKTL_MIB) give = 128 * VKTL_MIB;
            l -= give;
        }
        if (l < lim) lim = l;
    }
    if (in->heap_budget) {   // the budget is the process's whole share of the heap: what else uses it (guest RAM, buffers, other images) is not the cache's
        uint64_t other = vktl_sub(in->heap_usage, in->img_bytes);
        uint64_t l = vktl_sub(in->heap_budget - in->heap_budget / 16, other); if (l < lim) lim = l;
    } else if (in->heap_size) { uint64_t l = in->heap_size / 2; if (l < lim) lim = l; }   // (no budget: half the heap, which on a unified-memory phone is the RAM)
    if (lim == UINT64_MAX || lim < VKTL_FLOOR) lim = VKTL_FLOOR;
    { uint64_t cap = vktl_saver_cap(c, in->mem_total, in->ws_bytes); if (cap && lim > cap) lim = cap; }
    if (c->psi) lim = vktl_pressure_limit(lim, in, c, pressed);
    return lim;
}
// Prune down to this once over the limit. Under pressure no margin: the 16th exists so one new image does not start another prune, but while the cache holds at what
// it has, a 16th of it (a 2 GiB cache: 128 MiB) pruned at every new image is the thrash the hold was meant to avoid. Never under the working set.
// Both belong to the shipped policy (psi == 1) alone: with the pressure term off, the cache prunes with the margin the build before this rule had
static inline uint64_t vktl_target(uint64_t limit, uint64_t ws_bytes, const vktl_cfg *c, int pressed) {
    uint64_t t = c->psi == 1 && pressed ? limit : limit - limit / 16;
    if (c->mb > 0 && c->saver >= 2 && c->psi == 1 && limit > ws_bytes) {
        uint64_t spare = limit - ws_bytes;
        uint64_t keep = ws_bytes + (spare < 256 * VKTL_MIB ? spare : 256 * VKTL_MIB);
        if (t < keep) t = keep;
    }
    return ws_bytes > t ? ws_bytes : t;
}
// The bytes the shipped policy will not prune under: the floor, or the working set when that is larger (a scene over the floor keeps its own)
static inline uint64_t vktl_keep_bytes(uint64_t ws_bytes) { return ws_bytes > VKTL_FLOOR ? ws_bytes : VKTL_FLOOR; }
// A ceiling on the measured cache target, with room for the current working set.
static inline uint64_t vktl_target_ceiling(uint64_t limit, uint64_t ceiling, uint64_t ws_bytes) {
    if (!ceiling) return limit;
    uint64_t keep = vktl_keep_bytes(ws_bytes);
    if (ceiling < keep) ceiling = keep;
    return limit < ceiling ? limit : ceiling;
}
// Swap past half used (Hokkaido e39708c65: Samsung's low-memory killer closed Ocarina of Time in the foreground once less than 40 % of swap was free and RAM ran short):
// the limit comes down by what is used past half, never under the working set or the floor (vktl_keep_bytes), never up. Build 468's 13-minute run on the AYN Thor Max ended
// with 3 GB of its 4 GB swap used and the image cache pinned at 1024 MiB (2026-12-01). swap_total 0 = not known or no swap
static inline uint64_t vktl_swap_ceiling(uint64_t limit, uint64_t swap_total, uint64_t swap_free, uint64_t ws_bytes) {
    if (!swap_total || swap_free > swap_total) return limit;
    uint64_t used = swap_total - swap_free, half = swap_total / 2;
    if (used <= half) return limit;
    uint64_t c = vktl_sub(limit, used - half), keep = vktl_keep_bytes(ws_bytes);
    if (c < keep) c = keep;
    return c < limit ? c : limit;
}
// Skip the 50 % swap ceiling when MemAvailable stays comfortably above min_avail (DM_VK_IMG_SWAP_AVAIL_MB),
// swap is still under 80 % used, and memory PSI is calm (< 5 %) so lazy Android ZRAM paging does not collapse the cache.
static inline int vktl_swap_skip(uint64_t mem_avail, uint64_t min_avail, uint64_t swap_total, uint64_t swap_free, double psi_some10) {
    if (!min_avail || !mem_avail || mem_avail < min_avail) return 0;
    if (swap_total && swap_free <= swap_total && swap_total - swap_free > swap_total - swap_total / 5) return 0;
    if (psi_some10 >= 5.0) return 0;
    return 1;
}
// Whether this image is the working set (`cur_frame - last_frame` within VKTL_WS_FRAMES: evicting one of those makes the next frames upload it again, which is the churn
// the policy exists to prevent)
static inline int vktl_keep_ws(uint64_t cur_frame, uint64_t last_frame) {
    return last_frame && cur_frame >= last_frame && cur_frame - last_frame <= (uint64_t)VKTL_WS_FRAMES;
}
// Apply the age check under either limit. A fixed byte target can be exceeded
// by images the scene is using. Dropping those images makes it upload them again.
static inline int vktl_skip_ws(const vktl_cfg *c, uint64_t cur_frame, uint64_t last_frame) {
    return c->psi == 1 && vktl_keep_ws(cur_frame, last_frame);
}
// Under an Android memory warning (vka_tex.c, vka_mem_trim_active) the limit comes down to what the scene used in the last `window` frames (DM_VK_MEM_TRIM_FRAMES, default
// VKTL_TRIM_FRAMES) plus 64 MiB, and no image used within them is evicted, a pinned limit (DM_VK_IMG_LIMIT_MB) or not. Before build 449 the floor was the 8-frame working set
// and a pinned limit kept nothing but the last 2 frames: a game that streams textures back every few frames (Ocarina of Time in Hyrule Field, build 448) had 4,500 images
// (2.3 GB) made and 4,000 evicted in 8 s while its images stayed over the lowered limit (docs/reference/memory.md "A memory warning made the texture cache evict and remake
// the scene's images (Android)"). 0 or less: VKTL_WS_FRAMES
enum { VKTL_TRIM_FRAMES = 90 };
static inline uint64_t vktl_trim_window(int env) { return env > 0 ? (uint64_t)env : (uint64_t)VKTL_TRIM_FRAMES; }
static inline int vktl_trim_keep(uint64_t window, uint64_t cur_frame, uint64_t last_frame) {
    if (window < (uint64_t)VKTL_WS_FRAMES) window = VKTL_WS_FRAMES;
    return last_frame && cur_frame >= last_frame && cur_frame - last_frame <= window;
}
// Ignore false-positive Android onTrimMemory(10/15) warnings when MemAvailable is comfortably above min_avail
// (DM_VK_MEM_TRIM_AVAIL_MB), system swap is under 75 % used, and memory PSI is calm (< 5 %).
static inline int vktl_trim_ignore(uint64_t mem_avail, uint64_t min_avail, uint64_t swap_total, uint64_t swap_free, double psi_some10) {
    if (!min_avail || !mem_avail || mem_avail < min_avail) return 0;
    if (swap_total && swap_free <= swap_total && swap_total - swap_free > swap_total - swap_total / 4) return 0;
    if (psi_some10 >= 5.0) return 0;
    return 1;
}
// Never let an Android memory warning wipe the texture cache below VKTL_FLOOR (512 MiB)
// during a brief menu or area-transition screen where the 90-frame working set shrinks momentarily.
static inline uint64_t vktl_trim_floor(uint64_t ws_used) {
    uint64_t f = ws_used + (64ull << 20);
    return f < VKTL_FLOOR ? VKTL_FLOOR : f;
}
// Whether taking evict_bytes out would leave less than what the policy keeps (an eviction is whole images, so one can cross the working set or the floor)
static inline int vktl_guard_ws(const vktl_cfg *c, int pinned, uint64_t total_bytes, uint64_t evict_bytes, uint64_t ws_bytes) {
    return c->psi == 1 && !pinned && vktl_sub(total_bytes, evict_bytes) < vktl_keep_bytes(ws_bytes);
}
// A prune spread over frames (DM_VK_PRUNE_MS: a budget of replay-thread time a frame gives to evictions). A miss prunes when the cache is over its limit, or when the
// last prune ran out of its frame's budget (more) before the cache was down to its target (vktl_target's value, given by the caller)
static inline int vktl_prune_due(uint64_t total, uint64_t limit, uint64_t target, int more) { return limit && (total > limit || (more && total > target)); }
// Critical memory pressure and the frame that creates a large render target can
// reclaim immediately. A lower cache target alone can persist for many frames.
static inline uint64_t vktl_prune_budget_ns(int ms, int critical, int new_target) {
    return ms > 0 && !critical && !new_target ? (uint64_t)ms * 1000000ull : 0;
}
// DM_VK_IMG_LOW_MS: the budget of the two sweeps (ms) while memory is short, under VKTL_LOW_AVAIL free. A game that leaves targets behind as fast as the everyday budget lets
// them go (Splatoon Raiders in raids) held 3.8 GiB of images on a 12 GB phone, with 600 MiB free
#define VKTL_LOW_AVAIL (2048 * VKTL_MIB)
static inline int vktl_low_ms(int ms, int low_ms, uint64_t mem_avail) { return ms > 0 && low_ms > ms && mem_avail && mem_avail < VKTL_LOW_AVAIL ? low_ms : ms; }
// The same budget with memory nearly out (DM_VK_IMG_EMERG_MB, avail under it): a budget per frame frees nothing once a frame takes a second. An 8 GB AYN Thor at 4-11 MiB
// available kept 600 MiB over its limit, 250 of them dead, for its last 20 s at 1 fps, 20 images a check, until Android closed it (2.0.836, a tester's report, 2026-12-27).
// Under half of it a frame gives up to 250 ms, once, instead; between, 10 ms
static inline uint64_t vktl_emerg_budget_ns(uint64_t budget_ns, uint64_t mem_avail, uint64_t emerg) {
    if (!budget_ns || !emerg || !mem_avail || mem_avail >= emerg) return budget_ns;
    uint64_t b = mem_avail < emerg / 2 ? 250000000ull : 10000000ull;
    return b > budget_ns ? b : budget_ns;
}
// The order superseded images go in under a budget: the largest first, so a frame's time frees the most memory; of the same size the longest unused
static inline int vktl_order_dead(uint64_t bytes_a, uint64_t last_a, uint64_t bytes_b, uint64_t last_b) {
    if (bytes_a != bytes_b) return bytes_a > bytes_b ? -1 : 1;
    return (last_a > last_b) - (last_a < last_b);
}
// Check after each candidate beyond the first two. Considering two lets a
// prune shrink the cache even when one new image arrives each frame.
static inline int vktl_budget_spent(uint64_t budget_ns, int k, uint64_t spent_ns) { return budget_ns && k >= 2 && spent_ns >= budget_ns; }

// Whether an image may be evicted now: not held from outside the recording thread, not a playing video's, its last submission done, unused for VKTL_KEEP_FRAMES frames.
// An image whose content is the GPU's (gpu_owned: rendered, copied or computed into) is never a candidate: its storage holds what the CPU last wrote, not what the GPU made,
// so a texture made again for it starts empty and stays wrong until the game renders it again (a shadow or a menu background drawn once; docs/reference/rendering.md
// "A GPU-written image evicted and made again empty"). Only with allow_gpu (the policy is pressed past its shrink mark, where lmkd would end the game) and after
// VKTL_GPU_FRAMES unused frames. last_frame 0 = never used (kept: it was just made)
static inline int vktl_evictable(uint64_t cur_frame, uint64_t last_frame, int holds, int gpu_owned, int video_playing, int fence_pending, int allow_gpu) {
    if (holds || video_playing || fence_pending || !last_frame || cur_frame <= last_frame) return 0;
    if (gpu_owned) return allow_gpu && cur_frame - last_frame >= (uint64_t)VKTL_GPU_FRAMES;
    return cur_frame - last_frame >= (uint64_t)VKTL_KEEP_FRAMES;
}
// A GPU-only target is a pressure-eviction candidate only if it was written repeatedly
// and sampled near its last write. A map drawn once has no recoverable copy in guest memory.
static inline int vktl_gpu_redrawn(uint64_t last, uint64_t write, uint64_t previous, uint64_t interval) {
    return previous && write > previous && write - previous <= interval &&
        (last <= write || last - write <= interval);
}
// Open GPU-written target eviction (still subject to vktl_gpu_redrawn when DM_VK_IMG_GPU_REDRAWN=1)
// when PSI crosses the shrink threshold, or when MemAvailable drops below gpu_avail (DM_VK_IMG_GPU_AVAIL_MB).
static inline int vktl_gpu_allow(const vktl_cfg *c, int pressed, double psi_some10, uint64_t mem_avail, uint64_t gpu_avail) {
    if (c->psi == 1 && pressed && psi_some10 >= c->shrink) return 1;
    return gpu_avail && mem_avail && mem_avail < gpu_avail;
}
// Two GPU-written images over overlapping guest storage (vka_tex.c gpu_stale_scan): the one written earlier is stale when the other's write came after its own and it was
// not used since (wr: the frame of each one's last GPU write, used: the earlier one's last use). 1 = image a is the stale one, 2 = image b, 0 = neither
static inline int vktl_gpu_stale(uint64_t wr_a, uint64_t used_a, uint64_t wr_b, uint64_t used_b) {
    if (wr_a < wr_b) return used_a < wr_b ? 1 : 0;
    if (wr_b < wr_a) return used_b < wr_a ? 2 : 0;
    return 0;
}
// Whether the newer image's storage [n, n + nsize) covers the older one's [o, o + osize) whole (build 493): only then does the memory hold the newer image's bytes all over
// the older one. A newer image over part of it (a page, a tile or a layer of a larger GPU-written image: Ocarina of Time's ground texture pages) leaves the rest of the older
// image's content in that image alone, and evicting it made it again from the storage with whatever was there: the ground drawn as a grid of wrong cells
static inline int vktl_covers(uint64_t n, uint64_t nsize, uint64_t o, uint64_t osize) { return n <= o && n + nsize >= o + osize; }
// Whether an already-stale GPU-written image (overwritten whole by a newer GPU write and unused since)
// may be evicted immediately: not held, not a playing video, not touched on the current frame, and its last GPU fence done.
static inline int vktl_stale_evictable(uint64_t cur_frame, uint64_t last_frame, int holds, int video_playing, int fence_pending) {
    return !holds && !video_playing && !fence_pending && last_frame && cur_frame > last_frame;
}
// A block-linear clear covers a contiguous prefix only through its complete block rows; padding between columns or after the last row is not written (ported from
// Banana Native 2c0a99c3, GPL): padded widths are refused and only complete block rows count, even at level 0
static inline uint64_t vktl_clear_bytes(uint32_t row, uint32_t rows, uint32_t gobs, unsigned th) {
    if (!row || row != (uint64_t)gobs * 64 || th >= 29) return 0;
    uint32_t block = 8u << th;
    return (uint64_t)row * (rows - rows % block);
}
// Whether a clear of cleared bytes from the start of the same storage, in the same pool generation, covers an older image of old_size bytes
static inline int vktl_covered(uint64_t old_size, uint64_t cleared, uint64_t old_gen, uint64_t new_gen) {
    return old_gen && old_gen == new_gen && old_size && old_size <= cleared;
}
// Whether a GPU-written image is dead (ported from Peanuts Native 58ed3224, GPL): 0 = live, 1 = orphaned (the texture object it was made for no longer holds it), 2 = superseded
// (a newer image over the same storage was used after this one). Never before VKTL_GPU_FRAMES unused frames, while busy or before its last submission is done; last_frame 0 = kept
static inline int vktl_dead_kind(uint64_t cur_frame, uint64_t last_frame, int gpu_owned, int busy, int fence_pending, int newer_used, int owner_gone) {
    if (!gpu_owned || busy || fence_pending || !last_frame || cur_frame <= last_frame || cur_frame - last_frame < (uint64_t)VKTL_GPU_FRAMES) return 0;
    return newer_used ? 2 : owner_gone ? 1 : 0;
}
// Eviction order: images that can be uploaded again before GPU-only ones, then least recently used first (qsort-style: < 0 = a goes first)
static inline int vktl_order(int gpu_a, uint64_t last_a, int gpu_b, uint64_t last_b) {
    if (gpu_a != gpu_b) return gpu_a - gpu_b;
    return last_a < last_b ? -1 : last_a > last_b;
}
// Eviction order with stale GPU-written images prioritized first (their storage was already overwritten, so freeing them costs no re-upload)
static inline int vktl_order_stale(int stale_a, int gpu_a, uint64_t last_a, int stale_b, int gpu_b, uint64_t last_b) {
    if (stale_a != stale_b) return stale_b - stale_a;
    return vktl_order(gpu_a, last_a, gpu_b, last_b);
}

// /proc/pressure/memory's text into a percentage: the avg10 of the line that starts with key, or -1 when the buffer, the line or a figure the kernel does not give is not
// there. Free of stdio so the host test reads the real file's shape (and a kernel that gives only one line) as well as vka_tex.c does
static inline double vktl_psi_field(const char *b, const char *key) {
    if (!b) return -1;
    size_t k = 0; while (key[k]) k++;
    for (const char *s = b; (s = strstr(s, key)); s += k) {
        if (s != b && s[-1] != '\n') continue;   // ("notfull avg10=" is not "full avg10=")
        if (s[k] < '0' || s[k] > '9') continue;  // (the field's number starts here: strtod would skip a newline and borrow the next line's)
        char *end; double v = strtod(s + k, &end);
        if (end == s + k) continue;              // (no number at all: not known, not 0)
        if (*end && *end != ' ' && *end != '\n' && *end != '\r') continue;
        if (!(v >= 0.0) || v > 100.0) continue;  // (a NaN, an infinity or a figure no percentage reaches)
        return v;
    }
    return -1;
}
#define VKTL_PSI_SOME "some avg10="
#define VKTL_PSI_FULL "full avg10="
// ---------- Parked images (vka_tex.c "Parked images", DM_VK_IMG_PARK) ----------
// The rules below are Asterwake's (Link-248/asterwake 1.1.0, GPL, vka_texlimit.h; ported 2026-12-14), kept as they decide there:
// Whether a parked GPU-written image stays parked past DM_VK_IMG_PARK frames: one the game read more than keep frames after its last write, content it went on using long after
// drawing it, like Ocarina of Time's floor maps (drawn at the area load, read for minutes). Its content is nowhere else (on the console it is the storage)
static inline int vktl_park_keep(uint64_t last_frame, uint64_t wr_frame, uint64_t keep) { return wr_frame && last_frame > wr_frame + keep; }
// Whether a parked GPU-written image never read after its last write is kept all the same: drawn in at most VKTL_KEEP_FRAMES frames in a row (wr_run), at most
// VKTL_PARK_ONCE_MAX bytes, and the bytes already kept so (kept) plus its own within cap. Ocarina of Time paints the maps of its far terrain tiles at an area load (a paint and a
// mip pass, one or two frames) and lets their texture objects go at once; a new texture object over the same storage draws the floor later without painting it again. Let go,
// the map came back from its zero storage and the ground drew streaks (the road at Lon Lon Ranch). A target drawn every frame or a large one is not kept so; cap 0 = none
enum { VKTL_PARK_ONCE_MAX = 1 << 20 };
static inline int vktl_park_once_mb(int saver, int mb) { return mb <= 0 ? 0 : saver >= 2 && mb > 4 ? 4 : mb; }   // (RAM saver Strong: at most 4 MiB of them)
static inline int vktl_park_keep_once(uint64_t wr_frame, uint32_t wr_run, uint64_t bytes, uint64_t kept, uint64_t cap) {
    return wr_frame && wr_run && wr_run <= VKTL_KEEP_FRAMES && bytes && bytes <= VKTL_PARK_ONCE_MAX && bytes <= cap && kept <= cap - bytes;
}
// Whether a parked image goes now: after park_frames frames, or at once when parking is off. A kept one stays until its storage is reused by another image or its pool goes
static inline int vktl_park_expired(uint64_t cur, uint64_t parked, int park_frames, int keep) { return !park_frames || (!keep && cur - parked >= (uint64_t)park_frames); }
// Whether two storage ranges share a byte (a kept parked image goes when a new image is made over any of its storage)
static inline int vktl_ranges_overlap(uintptr_t a, uint64_t an, uintptr_t b, uint64_t bn) { return an && bn && a < b + bn && b < a + an; }
#endif
