// The texture audit's sampled hash and confirm rule (dm/gfx/vk_android/vka_texaudit.h; vka_tex.c "Texture audit", DM_VK_TEX_AUDIT): the hash sees a write into any 4 KiB of a
// texture's storage at the bytes it samples, never reads past the storage's end, and counts from the storage's start (a neighbour's bytes in a shared page are not read);
// a mismatch is reported only when it is still there AU_CONFIRM frames later and no GPU write over the storage is still to be taken in
#include <stdio.h>
#include <stdlib.h>
#include "../../gfx/vk_android/vka_texaudit.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void) {
    enum { N = 260 * 1024 };   // a 260x260 R32F terrain tile's storage, about: 65 pages
    uint8_t *a = calloc(1, N + 64), *b;
    for (int i = 0; i < N; i++) a[i] = (uint8_t)(i * 31 + 7);
    uint64_t h0 = au_hash(a, N);
    CHECK(au_hash(a, N) == h0, "the same storage hashed two ways");
    // A tile streamed into a reused slot rewrites every page: each page's sampled bytes change
    for (int pg = 0; pg < N / 4096; pg += 13) {
        a[pg * 4096 + 2048 + 5] ^= 0x5a;
        CHECK(au_hash(a, N) != h0, "a write at a sampled byte of page %d was not seen", pg);
        a[pg * 4096 + 2048 + 5] ^= 0x5a;
    }
    CHECK(au_hash(a, N) == h0, "putting the bytes back did not give the hash back");
    // Bytes between the samples are not read (a sixteenth of the storage): documented, not a miss of the rule
    a[4096 + 100] ^= 1;
    CHECK(au_hash(a, N) == h0, "a byte between the samples changed the hash: the sampling is not what the comment says");
    a[4096 + 100] ^= 1;
    // The length is part of it, and a tail shorter than 8 bytes is read without going past the end
    CHECK(au_hash(a, N - 3) != h0, "two storages of different lengths hashed the same");
    b = malloc(1027); for (int i = 0; i < 1027; i++) b[i] = (uint8_t)i;
    uint64_t hb = au_hash(b, 1027); b[1026] ^= 0xff;
    CHECK(au_hash(b, 1027) != hb, "the last byte of a short tail (1024 + 3) was not read");
    free(b);
    // Counted from the storage's start: a texture beginning mid-page samples its own bytes, so a neighbour's write just before it is not seen
    uint64_t hm = au_hash(a + 1000, 8192);
    a[999] ^= 0xff;
    CHECK(au_hash(a + 1000, 8192) == hm, "a write before the storage's start (a neighbour in a shared page) changed its hash");
    a[1000] ^= 0xff;
    CHECK(au_hash(a + 1000, 8192) != hm, "a write at the storage's first byte was not seen");
    free(a);

    // The confirm rule
    uint8_t s = 0; uint64_t sf = 0;
    CHECK(au_step(&s, &sf, 1, 0, 100) == 0 && s == 0, "matching storage reported");
    CHECK(au_step(&s, &sf, 0, 0, 100) == 0 && s == 1 && sf == 100, "a first mismatch was reported at once (the game may still be writing)");
    CHECK(au_step(&s, &sf, 0, 0, 101) == 0, "a mismatch reported before AU_CONFIRM frames passed");
    CHECK(au_step(&s, &sf, 0, 0, 100 + AU_CONFIRM) == 1, "a mismatch still there AU_CONFIRM frames later was not reported");
    s = 1; sf = 200;
    CHECK(au_step(&s, &sf, 1, 0, 210) == 0 && s == 0, "storage back to what was uploaded kept its strike");
    s = 0;
    CHECK(au_step(&s, &sf, 0, 1, 300) == 0 && s == 0, "a mismatch with a GPU write still to be taken in counted (the prepare uploads it once that write is done)");
    CHECK(au_step(&s, &sf, 0, 0, 301) == 0 && s == 1 && sf == 301, "the strike after the GPU write was taken in did not start then");
    if (fails) { printf("%d failed\n", fails); return 1; }
    printf("t_android_texaudit: ok\n");
    return 0;
}
