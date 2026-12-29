// The texture audit's pure parts (vka_tex.c "Texture audit", DM_VK_TEX_AUDIT): the sampled hash of a texture's storage and the rule that turns a mismatch into a reported
// miss. Kept here so the unit test (dm/host/tests/t_android_texaudit.c) checks them without Vulkan.
#pragma once
#include <stdint.h>
#include <string.h>

// 64 bytes at offsets 0, 1024, 2048 and 3072 of every 4 KiB from p (a sixteenth of the bytes, every 4 KiB of the storage touched), and the length. Counted from p, not from page
// boundaries: the bytes of a page another texture shares lie outside [p, p + n) and are never read, so a neighbour's writes there do not show as this texture's
static inline uint64_t au_hash(const uint8_t *p, uint64_t n) {
    uint64_t h = 1469598103934665603ull, v;
    for (uint64_t o = 0; o < n; o += 4096)
        for (uint64_t r = o; r < o + 4096 && r < n; r += 1024) {
            uint64_t e = r + 64 < n ? r + 64 : n;
            for (uint64_t i = r; i < e; i += 8) {
                if (i + 8 <= e) memcpy(&v, p + i, 8); else { v = 0; memcpy(&v, p + i, (size_t)(e - i)); }
                h = (h ^ v) * 1099511628211ull;
            }
        }
    return (h ^ n) * 1099511628211ull;
}

// One audit of one image: same = the storage's hash equals the one taken at its last upload; gw = a GPU write over its storage is still to be taken in (the prepare uploads it
// again once that write is done, so the storage may differ for a while without anything being missed). A mismatch is reported only when seen again at least AU_CONFIRM
// frames after it was first seen, with no upload in between (an upload takes a new hash and clears strike): a write the game was still making, or a GPU write being taken
// in, is not a miss. 1 = report it
enum { AU_CONFIRM = 3 };
static inline int au_step(uint8_t *strike, uint64_t *sframe, int same, int gw, uint64_t frame) {
    if (same) { *strike = 0; return 0; }
    if (gw) return 0;
    if (!*strike) { *strike = 1; *sframe = frame; return 0; }
    return frame >= *sframe + AU_CONFIRM;
}
