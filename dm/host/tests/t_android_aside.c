// SPDX-License-Identifier: GPL-3.0-or-later
// A pool's bytes moved aside and copied back (vka_aside.h): every byte, over many mappings, unreadable and unmapped pieces, a refused move, and with helpers
#define _GNU_SOURCE
#include <stdio.h>
#include <stdlib.h>
#include "../../gfx/vk_android/vka_aside.h"
#define CK(c) do { if (!(c)) { printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c); exit(1); } } while (0)
static uint32_t rs = 7; static uint32_t rnd(void) { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static uint8_t *map(void *at, size_t n, int fixed) { void *p = mmap(at, n, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | (fixed ? MAP_FIXED : 0), -1, 0); CK(p != MAP_FAILED); return p; }
int main(void) {
    for (int round = 0; round < 60; round++) {
        size_t np = 1 + rnd() % 6000, n = np * 4096; uint8_t *b = map(NULL, n + 8192, 0) + 4096, *want = malloc(n);
        b[-1] = 0x5a; b[n] = 0xa5;
        for (size_t i = 0; i < n; i += 4) { uint32_t v = (i >> 12) % 5 == 3 ? 0 : rnd(); memcpy(b + i, &v, 4); }
        vkas_piece pc[64]; vkas_set s = {.p = pc}; size_t at = 0; int refuse = round % 3 == 2;
        while (at < n) {   // pieces: read-only, writable, not readable, not mapped
            size_t k = s.np == 63 ? n - at : (1 + rnd() % (np / 4 + 1)) * 4096; if (k > n - at) k = n - at;
            int kind = rnd() % 5; pc[s.np++] = (vkas_piece){(uintptr_t)b + at, k, kind < 3 ? b + at : NULL, 0};
            memcpy(want + at, b + at, k); if (kind >= 3) memset(want + at, 0, k);
            if (kind == 0) CK(!mprotect(b + at, k, PROT_READ));
            if (kind == 3) CK(!mprotect(b + at, k, PROT_NONE));
            if (kind == 4) CK(!munmap(b + at, k));
            if (refuse && kind == 1 && k >= 8192) CK(!mprotect(b + at, 4096, PROT_READ));   // two mappings in one piece: mremap refuses it
            at += k;
        }
        CK(vkas_begin(&s, (uintptr_t)b, n)); CK((((uintptr_t)s.t ^ (uintptr_t)b) & (VKAS_ALIGN - 1)) == 0);
        int64_t mv = vkas_aside(&s); CK(mv >= 0);
        CK(!munmap(b, n)); map(b, n, 1); memset(b, 0xee, n);
        int h = vkas_back(&s, round % 4); CK(h <= round % 4);
        CK(!memcmp(b, want, n)); CK(b[-1] == 0x5a && b[n] == 0xa5);
        vkas_end(&s); CK(!memcmp(b, want, n));
        munmap(b - 4096, n + 8192); free(want);
    }
    printf("t_android_aside: ok\n"); return 0;
}
