// The background pipeline compiles' gate (vka_pso.c gate_enter / gate_leave), free of Vulkan so the Mac's unit tests (dm/host/tests/t_android_psogate.c) can check it.
// Three kinds of thread compile pipelines off the frame path: the asynchronous threads (DM_VK_PSO_ASYNC: pipelines a draw is waiting for, its draws skipped until made),
// the optimizer (vk-psopt: the optimized twin of a linked pipeline that already draws) and the prewarm threads (keys of earlier runs no draw has asked for yet). The
// first kind is the frame's; the other two are speculative. Until 2026-11-11 they shared one mutex on Turnip (g_pw_one, issue #127 / #132): one compile at a time,
// whatever the phone's memory, and a frame's pipeline queued behind hundreds of prewarm keys (Ocarina of Time's Castle Town market: 431 pipelines queued, 280 draws a
// frame skipped for minutes while 'vk-psoasync' and 'vk-prewarm' took turns). The gate instead:
//  - admits as many compiles as the phone's memory allows (vkpg_slots): one always, more while MemAvailable and the memory maps' headroom have room for them, up to
//    DM_VK_PSO_SLOTS (vkpg_cap_default: two on Turnip, where four lost the device in Mario Kart World and one starved Ocarina of Time's optimizer)
//    (a compile takes the driver hundreds of MB, and Turnip's compiler thousands of maps: three long ones took 58,619 of 65,530);
//  - serves the frame's compiles first: a speculative compile starts only while no frame compile waits (vkpg_may_enter);
//  - lets a shader known to compile long (the .heavy list) run alone, as pw_heavy_hold did, without letting two of them pass at once.
#ifndef VKA_PSOGATE_H
#define VKA_PSOGATE_H
#include <stdint.h>

enum { VKPG_CAP = 4,                // DM_VK_PSO_SLOTS default: compiles at once at most (vkpg_cap_default: 2 on Turnip)
       VKPG_CAP_MAX = 8,            // ... and the most it may ask for
       VKPG_MEM_FREE_MB = 2048,     // MemAvailable under which only one compile runs (DM_VK_PREWARM_MEM_MB's default: the share the game and the system keep) ...
       VKPG_MEM_PER_MB = 512,       // ... and above it one more for each of these (a compile's share of the driver's memory, hundreds of MB)
       VKPG_MAPS_BUDGET_PCT = 75,   // the memory maps' budget (vka_mapbudget.h VKMB_BUDGET_PCT, where compaction starts) ...
       VKPG_MAPS_PER = 10000,       // ... and the maps one more compile may take below it (three long Turnip compiles took ~14,000 each outside the guest block)
       VKPG_PREP_MAPS_PER = 6000,   // ... in the boot hold (build 512): Ocarina of Time's cold holds on Turnip (Adreno 740) took 3,400-4,200 a compile, four of 3-4 s at once
       VKPG_SPEC_PCT = 50 };        // a speculative compile (prewarm, optimizer) starts only under this share of vm.max_map_count (vkpg_spec_ok)

// Compiles that may run at once: at least 1 (the frame's pipelines must go on), at most cap; avail_mb 0 = MemAvailable not known, maps_max <= 0 or maps < 0 = the maps
// not known: that bound is not applied
static inline int vkpg_slots_per(uint64_t avail_mb, long maps, long maps_max, int cap, long maps_per) {
    if (cap < 1) cap = 1;
    if (maps_per < 1) maps_per = VKPG_MAPS_PER;
    if (cap > VKPG_CAP_MAX) cap = VKPG_CAP_MAX;
    int n = cap;
    if (avail_mb) {
        int m = avail_mb <= VKPG_MEM_FREE_MB ? 1 : 1 + (int)((avail_mb - VKPG_MEM_FREE_MB) / VKPG_MEM_PER_MB);
        if (m < n) n = m;
    }
    if (maps_max > 0 && maps >= 0) {
        long room = maps_max * VKPG_MAPS_BUDGET_PCT / 100 - maps;
        long m = room <= 0 ? 1 : 1 + room / maps_per;
        if (m < n) n = (int)m;
    }
    return n < 1 ? 1 : n;
}
static inline int vkpg_slots(uint64_t avail_mb, long maps, long maps_max, int cap) { return vkpg_slots_per(avail_mb, maps, maps_max, cap, VKPG_MAPS_PER); }

// Whether a speculative compile (one no draw waits for: prewarm of earlier runs' keys, the optimizer's twin) may start at maps of max (the last count; max <= 0 or maps < 0:
// not known, allowed). Their drivers' compilers leave maps behind that do not come back (Qualcomm's: #338, Adreno 830, Ocarina of Time: prewarm of compute shaders took the
// process from 12,000 to 49,000 maps outside the guest block while the count never fell, 13,000 blocks of ~73 KB from the allocator's own mappings; Turnip's: one long
// compile adds up to ~28,000, 43 % of the limit, which is why the cap is half: a compile that starts under it has room to finish). The frame's own compiles are not held:
// a draw waits for them. A cause in the driver, not the host (docs/reference/memory.md "Driver compiles leave memory maps behind"); this only stops work nobody asked for
static inline int vkpg_spec_ok(long maps, long max, int pct) { return max <= 0 || maps < 0 || pct <= 0 || maps * 100 < (long)pct * max; }   // (pct: DM_VK_SPEC_MAPS_PCT, VKPG_SPEC_PCT by default; 0 = never held)

// DM_VK_PSO_SLOTS's default by driver (driverID): one on Turnip (VK_DRIVER_ID_MESA_TURNIP), as g_pw_one ran them before 2026-11-11. With the gate at 4 slots Mario Kart
// World lost the device on Turnip V39 twice in two runs (frames 484 and 416, `submission N: -4`), and ran on with DM_VK_PSO_SLOTS=1; the cause is not known (open in
// docs/reference/rendering.md), so Turnip keeps one background compile at a time until it is
// Turnip: 2. One at a time (until 2026-11-25) left Ocarina of Time's Hyrule Field on the AYN Thor Max (Adreno 740) with a 50-deep queue, an 8.8 s wait and 3 of 84 linked
// pipelines optimized; two drained it (prewarm 30.2 s -> 17.3 s, 88 of 121 optimized by frame 1200, no device loss). Four lost the device in Mario Kart World
static inline int vkpg_cap_default(int turnip) { return turnip ? 2 : VKPG_CAP; }

// The asynchronous threads' queue (vka_pso.c as_main): which job a thread takes next. Turnip compiles a library part of most shaders in tens of milliseconds and of a
// few in 1.6-3.8 s (Ocarina of Time's Castle Town market, cold: 58 of ~270 libraries took 120 of 125 s of library time, pixel shaders of 99-130 KB SPIR-V and vertex
// shaders of 88-92 KB; those under 70 KB took 25-170 ms). Taken in arrival order, every slow one held the hundreds queued behind it (605 queued, 170 made in 140 s on
// one compile at a time). So a thread takes the job of least predicted cost (its shaders' SPIR-V bytes; a shader in .heavy last), except that the oldest job takes its
// turn once it has waited fair_ns and the cheapest picks have had at least as much compile time as the oldest ones (credit: compile ns of cheapest picks minus those of
// oldest picks). A burst of cheap pipelines is made at once, and the slow ones still get at least half of the compile time while they wait.
static inline int vkpg_take_oldest(uint64_t oldest_wait_ns, uint64_t fair_ns, int64_t credit) { return oldest_wait_ns >= fair_ns && credit >= 0; }

// The gate's state (the caller's lock): compiles running, how many of them are of a known long shader, and the threads waiting (not counting the one asking)
typedef struct { int busy, heavy_busy, frame_wait, frame_heavy_wait, spec_wait, spec_heavy_wait, required_wait; } vkpg_state;
enum { VKPG_SPECULATIVE, VKPG_FRAME, VKPG_REQUIRED };

// Whether a thread may start its compile now. frame: a pipeline a draw waits for (else speculative); heavy: its shader is known to compile long (.heavy).
//  - a known long compile runs alone: none starts beside it, and it starts only once the others are done; no new compile starts while one of the frame's waits for that;
//  - a frame compile starts while a slot is free;
//  - a speculative one only while no frame compile waits and no long one waits to run alone
// The slots a compile has under an Android memory warning (trim: vka_mem_trim_active): a speculative one gets one (it is held anyway, gate_enter_pct's burst); the
// frame's and the required ones keep the usual count. One for every compile held a draw's pipeline behind another's: an Ocarina of Time frame 2.0-2.6 s at a new area
// 21 and 28 minutes in, seconds after a RUNNING_CRITICAL warning with 5 GiB still available (AYN Thor Max, 2026-11-29)
static inline int vkpg_trim_slots(int slots, int trim, int frame) { return trim && !frame ? 1 : slots; }
static inline int vkpg_may_enter(const vkpg_state *s, int slots, int frame, int heavy) {
    if (slots < 1) slots = 1;
    if (s->heavy_busy > 0) return 0;
    if (frame == VKPG_REQUIRED) return heavy ? s->busy == 0 : s->busy < slots;
    if (s->required_wait > 0) return 0;
    if (!frame && (s->frame_wait > 0 || s->frame_heavy_wait > 0)) return 0;
    if (heavy) return s->busy == 0;
    if (s->frame_heavy_wait > 0) return 0;   // draining for the frame's long one
    if (!frame && s->spec_heavy_wait > 0) return 0;
    return s->busy < slots;
}

// Long compiles at once during the boot hold (build 511): as many as the memory maps leave room for, VKPG_HEAVY_MAPS each under VKPG_HEAVY_PCT of vm.max_map_count, and
// at least 1 (alone, as outside the hold). Running alone had cost Ocarina of Time's cold hold most of its time: build 510's first run found 62 compute pipelines of
// 1.0-4.3 s of CPU on the Adreno 740, and 4 of them at once took the process from about 7,800 to 24,637 maps of 65,530 (MemAvailable 8.4 GiB); the 58,619 maps of
// three at once that made the rule were whole pipelines of 8-18 s on an older Turnip. maps < 0 or max <= 0 (not known): 1
enum { VKPG_HEAVY_MAPS = 15000, VKPG_HEAVY_PCT = 90 };
static inline int vkpg_heavy_slots(long maps, long max) {
    if (max <= 0 || maps < 0) return 1;
    long n = (max * VKPG_HEAVY_PCT / 100 - maps) / VKPG_HEAVY_MAPS;
    return n < 1 ? 1 : n > VKPG_CAP_MAX ? VKPG_CAP_MAX : (int)n;
}
// vkpg_may_enter with heavy_slots long compiles allowed at once (vkpg_heavy_slots; 1 = vkpg_may_enter's rule, a long one alone). With more, a long compile is one more
// compile in the slots, held only while heavy_slots of them run; the frame's and the required compiles keep their turn before speculative ones
static inline int vkpg_may_enter_h(const vkpg_state *s, int slots, int frame, int heavy, int heavy_slots) {
    if (heavy_slots <= 1) return vkpg_may_enter(s, slots, frame, heavy);
    if (slots < 1) slots = 1;
    if (heavy && s->heavy_busy >= heavy_slots) return 0;
    if (frame == VKPG_REQUIRED) return s->busy < slots;
    if (s->required_wait > 0) return 0;
    if (!frame && (s->frame_wait > 0 || s->frame_heavy_wait > 0)) return 0;
    return s->busy < slots;
}
#endif
