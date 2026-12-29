// The guest block's page protections as this library changed them, over one read of /proc/self/maps (DM_VK_MAPS_KEEP, vka_mem.c prot_runs). One byte a page: 0 = not changed since
// the read, 1 + rwx, VKPL_NONE = unmapped, VKPL_ASK = changed in a way not known (the text says). A change is written after its system call, so a page's byte is its newest
// state, whether the read began before it or after; the read stands for the pages with 0 for the whole run. Before this a snapshot was read again whenever a 256 KiB block of the
// asked range had changed: with 25,000-30,000 mappings each read took about 20 ms, 870 of them in 12 minutes of Ocarina of Time (17 s; frames of 40-70 ms with one pool of
// a few KB placed in them). Atomics and plain memory only: the dirty tracker changes protections in its fault handler. Changes of one page never overlap (nvn_dirty.c: the page
// is BUSY meanwhile). Plain C, tested on the host (dm/host/tests/t_android_protlay.c)
#pragma once
#include <stddef.h>
#include <stdint.h>
#include <stdatomic.h>
enum { VKPL_NONE = 9, VKPL_ASK = 10 };
typedef struct { uintptr_t lo, hi; int prot; } vkpl_run;   // prot: rwx, -1 unmapped, -2 (inside this file) to be asked
typedef struct { _Atomic(_Atomic uint8_t *) b; uintptr_t lo, hi, pg; } vkpl;   // b: one byte a page of [lo, hi); pg: the kernel's page size (changes cover whole pages of it)
static inline void vkpl_set(vkpl *o, uintptr_t a, size_t n, int v) {
    _Atomic uint8_t *b = atomic_load_explicit(&o->b, memory_order_acquire); if (!b || !n) return;
    uintptr_t s = a & ~(o->pg - 1), e = (a + n + o->pg - 1) & ~(o->pg - 1); if (s < o->lo) s = o->lo; if (e > o->hi) e = o->hi; if (s >= e) return;
    for (uintptr_t i = (s - o->lo) >> 12, z = (e - o->lo) >> 12; i < z; i++) atomic_store_explicit(&b[i], (uint8_t)v, memory_order_release);
}
static inline int vkpl_add(vkpl_run *out, int n, int max, uintptr_t lo, uintptr_t hi, int prot) {   // one more run, joined to the last; -1 = more than max
    if (lo >= hi) return n;
    if (n && out[n - 1].hi == lo && out[n - 1].prot == prot) { out[n - 1].hi = hi; return n; }
    if (n == max) return -1;
    out[n] = (vkpl_run){lo, hi, prot}; return n + 1;
}
// [lo, hi) (whole pages): the changed pages by their bytes, the others by base (its runs over a range, 0 = more than max). The runs, 0 = more than max; *ask = 1 when a page has to be asked
typedef int (*vkpl_base)(uintptr_t lo, uintptr_t hi, vkpl_run *out, int max);
static inline int vkpl_runs(vkpl *o, uintptr_t lo, uintptr_t hi, vkpl_run *out, int max, vkpl_base base, int *ask) {
    _Atomic uint8_t *b = atomic_load_explicit(&o->b, memory_order_acquire); int n = 0; *ask = 0; if (!b || lo < o->lo || hi > o->hi) { *ask = 1; return 0; }
    uintptr_t i = (lo - o->lo) >> 12, z = (hi - o->lo + 4095) >> 12;
    while (i < z) {
        uint8_t v = atomic_load_explicit(&b[i], memory_order_acquire); uintptr_t j = i + 1; while (j < z && atomic_load_explicit(&b[j], memory_order_acquire) == v) j++;
        uintptr_t a = o->lo + (i << 12), e = o->lo + (j << 12); if (a < lo) a = lo; if (e > hi) e = hi;
        if (v == VKPL_ASK) { *ask = 1; return 0; }
        if (v) { if ((n = vkpl_add(out, n, max, a, e, v == VKPL_NONE ? -1 : v - 1)) < 0) return 0; }
        else { vkpl_run r[64]; int k = base(a, e, r, 64); if (!k) return 0; for (int q = 0; q < k; q++) if ((n = vkpl_add(out, n, max, r[q].lo, r[q].hi, r[q].prot)) < 0) return 0; }
        i = j;
    }
    return n;
}
// What the text said of a range that had to be asked: kept for its pages still marked so (one changed meanwhile has its own byte by now)
static inline void vkpl_told(vkpl *o, const vkpl_run *r, int n) {
    _Atomic uint8_t *b = atomic_load_explicit(&o->b, memory_order_acquire); if (!b) return;
    for (int k = 0; k < n; k++) for (uintptr_t a = r[k].lo; a < r[k].hi; a += 4096) if (a >= o->lo && a < o->hi) { uint8_t w = VKPL_ASK; atomic_compare_exchange_strong(&b[(a - o->lo) >> 12], &w, (uint8_t)(r[k].prot < 0 ? VKPL_NONE : 1 + (r[k].prot & 7))); }
}
