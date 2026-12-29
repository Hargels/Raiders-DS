// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>
#include <stdlib.h>

static inline double oot_distance_setting(const char *s) {
    if (!s || !*s) return 0;
    char *end;
    double d = strtod(s, &end);
    return !*end && d >= 10 && d <= 20000 ? d : 0;
}
enum { OOT_RANGE_NATIVE = 6 };
static inline double oot_distance_at(double floor, unsigned level) {
    if (!floor) floor = 300;
    if (level >= OOT_RANGE_NATIVE) return 0;
    double distance = floor * (1u << level);
    return distance > 20000 ? 0 : distance;
}

enum oot_adjust { OOT_HOLD, OOT_LOD_CHEAPER, OOT_LOD_RESTORE, OOT_RANGE_REDUCE, OOT_RANGE_EXTEND };
typedef struct {
    uint64_t last_frame, last_ns, accept_after, since, reopen;
    unsigned lod, range, samples;
    enum oot_adjust pending;
} oot_detail;
static inline int oot_detail_stale(uint64_t last, uint64_t now) {
    return !last || (now > last && now - last >= 5000000000ull);
}
static inline enum oot_adjust oot_detail_sample(oot_detail *p, uint64_t sample, uint64_t frame, uint64_t now,
                                                 double gpu, double budget, unsigned draws, int lod, int range) {
    if (!now || !(gpu > 0 && gpu < 2000) || !(budget >= 1000.0 / 30 && budget <= 200)) return OOT_HOLD;
    if (oot_detail_stale(p->last_ns, now)) *p = (oot_detail){0};
    if (sample <= p->last_frame || now < p->last_ns) return OOT_HOLD;
    if (p->last_ns && now - p->last_ns > 1000000000ull) p->pending = OOT_HOLD;
    p->last_frame = sample;
    p->last_ns = now;
    if (!lod) p->lod = 0;
    if (!range) p->range = 0;
    if (sample <= p->accept_after) return OOT_HOLD;

    enum oot_adjust want = OOT_HOLD;
    if (gpu > budget * 1.25) {
        if (lod && p->lod < 2 && (!p->lod || gpu > budget * 1.60)) want = OOT_LOD_CHEAPER;
        else if (range && p->range) want = OOT_RANGE_REDUCE;
    } else if (gpu < budget * 0.58 && range && p->range < OOT_RANGE_NATIVE && draws >= 400 && now >= p->reopen) {
        want = OOT_RANGE_EXTEND;
    } else if (gpu < budget * 0.82 && p->lod) {
        want = OOT_LOD_RESTORE;
    }
    if (want != p->pending || want == OOT_HOLD) {
        p->pending = want; p->since = now; p->samples = 0;
    }
    if (want == OOT_HOLD) return want;

    unsigned minimum = 6;
    uint64_t hold = 600000000ull;
    switch (want) {
    case OOT_RANGE_EXTEND: minimum = 45; hold = 6000000000ull; break;
    case OOT_LOD_RESTORE: minimum = 24; hold = 2500000000ull; break;
    case OOT_LOD_CHEAPER: if (p->lod) hold = 1000000000ull; break;
    default: break;
    }
    if (p->samples < minimum) p->samples++;
    if (p->samples < minimum || now - p->since < hold) return OOT_HOLD;
    switch (want) {
    case OOT_RANGE_EXTEND: p->range++; break;
    case OOT_RANGE_REDUCE: p->range--; p->reopen = now + 20000000000ull; break;
    case OOT_LOD_CHEAPER: p->lod++; break;
    case OOT_LOD_RESTORE: p->lod--; break;
    default: break;
    }
    // Times queued before this change still represent the preceding settings.
    p->accept_after = frame;
    p->pending = OOT_HOLD; p->samples = 0;
    return want;
}
