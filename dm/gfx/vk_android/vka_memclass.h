// (2026-12-12) DM_MEM_CLASS_GB: run as a phone of that memory class would (Alpine's 8 GB goal: the AYN Thor Base, 8 GB, beside the Max, 16 GB, the same chip). Every
// reader of /proc/meminfo in this library passes its MemTotal and MemAvailable through vka_mc_adjust: MemTotal becomes what a phone of that class reports (0.93 of the
// class's GiB, as the 16 GB Thor Max's 15,255 MiB), and MemAvailable loses what the real phone has beyond it, so the memory classes (12 GB and under), the low-RAM
// keys and the thresholds on MemAvailable see what that phone would. What it cannot make: Android's low-memory killer and trim callbacks still act on the real phone,
// so the footprint ([mem] rss, the [mem] trail's PSS) is what to hold against the class's limit (an 8 GB Thor Base: killed near 7 GB used, the player's report).
// Unset, 0, or not under the real MemTotal: no change. Read once
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

static inline uint64_t vka_mc_class_bytes(void) {   // MemTotal of the class's phone in bytes, 0 = off
    static int64_t v = -1;
    if (v < 0) { const char *e = getenv("DM_MEM_CLASS_GB"); double g = e && *e ? strtod(e, NULL) : 0; v = g > 0 ? (int64_t)(g * 0.93 * 1073741824.0) : 0; }
    return (uint64_t)v;
}
// total, avail in any one unit (bytes, kB, MiB) with unit_shift = its log2 against bytes (0 bytes, 10 kB, 20 MiB). Either may be NULL
static inline void vka_mc_adjust(uint64_t *total, uint64_t *avail, int unit_shift) {
    uint64_t c = vka_mc_class_bytes() >> unit_shift;
    if (!c || !total || !*total || *total <= c) return;
    uint64_t d = *total - c; *total = c;
    if (avail) *avail = *avail > d ? *avail - d : 0;
}
// When only MemAvailable is read: the real MemTotal is needed for the difference (read once from /proc/meminfo)
static inline uint64_t vka_mc_avail(uint64_t avail, int unit_shift) {
    static uint64_t real_kb;
    if (!vka_mc_class_bytes()) return avail;
    if (!real_kb) { FILE *f = fopen("/proc/meminfo", "re"); char ln[128]; unsigned long long kb = 0;
                    while (f && fgets(ln, sizeof ln, f)) if (sscanf(ln, "MemTotal: %llu kB", &kb) == 1) break;
                    if (f) { fclose(f); }
                    real_kb = kb; }
    if (!real_kb) return avail;
    uint64_t t = unit_shift >= 10 ? real_kb >> (unit_shift - 10) : real_kb << (10 - unit_shift);
    vka_mc_adjust(&t, &avail, unit_shift);
    return avail;
}
