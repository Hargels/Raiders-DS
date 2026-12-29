// Page protections kept since one read of the maps text (dm/gfx/vk_android/vka_protlay.h, DM_VK_MAPS_KEEP): changes over a base, against a plain model page by page
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../../gfx/vk_android/vka_protlay.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
enum { NP = 256 }; static const uintptr_t LO = 0x80000000u;
static int m_base[NP], m_now[NP], m_ask[NP];   // prot by page (-1 unmapped)
static int runs_of(const int *m, uintptr_t lo, uintptr_t hi, vkpl_run *out, int max) {
    int n = 0; for (uintptr_t a = lo; a < hi; a += 4096) if ((n = vkpl_add(out, n, max, a, a + 4096, m[(a - LO) >> 12])) < 0) return 0;
    return n;
}
static int base(uintptr_t lo, uintptr_t hi, vkpl_run *out, int max) { return runs_of(m_base, lo, hi, out, max); }
static _Atomic uint8_t bytes[NP + 1];

int main(void) {
    srand(7);
    for (int round = 0; round < 400; round++) {
        uintptr_t kp = round & 1 ? 16384 : 4096;   // the kernel's page
        vkpl o = {.lo = LO, .hi = LO + NP * 4096ull, .pg = kp}; memset((void *)bytes, 0, sizeof bytes);
        static const int pr[] = {0, 1, 3, 3, 3, -1}; int run = 0, v = 3;
        for (int i = 0; i < NP; i++) { if (!run) { run = 4 * (1 + rand() % 12); v = pr[rand() % 6]; } run--; m_base[i] = m_now[i] = v; m_ask[i] = 0; }
        vkpl_set(&o, LO, 4096, 1);   // before the bytes are there: nothing, no crash
        atomic_store(&o.b, bytes);
        for (int step = 0; step < 200; step++) {
            int a = rand() % NP, n = 1 + rand() % 20, k = rand() % 10; uintptr_t at = LO + (uintptr_t)a * 4096 + (uintptr_t)(rand() % 3) * 100; size_t len = (size_t)n * 4096 - (size_t)(rand() % 4000);
            int w = k < 7 ? pr[rand() % 5] : k == 7 ? -1 : -2;
            vkpl_set(&o, at, len, w == -2 ? VKPL_ASK : w < 0 ? VKPL_NONE : 1 + w);
            uintptr_t s = at & ~(kp - 1), e = (at + len + kp - 1) & ~(kp - 1);
            for (uintptr_t x = s; x < e; x += 4096) if (x < o.hi) { int i = (int)((x - LO) >> 12); m_ask[i] = w == -2; m_now[i] = w == -2 ? pr[rand() % 6] : w; }
            int q = rand() % NP, z = q + 1 + rand() % (NP - q); uintptr_t lo = LO + (uintptr_t)q * 4096, hi = LO + (uintptr_t)z * 4096;
            vkpl_run got[64], want[64]; int ask, ng = vkpl_runs(&o, lo, hi, got, 64, base, &ask), any = 0; for (int i = q; i < z; i++) any |= m_ask[i];
            int nw = runs_of(m_now, lo, hi, want, 64);
            CHECK(ask == any || !nw || !ng, "round %d step %d: ask %d, want %d", round, step, ask, any);
            if (ask) { CHECK(!ng, "runs with a page to be asked"); if (nw) { vkpl_told(&o, want, nw); for (int i = q; i < z; i++) m_ask[i] = 0; ng = vkpl_runs(&o, lo, hi, got, 64, base, &ask); CHECK(!ask, "asked twice"); } }
            if (!any || nw) { CHECK(ng == nw, "round %d step %d: %d runs, want %d", round, step, ng, nw); for (int i = 0; i < ng && i < nw; i++) CHECK(got[i].lo == want[i].lo && got[i].hi == want[i].hi && got[i].prot == want[i].prot, "round %d step %d run %d differs", round, step, i); }
        }
        // outside the block: nothing written, and asked
        vkpl_set(&o, LO - 0x100000, 0x1000, 1); vkpl_set(&o, o.hi, 0x1000, 1); CHECK(!atomic_load(&bytes[NP]), "written past the end");
        vkpl_run r[4]; int ask; CHECK(!vkpl_runs(&o, LO - 4096, LO + 4096, r, 4, base, &ask) && ask, "a range outside answers");
    }
    printf(fails ? "t_android_protlay: %d FAILED\n" : "t_android_protlay: ok\n", fails); return fails != 0;
}
