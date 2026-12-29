// The textures an area draws in the frame the player arrives (vka_tex.c "Seen at an arrival"): a set of content keys kept from run to run, so the next load makes them
// before that frame instead of in it. A key is the texture's shape and the first and last 4 KiB of its finest level: the game's files give the same one every time,
// whatever address or serial it has. Pure: tests in dm/host/tests/t_android_texseen.c
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { VTS_N = 1 << 16, VTS_MAX = VTS_N / 4 * 3 };
typedef struct { uint64_t k[VTS_N]; uint32_t n; int changed; } vts_set;

static inline uint64_t vts_mix(uint64_t h, const void *p, size_t n) {
    const uint8_t *b = p; uint64_t v;
    for (; n >= 8; n -= 8, b += 8) { memcpy(&v, b, 8); h = (h ^ v) * 0x9E3779B97F4A7C15ull; h ^= h >> 32; }
    if (n) { v = 0; memcpy(&v, b, n); h = (h ^ v ^ (uint64_t)n << 56) * 0x9E3779B97F4A7C15ull; h ^= h >> 32; }
    return h;
}
static inline uint32_t vts_at(uint64_t key) { return (uint32_t)(key * 0xD6E8FEB86659FD93ull >> 48); }
static inline int vts_has(const vts_set *s, uint64_t key) {
    if (!key) return 0;
    for (uint32_t i = vts_at(key);; i = (i + 1) & (VTS_N - 1)) { if (s->k[i] == key) return 1; if (!s->k[i]) return 0; }
}
static inline int vts_add(vts_set *s, uint64_t key) {   // 1 = new; a full set takes no more (it never fills past VTS_MAX, so a probe always ends)
    if (!key || s->n >= VTS_MAX) return 0;
    uint32_t i = vts_at(key);
    for (; s->k[i]; i = (i + 1) & (VTS_N - 1)) if (s->k[i] == key) return 0;
    s->k[i] = key; s->n++; s->changed = 1; return 1;
}
// The file: "NXTEXSN1", the count, a hash of the keys, the keys. A short, foreign or damaged one is an empty set
static inline int vts_load(vts_set *s, const char *path) {
    FILE *f = fopen(path, "rb"); if (!f) return 0;
    char m[8]; uint64_t h[2], b[512], sum = 1; int ok = fread(m, 1, 8, f) == 8 && !memcmp(m, "NXTEXSN1", 8) && fread(h, 8, 2, f) == 2 && h[0] <= VTS_MAX;
    for (uint64_t left = ok ? h[0] : 0; left; ) {
        size_t n = left < 512 ? (size_t)left : 512;
        if (fread(b, 8, n, f) != n) { ok = 0; break; }
        sum = vts_mix(sum, b, n * 8); for (size_t i = 0; i < n; i++) vts_add(s, b[i]);
        left -= n;
    }
    fclose(f);
    if (!ok || sum != h[1]) memset(s, 0, sizeof *s);
    s->changed = 0; return (int)s->n;
}
static inline int vts_save(vts_set *s, const char *path) {   // whole or not at all (a temporary name, then a rename)
    char tmp[1100]; if (snprintf(tmp, sizeof tmp, "%s.new", path) >= (int)sizeof tmp) return 0;
    FILE *f = fopen(tmp, "wb"); if (!f) return 0;
    uint64_t h[2] = {s->n, 1}, b[512]; size_t n = 0; int ok = 1;
    for (int pass = 0; pass < 2 && ok; pass++) {
        if (pass) ok = fwrite("NXTEXSN1", 1, 8, f) == 8 && fwrite(h, 8, 2, f) == 2;
        for (uint32_t i = 0; i <= VTS_N && ok; i++) {
            if (i < VTS_N && s->k[i]) b[n++] = s->k[i];
            if (n == 512 || (i == VTS_N && n)) { if (pass) ok = fwrite(b, 8, n, f) == n; else h[1] = vts_mix(h[1], b, n * 8); n = 0; }
        }
    }
    if (fclose(f)) ok = 0;
    if (!ok || rename(tmp, path)) { remove(tmp); return 0; }
    s->changed = 0; return 1;
}
