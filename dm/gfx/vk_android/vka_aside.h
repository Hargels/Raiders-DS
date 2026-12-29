// SPDX-License-Identifier: GPL-3.0-or-later
// A pool's bytes set aside while its range is made anew (vka_mem.c place_own): its pages are moved (mremap: page table entries, no byte copied, no new page) and copied back
// by several threads. Before, one thread copied them aside into fresh pages and back again: 172 MiB at an area load took 372 ms (Ocarina of Time, AYN Thor Max).
// Each piece of the range lies in one mapping (the caller lists them after its last mprotect there: mremap refuses a range across two). A refused move leaves the reservation
// open at that piece (the kernel unmaps the target first), so that piece's bytes get pages elsewhere and the opening is never touched again: another thread may have it by then
#pragma once
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdint.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>
typedef struct { uintptr_t lo; size_t n; uint8_t *at; int away; } vkas_piece;   // at: where its bytes are, NULL for zeros (not readable, or not mapped); away: pages of its own
typedef struct { vkas_piece *p; int np; uint8_t *t; size_t n; } vkas_set;
enum { VKAS_CHUNK = 2 << 20, VKAS_HELPERS = 3 };
#define VKAS_ALIGN ((uintptr_t)2 << 20)
static void vkas_unmap(void *a, size_t n) { if (n) syscall(__NR_munmap, a, n); }
// Room for the range at the same place within 2 MiB (whole page tables move at once then). 1 = made
static int vkas_begin(vkas_set *s, uintptr_t lo, size_t n) {
    long r = syscall(__NR_mmap, NULL, n + VKAS_ALIGN, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); if (r == -1) return 0;
    uintptr_t b = (uintptr_t)r, a = (b & ~(VKAS_ALIGN - 1)) + (lo & (VKAS_ALIGN - 1)); if (a < b) a += VKAS_ALIGN;
    vkas_unmap((void *)b, a - b); vkas_unmap((void *)(a + n), b + VKAS_ALIGN - a);
    s->t = (uint8_t *)a; s->n = n; return 1;
}
static void vkas_end(vkas_set *s) {   // all but the openings that refused moves left
    size_t at = 0; uintptr_t lo = s->np ? s->p[0].lo : 0;
    for (int i = 0; i < s->np; i++) if (s->p[i].away) { size_t o = s->p[i].lo - lo; vkas_unmap(s->t + at, o - at); at = o + s->p[i].n; if (s->p[i].at) vkas_unmap(s->p[i].at, s->p[i].n); }
    vkas_unmap(s->t + at, s->n - at);
}
// The pieces (end to end from lo; at non-NULL = readable) moved aside. The bytes moved, -1 = no pages for a refused piece: np is then the pieces up to it, it and what follows are
// still where they were, and the caller puts the ones before back
static int64_t vkas_aside(vkas_set *s) {
    int64_t moved = 0; uintptr_t lo = s->p[0].lo;
    for (int i = 0; i < s->np; i++) {
        vkas_piece *p = &s->p[i]; if (!p->at) continue;
        uint8_t *to = s->t + (p->lo - lo);
        if (syscall(__NR_mremap, p->lo, p->n, p->n, MREMAP_MAYMOVE | MREMAP_FIXED, to) == (long)to) { p->at = to; moved += (int64_t)p->n; continue; }
        long r = syscall(__NR_mmap, NULL, p->n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (r == -1) { p->away = 1; p->at = NULL; s->np = i + 1; return -1; }
        memcpy((void *)r, (const void *)p->lo, p->n); p->at = (uint8_t *)r; p->away = 1;
    }
    return moved;
}
typedef struct { const vkas_set *s; _Atomic size_t next; } vkas_job;
static void *vkas_run(void *v) {   // chunks of the range, each by whoever comes first
    vkas_job *j = v; const vkas_set *s = j->s; uintptr_t lo = s->p[0].lo;
    for (;;) {
        size_t a = atomic_fetch_add(&j->next, VKAS_CHUNK), e = a + VKAS_CHUNK; if (a >= s->n) return NULL;
        if (e > s->n) e = s->n;
        int x = 0, z = s->np - 1; while (x < z) { int m = (x + z + 1) / 2; if (s->p[m].lo - lo <= a) x = m; else z = m - 1; }
        for (; x < s->np && s->p[x].lo - lo < e; x++) {
            size_t o = s->p[x].lo - lo, u = o > a ? o : a, w = o + s->p[x].n < e ? o + s->p[x].n : e; if (u >= w) continue;
            if (s->p[x].at) memcpy((void *)(lo + u), s->p[x].at + (u - o), w - u); else memset((void *)(lo + u), 0, w - u);
        }
    }
}
static void *vkas_helper(void *v) {
#if defined(__linux__)
    cpu_set_t c; CPU_ZERO(&c); for (int i = 0; i < 16; i++) CPU_SET(i, &c);
    sched_setaffinity(0, sizeof c, &c);   // (made by a game thread: it would keep that thread's one core)
#endif
    return vkas_run(v);
}
static int vkas_back(const vkas_set *s, int helpers) {   // the range is mapped again, read-write: the bytes copied in. The helpers that ran
    vkas_job j = {.s = s}; pthread_t th[VKAS_HELPERS]; int n = 0, most = (int)(s->n / VKAS_CHUNK) - 1;
    if (helpers > VKAS_HELPERS) helpers = VKAS_HELPERS;
    if (helpers > most) helpers = most;
    sigset_t all, old; sigfillset(&all); pthread_sigmask(SIG_SETMASK, &all, &old);
    while (n < helpers && !pthread_create(&th[n], NULL, vkas_helper, &j)) n++;
    pthread_sigmask(SIG_SETMASK, &old, NULL);
    vkas_run(&j);
    for (int i = 0; i < n; i++) pthread_join(th[i], NULL);
    return n;
}
