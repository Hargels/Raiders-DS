// Raw global memory's pool table (dmsh_abi.h DMSH_GMEM_MAP_*), the parts that need no device (vka_draw.c gmem_map, vka_mem.c vka_mem_sink; t_android_gmem):
// - the lookup hints: the translator's helper (GlobalToStorage.cs TryGenerateRawStorageOp) reads word 6 of entry (chunk & (entries - 1)) for the address's 2 MiB chunk
//   (DMSH_GMEM_HINT_SHIFT); a hint names the entry holding the whole chunk, tagged with the chunk (chunk << 13 | entry), 0 = none, so a missing or colliding one searches.
//   Entry 0's words 6 and 7 are the sink (vk_android_spv.py gmem_sink, the device address where an access in no pool goes), so the chunks that map to entry 0
//   (c = 8192, 16384, ...) get no hint: written there, a hint overwrote the sink's low word;
// - the sink's address: 8 KiB aligned, so its low word, read as a hint for those chunks, names entry 0 (its low 13 bits are 0), which the helper takes as no hint
#ifndef VKA_GMEM_H
#define VKA_GMEM_H
#include <stdint.h>
#include <string.h>
#include "../nvn/dmsh_abi.h"

#define VKA_GMEM_INDEX_BITS 13   // log2 DMSH_GMEM_MAP_ENTRIES (GlobalToStorage.GmemMapLog2)
#define VKA_GMEM_HINT_WORD 6
#define VKA_GMEM_SINK_ALIGN (1u << VKA_GMEM_INDEX_BITS)   // a sink address whose index bits are 0 is never a hint
#define VKA_GMEM_SINK_ZERO 4096u   // the sink + this: 16 bytes the host keeps zero, which the replay's reads in no pool read (vk_android_spv.py GMEM_SINK_ZERO)
#define VKA_GMEM_SEED_ROWS 4096u   // the replay's seed rows of 8 words (vk_android_spv.py GMEM_SEED_ROWS_LOG = 12; vka_mem.c vka_mem_seeds)

_Static_assert(DMSH_GMEM_MAP_ENTRIES == 1 << VKA_GMEM_INDEX_BITS, "the hint's index bits are the table's");
_Static_assert(VKA_GMEM_SINK_ZERO >= 64 && VKA_GMEM_SINK_ZERO + 16 <= VKA_GMEM_SINK_ALIGN, "the zero half lies past the stores that miss and inside the sink's buffer");

// The entry whose word 6 holds chunk c's hint; 0 for the chunks whose entry is entry 0 (the sink's): they get none
static inline uint32_t vka_gmem_hint_entry(uint64_t c) { return (uint32_t)(c & (DMSH_GMEM_MAP_ENTRIES - 1)); }

// The hints of a table whose entries 1..k hold the pools [lo, hi) by address (entry i + 1 = pool i): every 2 MiB chunk a pool holds whole, whose tag fits (chunks below
// 2^19, the helper's addrHigh < 256), at its entry unless that is entry 0. A later pool's chunk at the same entry replaces an earlier one's (the tag tells them apart)
// Every other entry's hint word is 0 first: an unused entry is all ones (start ~0), whose word 6 would read as entry 8191 tagged with chunk 2^19 - 1
static inline int vka_gmem_hints(uint8_t *table, const uint64_t *lo, const uint64_t *hi, int k) {   // → the hints written
    for (uint32_t e = 1; e < DMSH_GMEM_MAP_ENTRIES; e++) memset(table + (size_t)e * DMSH_GMEM_MAP_ENTRY + VKA_GMEM_HINT_WORD * 4, 0, 4);
    int nh = 0;
    for (int i = 0; i < k && i + 1 < DMSH_GMEM_MAP_ENTRIES; i++) {
        // Only the chunks the pool holds whole: the translator's helper (GlobalToStorage.cs) takes a hint without checking the entry's end, so a hint for a chunk the
        // pool ends in would send an address past its end (the next pool's) to "in no pool" (checked against the helper's code, 2026-11-26)
        uint64_t size = 1ull << DMSH_GMEM_HINT_SHIFT, first = (lo[i] + size - 1) >> DMSH_GMEM_HINT_SHIFT, last = hi[i] >> DMSH_GMEM_HINT_SHIFT;
        for (uint64_t c = first; c < last && c < (1ull << (32 - VKA_GMEM_INDEX_BITS)); c++) {
            uint32_t e = vka_gmem_hint_entry(c);
            if (!e) continue;   // entry 0: the sink
            uint32_t hint = (uint32_t)(c << VKA_GMEM_INDEX_BITS | (unsigned)(i + 1));
            memcpy(table + (size_t)e * DMSH_GMEM_MAP_ENTRY + VKA_GMEM_HINT_WORD * 4, &hint, sizeof hint); nh++;
        }
    }
    return nh;
}

// The fine hints (Alpine, build 413; vk_android_spv.py GMEM_FINE_SHIFT): word 7 of entry (128 KiB chunk & 8191) holds the entry of a pool that touches the chunk,
// the first one by address (a later pool's chunk at the same entry leaves it). Only the library's own lookups read them (cache_raw_loads' cold path, replay_raw_loads'
// learn), and only take an index whose entry holds the address (start and end checked), so a wrong or stale one costs the 2 MiB hint and the search, as before.
// Entry 0's word 7 is the sink's high word: its chunks get none. Ocarina of Time's table: about 2,900 placed segments, 97 % under 2 MiB, 7 % of the 2 MiB chunks
// hinted (build 412). → the fine hints written
#define VKA_GMEM_FINE_SHIFT 17
#define VKA_GMEM_FINE_WORD 7
// Two entries a word (build 419; GMEM_FINE_WAY_BITS): bits 0-12 and 13-25. Build 418's table (4,161 segments, 1,315 MiB, 4,066 under 2 MiB) touched more 128 KiB
// chunks than there are entries, so one a word kept 6,875 of them, and of small pools sharing a chunk only the first. A 128 KiB chunk inside a 2 MiB chunk whose own
// hint names a pool (vka_gmem_hints, which runs first: such a pool holds the whole 2 MiB) gets none: the 2 MiB hint finds it
#define VKA_GMEM_FINE_WAY_BITS 13
static inline int vka_gmem_fine_hints(uint8_t *table, const uint64_t *lo, const uint64_t *hi, int k, int *nfull) {   // nfull (may be NULL): chunks left without, both entries taken
    for (uint32_t e = 1; e < DMSH_GMEM_MAP_ENTRIES; e++) memset(table + (size_t)e * DMSH_GMEM_MAP_ENTRY + VKA_GMEM_FINE_WORD * 4, 0, 4);
    int nf = 0, nl = 0;
    const uint32_t M = DMSH_GMEM_MAP_ENTRIES - 1;
    for (int i = 0; i < k && i + 1 < DMSH_GMEM_MAP_ENTRIES; i++) {
        if (hi[i] <= lo[i]) continue;
        uint32_t me = (uint32_t)(i + 1);
        for (uint64_t c = lo[i] >> VKA_GMEM_FINE_SHIFT, last = (hi[i] - 1) >> VKA_GMEM_FINE_SHIFT; c <= last; c++) {
            uint32_t e = (uint32_t)(c & M), w, h;
            if (!e) continue;   // entry 0: the sink
            uint64_t c2 = c >> (DMSH_GMEM_HINT_SHIFT - VKA_GMEM_FINE_SHIFT);
            memcpy(&h, table + (size_t)vka_gmem_hint_entry(c2) * DMSH_GMEM_MAP_ENTRY + VKA_GMEM_HINT_WORD * 4, 4);
            if (vka_gmem_hint_entry(c2) && (h & M) && (h >> VKA_GMEM_INDEX_BITS) == (uint32_t)c2) continue;   // the 2 MiB chunk's own hint holds it
            uint8_t *p = table + (size_t)e * DMSH_GMEM_MAP_ENTRY + VKA_GMEM_FINE_WORD * 4;
            memcpy(&w, p, 4);
            uint32_t a = w & M, b = (w >> VKA_GMEM_FINE_WAY_BITS) & M;
            if (a == me || b == me) continue;
            if (a && b) { nl++; continue; }
            w = a ? (a | me << VKA_GMEM_FINE_WAY_BITS) : me; memcpy(p, &w, 4); nf++;
        }
    }
    if (nfull) *nfull = nl;
    return nf;
}

// The page map (Alpine, build 447; vka_spvpatch.c vka_spv_gmem_direct): past the table's last entry, at word VKA_GMEM_DIRECT_WORD of the same buffer, a header
// [the first 4 GiB window's number (address >> 32), the windows mapped, the page shift, 0] and one 16-bit entry index a page (two a word, the even page in the low
// half), pages of 1 << VKA_GMEM_DIRECT_SHIFT bytes from the first window's start. A page holds the entry of the first pool by address that touches it, 0 = none.
// The rewritten lookups put a page's entry in the fine hint word's first way (its old first way into the second) before the hint's own check (start <= address < end),
// so a page shared by two pools, a stale index or an address past the mapped windows costs what it did before: the fine hint's other way, the 2 MiB hint, the search.
// Why: Ocarina of Time's frozen Zora's Domain had 4,355 placed segments, 4,296 under 2 MiB; 3,026 of the 128 KiB chunks they touched found both ways of their fine
// hint word taken, so their words took the 13-step search, and the grass and plant task shaders (99280b7b8aae78df, b43c34b2a11c2142: up to 256 blades a workgroup,
// four words a blade) ran 10-12 ms a dispatch where Hyrule Field's ran about 1 ms (2026-11-29)
#define VKA_GMEM_DIRECT_WORD ((uint32_t)DMSH_GMEM_MAP_ENTRIES * (DMSH_GMEM_MAP_ENTRY / 4))   // 65,536: the header's first word
#define VKA_GMEM_DIRECT_HEAD 4u
#define VKA_GMEM_DIRECT_SHIFT 15u   // 32 KiB pages
#define VKA_GMEM_DIRECT_WINDOWS 4u  // 4 GiB windows mapped at most (16 GiB of guest addresses)
#define VKA_GMEM_DIRECT_WORDS (VKA_GMEM_DIRECT_HEAD + VKA_GMEM_DIRECT_WINDOWS * ((1u << (32 - VKA_GMEM_DIRECT_SHIFT)) / 2))   // 262,148 words (1 MiB)
// The page map of a table whose entries 1..k hold the pools [lo, hi) by address, into ext (VKA_GMEM_DIRECT_WORDS words, the buffer's words from VKA_GMEM_DIRECT_WORD):
// → the pages mapped. With no pool (k = 0) or windows = 0 the header maps nothing and every lookup goes on as before
static inline uint32_t vka_gmem_direct(uint32_t *ext, const uint64_t *lo, const uint64_t *hi, int k, uint32_t windows) {
    memset(ext, 0, (size_t)VKA_GMEM_DIRECT_WORDS * 4);
    if (k <= 0 || windows == 0) return 0;
    if (windows > VKA_GMEM_DIRECT_WINDOWS) windows = VKA_GMEM_DIRECT_WINDOWS;
    uint64_t base = lo[0] >> 32, top = (hi[k - 1] - 1) >> 32;
    uint32_t span = top - base + 1 < windows ? (uint32_t)(top - base + 1) : windows;
    ext[0] = (uint32_t)base; ext[1] = span; ext[2] = VKA_GMEM_DIRECT_SHIFT;
    uint64_t first = base << (32 - VKA_GMEM_DIRECT_SHIFT), npages = (uint64_t)span << (32 - VKA_GMEM_DIRECT_SHIFT);
    uint32_t n = 0;
    for (int i = 0; i < k && i + 1 < DMSH_GMEM_MAP_ENTRIES; i++) {
        if (hi[i] <= lo[i]) continue;
        for (uint64_t pg = lo[i] >> VKA_GMEM_DIRECT_SHIFT, last = (hi[i] - 1) >> VKA_GMEM_DIRECT_SHIFT; pg <= last; pg++) {
            if (pg < first) continue;
            uint64_t r = pg - first; if (r >= npages) break;
            uint32_t *wp = ext + VKA_GMEM_DIRECT_HEAD + (r >> 1), sh = (uint32_t)(r & 1) * 16;
            if ((*wp >> sh) & 0xffff) continue;   // the first pool by address keeps a shared page
            *wp |= (uint32_t)(i + 1) << sh; n++;
        }
    }
    return n;
}
// The page map's lookup, as the rewritten shaders make it (for t_android_gmem): the entry the map names for an address, 0 = none
static inline uint32_t vka_gmem_direct_entry(const uint32_t *ext, uint64_t addr) {
    uint32_t rel = (uint32_t)(addr >> 32) - ext[0];
    if (rel >= ext[1]) return 0;
    uint32_t pg = (rel << (32 - ext[2])) | ((uint32_t)addr >> ext[2]);
    return (ext[VKA_GMEM_DIRECT_HEAD + (pg >> 1)] >> ((pg & 1) * 16)) & (DMSH_GMEM_MAP_ENTRIES - 1);
}
// The sink's address in a buffer at device address raw of at least 2 * VKA_GMEM_SINK_ALIGN bytes
static inline uint64_t vka_gmem_sink_at(uint64_t raw) { return (raw + VKA_GMEM_SINK_ALIGN - 1) & ~(uint64_t)(VKA_GMEM_SINK_ALIGN - 1); }
#endif
