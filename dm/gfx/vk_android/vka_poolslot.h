// What each slot of the pool tables holds (vka_tex.c "What each slot of the pool tables holds"): a slot is written only when the view it would get differs from the one it
// holds, judged by the view handle and its image's serial (a view handle may be reused once its image is gone; a serial never is). Pure C, no Vulkan: the unit test
// dm/host/tests/t_android_poolslot.c checks it
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include <string.h>

typedef struct { const void *v; uint64_t serial; } vkps_ent;
typedef struct { vkps_ent *e; uint32_t n; uint64_t writes, changes; } vkps;   // one table (a binding of the pool set)

// A descriptor prepared from an old registration must not be published,
// including when the texture serial is reused with a different view.
static inline int vkps_current(uint32_t prepared, uint32_t registered) { return prepared == registered; }

// Slot id will hold view v of the image with serial: 1 = write it (another view than it holds, or nothing known), 0 = it holds that view already. *old: the view it held
// (NULL: none known); a write over a known view counts as a change (a slot rewritten under parts that may read it)
static inline int vkps_put(vkps *t, uint32_t id, const void *v, uint64_t serial, const void **old) {
    if (old) *old = NULL;
    if (!v) return 0;
    if (id >= t->n) {
        uint32_t n = t->n ? t->n : 1024; while (n <= id) n *= 2;
        vkps_ent *a = realloc(t->e, (size_t)n * sizeof *a); if (!a) return 1;
        memset(a + t->n, 0, (size_t)(n - t->n) * sizeof *a); t->e = a; t->n = n;
    }
    vkps_ent *s = &t->e[id];
    if (s->v == v && s->serial == serial) return 0;
    if (old) *old = s->v;
    if (s->v) t->changes++;
    s->v = v; s->serial = serial; t->writes++;
    return 1;
}
// The serial of the image slot id names (0: the null view, or nothing written yet)
static inline uint64_t vkps_serial(const vkps *t, uint32_t id) { return id < t->n ? t->e[id].serial : 0; }
// A slot that names an image is about to name another one (a texture ID registered again with a new texture). Every part already handed to the GPU reads the slot when it
// runs, not when it was recorded, so a part older than the one that holds the new image's first content would sample it before that content. 1 = put the write off until
// such parts are done (fence first - 1). old, serial: the slot's image and the new one (0: the null view); first: the fence of the part that holds the new image's first
// content (0: not known); done: the newest fence done. A slot that held the null view, or gets it, is written at once: it read 0 before or reads 0 after.
// (vkps_serial and vkps_late are Asterwake's, Link-248/asterwake, GPL; ported 2026-12-14)
static inline int vkps_late(uint64_t old, uint64_t serial, uint64_t first, uint64_t done) { return old && serial && old != serial && first && done + 1 < first; }
// Slot id is given the null descriptor: 1 = write it, 0 = it named no image
static inline int vkps_clear(vkps *t, uint32_t id) {
    if (id >= t->n || !t->e[id].v) return 0;
    t->e[id].v = NULL; t->e[id].serial = 0; t->writes++; t->changes++; return 1;
}
// Which of n images (their serials, ascending) a slot of the table still names: hit[i] = 1, or 2 when a shader read one of those slots at frame fresh or later (last: per
// slot, the frame of its last reported read; NULL: not known, 1). A small bitmap of the serials' low bits turns most slots away at one look
static inline int vkps_find(const uint64_t *ser, int n, uint64_t s) {   // the first place of s in the ascending list, or -1
    int lo = 0, hi = n - 1;
    if (n <= 0) return -1;
    while (lo < hi) { int m = (lo + hi) / 2; if (ser[m] < s) lo = m + 1; else hi = m; }
    return ser[lo] == s ? lo : -1;
}
static inline int vkps_named(const vkps *t, const uint64_t *ser, int n, uint8_t *hit, const uint32_t *last, uint32_t fresh) {
    if (n <= 0 || !t->e) return 0;
    uint64_t bm[1024] = {0}; int found = 0;
    for (int i = 0; i < n; i++) bm[(ser[i] >> 6) & 1023] |= 1ull << (ser[i] & 63);
    for (uint32_t id = 0; id < t->n; id++) {
        uint64_t s = t->e[id].serial; if (!s || !((bm[(s >> 6) & 1023] >> (s & 63)) & 1)) continue;
        int k = vkps_find(ser, n, s); if (k >= 0) { found += !hit[k]; uint8_t h = last && last[id] && last[id] >= fresh ? 2 : 1; if (h > hit[k]) hit[k] = h; }
    }
    return found;
}
static inline void vkps_free(vkps *t) { free(t->e); memset(t, 0, sizeof *t); }
