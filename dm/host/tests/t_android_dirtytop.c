// The dirty tracker's newest generation per run of 64 pages (nvn_dirty.c top): nvn_dirty_since_span and nvn_dirty_bounds_since must answer as a look at every page's own
// generation does, through random protections, writes that fault, host writes, failed protections (GEN_UNPROT) and pools that go and come back over the same memory
#define _GNU_SOURCE
#define NVN_DIRTY_ALONE
#include <errno.h>
#include <signal.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <time.h>
#define LOG(...) do { } while (0)
typedef struct { uint32_t numer, denom; } plat_timebase_t;
static void plat_timebase(plat_timebase_t *t) { t->numer = t->denom = 1; }
static uint64_t plat_abs_time(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return (uint64_t)t.tv_sec * 1000000000ull + (uint64_t)t.tv_nsec; }
static void die(const char *f, ...) { (void)f; abort(); }
static int (*g_hook)(void *, int, void *); static void (*g_prep)(void *, size_t);
static void dm_fault_hook_register(int (*f)(void *, int, void *)) { g_hook = f; }
static void dm_fault_explain_register(void (*f)(void *)) { (void)f; }
static void dm_guest_write_prep_register(void (*f)(void *, size_t)) { g_prep = f; }
static int g_refuse;   // the next read-only protections that fail
static int t_mprotect(void *a, size_t n, int prot) { if (prot == PROT_READ && g_refuse > 0) { g_refuse--; errno = ENOMEM; return -1; } return mprotect(a, n, prot); }
#define mprotect t_mprotect
#include "../../gfx/nvn/nvn_dirty.c"
#undef mprotect
#define CHECK(x) do { if (!(x)) { fprintf(stderr, "t_android_dirtytop: line %d: %s\n", __LINE__, #x); exit(1); } } while (0)
static uint64_t rs = 88172645463325252ull;
static uint32_t rnd(uint32_t n) { rs ^= rs << 13; rs ^= rs >> 7; rs ^= rs << 17; return (uint32_t)(rs >> 20) % n; }
static void segv(int s, siginfo_t *i, void *c) { if (!g_hook(i->si_addr, 1, c)) { signal(s, SIG_DFL); raise(s); } }
// Every page looked at, as the tracker did before
static int plain(const range_t *r, const uint8_t *a, size_t n, uint64_t st, size_t *lo, size_t *hi) {
    *lo = 0; *hi = n; if (st < atomic_load(&r->born)) return 1;
    uintptr_t p = ((uintptr_t)a - r->base) >> g_shift, q = ((uintptr_t)a + n - 1 - r->base) >> g_shift, f = UINTPTR_MAX, l = 0;
    for (uintptr_t i = p; i <= q; i++) if (atomic_load(&r->gen[i]) > st) { if (f == UINTPTR_MAX) f = i; l = i; }
    if (f == UINTPTR_MAX) return 0;
    uintptr_t b0 = r->base + (f << g_shift), b1 = r->base + ((l + 1) << g_shift);
    *lo = b0 > (uintptr_t)a ? b0 - (uintptr_t)a : 0; *hi = b1 - (uintptr_t)a < n ? b1 - (uintptr_t)a : n; return 1;
}
int main(void) {
    enum { PAGES = 1000, TEX = 40 };
    size_t pg = (size_t)getpagesize(), size = PAGES * pg;
    uint8_t *m = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); CHECK(m != MAP_FAILED);
    struct sigaction sa = {0}; sa.sa_sigaction = segv; sa.sa_flags = SA_SIGINFO; sigaction(SIGSEGV, &sa, NULL);
    nvn_dirty_add_range(m, size);
    struct { uint8_t *a; size_t n; uint64_t st; } t[TEX]; uint64_t clean = 0, written = 0;
    for (int i = 0; i < TEX; i++) { t[i].n = 1 + rnd(200) * pg + rnd((uint32_t)pg); t[i].a = m + rnd((uint32_t)(size - t[i].n)); t[i].st = 0; }
    uint64_t at = nvn_dirty_changes_head(), named = 0, over = 0; static uintptr_t iv[64][2];
    for (int round = 0; round < 60000; round++) {
        int was[TEX]; for (int k = 0; k < TEX; k++) was[k] = nvn_dirty_since_span(NULL, t[k].a, t[k].n, t[k].st);
        int i = (int)rnd(TEX), what = (int)rnd(100);
        if (what < 30) { t[i].st = nvn_dirty_now(); if (!rnd(12)) g_refuse = 1; nvn_dirty_protect(t[i].a, t[i].n); g_refuse = 0; }
        else if (what < 42) *(volatile uint8_t *)(m + rnd((uint32_t)size)) = 1;
        else if (what < 46) { size_t n = 1 + rnd((uint32_t)(9 * pg)); uint8_t *a = m + rnd((uint32_t)(size - n)); g_prep(a, n); a[0] = 2; }
        else if (what == 46 && !rnd(60)) { nvn_dirty_remove_range(m); nvn_dirty_add_range(m, size); }
        // Every texture this step turned from clean to written lies over a range the tracker names (or it says to look at everything)
        if (rnd(4)) { int n = nvn_dirty_changes(&at, iv, 64); if (n < 0) over++; else for (int k = 0; k < TEX; k++) if (!was[k] && nvn_dirty_since_span(NULL, t[k].a, t[k].n, t[k].st)) {
            int hit = 0; for (int v = 0; v < n; v++) hit |= (uintptr_t)t[k].a < iv[v][1] && (uintptr_t)t[k].a + t[k].n > iv[v][0]; CHECK(hit); named++; } }
        range_t *r = find_span((uintptr_t)t[i].a, t[i].n); CHECK(r);
        size_t l0, h0, l1, h1; int w = plain(r, t[i].a, t[i].n, t[i].st, &l0, &h0);
        CHECK(nvn_dirty_since_span(rnd(2) ? r : NULL, t[i].a, t[i].n, t[i].st) == w);
        CHECK(nvn_dirty_bounds_since(r, t[i].a, t[i].n, t[i].st, &l1, &h1) == w); CHECK(!w || (l0 == l1 && h0 == h1));
        if (w) written++; else clean++;
    }
    CHECK(clean > 2000 && written > 2000 && named > 2000);
    for (int k = 0; k < 2000; k++) chg_note(1, 2);
    CHECK(nvn_dirty_changes(&at, iv, 64) == -1 && nvn_dirty_changes(&at, iv, 64) == 0);   // too many: everything, then nothing new
    chg_note(5, 9); CHECK(nvn_dirty_changes(&at, iv, 64) == 1 && iv[0][0] == 5 && iv[0][1] == 9);
    printf("t_android_dirtytop: %llu clean and %llu written answers, each as every page's own generation says\n", (unsigned long long)clean, (unsigned long long)written);
    return 0;
}
