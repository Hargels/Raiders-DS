// Raw global memory's pool table (vka_gmem.h; vka_draw.c gmem_map, vka_mem.c vka_mem_sink) read as the translator's helper reads it (GlobalToStorage.cs
// TryGenerateRawStorageOp: the 2 MiB chunk's hint in word 6 of entry chunk & 8191, else the 13-step binary search, then the inPool check). The hints never touch
// entry 0, whose words 6 and 7 are the sink (c = 8192, 16384, ... overwrote its low word), an 8 KiB-aligned sink never reads as a hint, an unused entry's word 6 is
// no hint, and every address of 600 pools (past the 64 a 6-step search found) finds its own pool, by hint or by search
#include <stdio.h>
#include <stdlib.h>
#include "../../gfx/vk_android/vka_gmem.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)
#define N DMSH_GMEM_MAP_ENTRIES
#define POOLS 600

static uint8_t table[(size_t)N * DMSH_GMEM_MAP_ENTRY];
static uint32_t w(uint32_t e, int word) { uint32_t v; memcpy(&v, table + (size_t)e * DMSH_GMEM_MAP_ENTRY + word * 4, 4); return v; }
static uint64_t start(uint32_t e) { return (uint64_t)w(e, 1) << 32 | w(e, 0); }
static uint64_t end(uint32_t e) { return (uint64_t)w(e, 3) << 32 | w(e, 2); }

// The helper's lookup (without the entry chosen last): → the entry, 0 when the address is in no pool; *by_hint whether the hint chose it
static uint32_t lookup(uint64_t a, int *by_hint) {
    uint32_t lo = (uint32_t)a, hi = (uint32_t)(a >> 32), chunk = hi << (32 - DMSH_GMEM_HINT_SHIFT) | lo >> DMSH_GMEM_HINT_SHIFT;
    uint32_t hint = w(chunk & (N - 1), VKA_GMEM_HINT_WORD), hidx = hint & (N - 1), sel;
    // (as the translator's helper, GlobalToStorage.cs: a hint is taken on its tag alone, neither the entry's start nor its end checked)
    *by_hint = hidx != 0 && hint >> VKA_GMEM_INDEX_BITS == chunk && hi < (1u << (DMSH_GMEM_HINT_SHIFT - VKA_GMEM_INDEX_BITS));
    if (*by_hint) sel = hidx;
    else {
        sel = 0;
        for (uint32_t step = N / 2; step; step >>= 1) if (start(sel + step) <= a) sel += step;
    }
    return start(sel) <= a && a < end(sel) ? sel : 0;   // (the in-pool check: else the sink)
}

static void make(const uint64_t *lo, const uint64_t *hi, int k, uint64_t sink) {
    memset(table, 0xff, sizeof table); memset(table, 0, DMSH_GMEM_MAP_ENTRY);
    memcpy(table + 24, &sink, 8);
    for (int i = 0; i < k; i++) { uint64_t e[4] = {lo[i], hi[i], 0x1000, 0}; memcpy(table + (size_t)(i + 1) * DMSH_GMEM_MAP_ENTRY, e, sizeof e); }
    vka_gmem_hints(table, lo, hi, k);
}

int main(void) {
    static uint64_t lo[POOLS], hi[POOLS];
    // pools of 6 MiB every 16 MiB from 1 GiB (to about 10 GiB), the last one at 16 GiB
    for (int i = 0; i < POOLS; i++) { lo[i] = (1ull << 30) + (uint64_t)i * (16ull << 20); hi[i] = lo[i] + (6ull << 20); }
    lo[POOLS - 1] = 8192ull << DMSH_GMEM_HINT_SHIFT; hi[POOLS - 1] = lo[POOLS - 1] + (8ull << 20);   // one holding chunk 8192 whole (entry 0's slot)
    CHECK(lo[POOLS - 2] < lo[POOLS - 1], "sorted by start");
    uint64_t sink = vka_gmem_sink_at(0x7f3a12345000ull);
    CHECK(sink % VKA_GMEM_SINK_ALIGN == 0 && sink >= 0x7f3a12345000ull && sink + 16 <= 0x7f3a12345000ull + 2 * VKA_GMEM_SINK_ALIGN, "the sink inside its 16 KiB, 8 KiB aligned (%llx)", (unsigned long long)sink);
    make(lo, hi, POOLS, sink);
    uint64_t got; memcpy(&got, table + 24, 8);
    CHECK(got == sink, "entry 0's words 6 and 7 are still the sink (%llx, not %llx): no hint was written there", (unsigned long long)got, (unsigned long long)sink);
    CHECK(vka_gmem_hint_entry(8192) == 0 && vka_gmem_hint_entry(16384) == 0 && vka_gmem_hint_entry(8193) == 1, "chunks 8192, 16384 map to entry 0");
    // every address of every pool: its own pool; just past each: none
    int hinted = 0, searched = 0;
    for (int i = 0; i < POOLS; i++) {
        for (uint64_t a = lo[i]; a < hi[i]; a += 0x7ff01) {
            int h; uint32_t e = lookup(a, &h);
            CHECK(e == (uint32_t)i + 1, "address %llx of pool %d found entry %u", (unsigned long long)a, i, e);
            h ? hinted++ : searched++;
        }
        int h; CHECK(lookup(hi[i], &h) == 0, "the end of pool %d is in no pool", i);
    }
    CHECK(hinted > 0 && searched > 0, "both paths taken (%d by hint, %d by search)", hinted, searched);
    { int h; uint32_t e = lookup(lo[POOLS - 1] + 4096, &h); CHECK(e == POOLS && !h, "chunk 8192: no hint (the sink's word), found by the search (%u)", e); }
    { int h; CHECK(lookup(0xFFFFE00000ull, &h) == 0 && !h, "chunk 2^19 - 1 (an unused entry's word 6 was ~0): no hint, no pool"); }
    CHECK(lookup(0, &(int){0}) == 0, "address 0: entry 0, which holds nothing");
    // a sink that is not aligned would read as a hint for chunk 8192 when its tag matches; an aligned one never names an entry
    for (uint64_t raw = 0x100000000ull; raw < 0x100000000ull + (1ull << 26); raw += 4096 * 7) {
        uint32_t s = (uint32_t)vka_gmem_sink_at(raw);
        CHECK((s & (N - 1)) == 0, "sink %llx: its low word names entry %u", (unsigned long long)vka_gmem_sink_at(raw), s & (N - 1));
    }
    // Pools that start and end inside chunks, two of them touching: every address of each finds its own pool (only chunks a pool holds whole are hinted, as the
    // helper takes a hint on its tag alone), a chunk a pool starts or ends in is searched
    {
        static uint64_t l2[4], h2[4];
        l2[0] = (3ull << 30) + (1ull << 20);  h2[0] = l2[0] + (5ull << 20) + 0x3000;   // starts mid-chunk, ends mid-chunk
        l2[1] = h2[0];                        h2[1] = l2[1] + (3ull << 20);            // touches it, starts mid-chunk
        l2[2] = (4ull << 30);                 h2[2] = l2[2] + 0x9000;                  // 36 KiB at a chunk's first byte
        l2[3] = (4ull << 30) + (3ull << 20);  h2[3] = l2[3] + (1ull << 20);            // a 1 MiB pool mid-chunk
        make(l2, h2, 4, sink);
        int hn = 0, sn = 0;
        for (int i = 0; i < 4; i++) for (uint64_t a = l2[i]; a < h2[i]; a += 0x1f01) { int h; uint32_t e = lookup(a, &h); CHECK(e == (uint32_t)i + 1, "mid-chunk pool %d, address %llx: entry %u", i, (unsigned long long)a, e); h ? hn++ : sn++; }
        int h; uint32_t e = lookup(h2[0] + 0x10, &h); CHECK(e == 2 && !h, "an address of pool 2 in the chunk pool 1 starts: searched (%u, hint %d)", e, h);
        e = lookup(l2[0] + (5ull << 20), &h); CHECK(e == 1 && !h, "pool 1's last, partly held chunk: searched (%u, %d)", e, h);
        e = lookup(l2[2] + 0x100, &h); CHECK(e == 3 && !h, "a 36 KiB pool at a chunk's first byte: searched (%u, %d)", e, h);
        CHECK(lookup(l2[2] + 0x9000, &h) == 0, "past that small pool, in no pool: the sink");
        printf("t_android_gmem: mid-chunk pools: %d addresses by hint, %d by search\n", hn, sn);
        // The fine hints (word 7, 128 KiB chunks): each names a pool that touches its chunk, the first one; none at entry 0; with the start and end check the
        // library's lookups make, every address of each pool finds its own pool through them or falls back
        int nf = vka_gmem_fine_hints(table, l2, h2, 4, NULL), fhit = 0;
        CHECK(nf > 0, "fine hints written (%d)", nf);
        uint32_t s0; memcpy(&s0, table + 28, 4); CHECK(s0 == (uint32_t)(sink >> 32), "entry 0's word 7 is still the sink's high word");
        for (int i = 0; i < 4; i++) for (uint64_t a = l2[i]; a < h2[i]; a += 0x1f01) {
            uint64_t c = a >> VKA_GMEM_FINE_SHIFT; uint32_t fw = w((uint32_t)(c & (N - 1)), VKA_GMEM_FINE_WORD);
            for (int way = 0; way < 2; way++) {   // (two entries a word: bits 0-12, 13-25)
                uint32_t f = (fw >> (way * VKA_GMEM_FINE_WAY_BITS)) & (N - 1);
                if (f && start(f) <= a && a < end(f)) { CHECK(f == (uint32_t)i + 1, "a fine hint taken for an address of pool %d names entry %u", i, f); fhit++; break; }
            }
        }
        CHECK(fhit > 0, "addresses found by the fine hints (%d)", fhit);
        printf("t_android_gmem: %d fine hints, %d addresses through them\n", nf, fhit);
    }
    // the page map (vka_gmem_direct, build 447): every page of a pool names it, the first pool by address keeps a page two share, an address past the windows or in
    // no pool names none; the lookup the rewritten shaders make (vka_gmem_direct_entry) agrees
    {
        static uint32_t ext[VKA_GMEM_DIRECT_WORDS];
        uint64_t plo[4] = {0x4200000000ull, 0x4200010000ull, 0x4200014000ull, 0x4380000000ull}, phi[4] = {0x4200010000ull, 0x4200014000ull, 0x4200020000ull, 0x4380200000ull};
        uint32_t n = vka_gmem_direct(ext, plo, phi, 4, VKA_GMEM_DIRECT_WINDOWS);
        CHECK(ext[0] == 0x42 && ext[1] == 2 && ext[2] == VKA_GMEM_DIRECT_SHIFT, "header: window 0x42, two windows, shift %u (%u %u %u)", VKA_GMEM_DIRECT_SHIFT, ext[0], ext[1], ext[2]);
        CHECK(vka_gmem_direct_entry(ext, 0x4200000000ull) == 1 && vka_gmem_direct_entry(ext, 0x420000fffcull) == 1, "pool 1's pages");
        CHECK(vka_gmem_direct_entry(ext, 0x4200010000ull) == 2, "pool 2 starts a page of its own");
        CHECK(vka_gmem_direct_entry(ext, 0x4200014000ull) == 2, "a page pools 2 and 3 share: the first by address");
        CHECK(vka_gmem_direct_entry(ext, 0x4200018000ull) == 3, "pool 3's own page");
        CHECK(vka_gmem_direct_entry(ext, 0x4380100000ull) == 4, "a pool in the second window");
        CHECK(!vka_gmem_direct_entry(ext, 0x4200020000ull) && !vka_gmem_direct_entry(ext, 0x4100000000ull) && !vka_gmem_direct_entry(ext, 0x4400000000ull), "no pool, below and past the windows: none");
        CHECK(n == 2 + 1 + 1 + 64, "pages mapped (%u)", n);
        CHECK(!vka_gmem_direct(ext, plo, phi, 4, 0) && ext[1] == 0 && !vka_gmem_direct_entry(ext, 0x4200000000ull), "windows 0: nothing mapped");
        // the table above's own pools: every address the search finds, the map names the same entry or none (a shared page)
        n = vka_gmem_direct(ext, lo, hi, POOLS, VKA_GMEM_DIRECT_WINDOWS); int agree = 0, other = 0;
        for (int i = 0; i < POOLS; i++) { uint32_t e = vka_gmem_direct_entry(ext, lo[i] + (hi[i] - lo[i]) / 2); if (e == (uint32_t)(i + 1)) agree++; else if (e) { uint64_t a = lo[i] + (hi[i] - lo[i]) / 2; other += !(a >= lo[e - 1] && a < hi[e - 1]); } }
        CHECK(!other, "the map never names a pool that does not hold the address (%d)", other);
        CHECK(agree > POOLS / 2, "most pools' middles mapped to their own entry (%d of %d)", agree, POOLS);
    }
    if (fails) { printf("t_android_gmem: %d failures\n", fails); return 1; }
    printf("t_android_gmem: ok (%d addresses by hint, %d by search, %d pools)\n", hinted, searched, POOLS);
    return 0;
}
