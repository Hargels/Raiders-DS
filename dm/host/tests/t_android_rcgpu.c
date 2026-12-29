// Render conditions on the GPU (dm/gfx/vk_android/vka_rcgpu.h rcg_decide): against a model that tries every sample count the in-flight record's queries could read.
// For every pair of records (known values, in-flight counted reports with 0-2 queries and 0-3 draws counted 1, fresh or chained) and both modes, a decision on the CPU must
// hold for every possible count, a decision on the GPU must match the predicate it names (draw when its query read nonzero, or zero when inverted) for every count, and an
// unknown one is always safe (it draws). The ring slot check: a copy holds while it was recorded and query s + n has not begun
#include <stdio.h>
#include <string.h>
#include "../../gfx/vk_android/vka_rcgpu.h"

static int fails, n_gpu, n_cpu, n_unknown;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

// The in-flight record's count for query samples s0 (its first query) and s1 (its second): lost + the samples, plus the count before it when chained (prev)
static uint64_t count(const rcg_side *p, uint64_t s0, uint64_t s1, uint64_t prev) {
    return p->lost + (p->nq > 0 ? s0 : 0) + (p->nq > 1 ? s1 : 0) + (p->fresh ? 0 : prev);
}
static int draws(uint32_t mode, uint64_t a, uint64_t b) { return mode ? a != b : a == b; }

static void one(uint32_t mode, rcg_side a, rcg_side b) {
    int why, side, inv;
    int r = rcg_decide(mode, a, b, 2, &why, &side, &inv);
    const uint64_t S[] = {0, 1, 2, 3, 5, 1000};
    const rcg_side *pend = a.pend ? &a : b.pend ? &b : NULL;
    for (unsigned i = 0; i < sizeof S / sizeof S[0]; i++) for (unsigned j = 0; j < sizeof S / sizeof S[0]; j++) for (unsigned k = 0; k < 3; k++) {
        uint64_t prev = k, va = a.known ? a.v : count(&a, S[i], S[j], prev), vb = b.known ? b.v : count(&b, S[i], S[j], prev);
        int want = draws(mode, va, vb);
        if (r == RCG_DRAW) CHECK(want, "mode %u: drawn on the CPU but the counts %llu %llu skip", mode, (unsigned long long)va, (unsigned long long)vb);
        if (r == RCG_SKIP) CHECK(!want, "mode %u: skipped on the CPU but the counts %llu %llu draw", mode, (unsigned long long)va, (unsigned long long)vb);
        if (r == RCG_GPU) {
            CHECK(pend && side == (a.pend ? 0 : 1) && pend->nq == 1, "mode %u: a GPU decision names the in-flight side with one query", mode);
            int pred = inv ? S[i] == 0 : S[i] != 0;   // the predicate on its one query
            CHECK(pred == want, "mode %u lost %u: the predicate (inverted %d) on %llu samples gives %d, the counts %llu %llu give %d", mode, pend ? pend->lost : 0, inv,
                  (unsigned long long)S[i], pred, (unsigned long long)va, (unsigned long long)vb, want);
        }
    }
    if (r == RCG_UNKNOWN) { CHECK(why >= 0 && why < RCGW_N, "a reason"); n_unknown++; }
    else if (r == RCG_GPU) n_gpu++;
    else n_cpu++;
}

int main(void) {
    rcg_side sides[64]; int ns = 0;
    for (uint64_t v = 0; v < 4; v++) sides[ns++] = (rcg_side){.known = 1, .v = v};
    sides[ns++] = (rcg_side){0};   // a constant: neither known nor in flight
    for (int fresh = 0; fresh < 2; fresh++) for (uint32_t nq = 0; nq < 3; nq++) for (uint32_t lost = 0; lost < 4; lost++)
        sides[ns++] = (rcg_side){.pend = 1, .fresh = fresh, .copied = 1, .nq = nq, .lost = lost};
    for (uint32_t mode = 0; mode < 2; mode++) for (int i = 0; i < ns; i++) for (int j = 0; j < ns; j++) one(mode, sides[i], sides[j]);
    CHECK(n_gpu > 0 && n_cpu > 0 && n_unknown > 0, "all three kinds met (gpu %d, cpu %d, unknown %d)", n_gpu, n_cpu, n_unknown);

    // Ocarina of Time's pattern: draw if not equal, its record (in flight, fresh, one query, no draw counted 1) against the next record (known 0): the GPU, not inverted
    int why, side, inv;
    rcg_side oq = {.pend = 1, .fresh = 1, .copied = 1, .nq = 1}, zero = {.known = 1, .v = 0};
    CHECK(rcg_decide(1, oq, zero, 2, &why, &side, &inv) == RCG_GPU && side == 0 && !inv, "the game's pattern goes to the GPU");
    CHECK(rcg_decide(0, zero, oq, 2, &why, &side, &inv) == RCG_GPU && side == 1 && inv, "draw if equal: inverted, on side b");
    CHECK(rcg_decide(1, oq, zero, 0, &why, &side, &inv) == RCG_UNKNOWN && why == RCGW_OFF, "switch off: unknown");
    CHECK(rcg_decide(1, oq, zero, 1, &why, &side, &inv) == RCG_UNKNOWN && why == RCGW_NOGPU, "no predicate buffer: unknown");
    oq.copied = 0;
    CHECK(rcg_decide(1, oq, zero, 2, &why, &side, &inv) == RCG_UNKNOWN && why == RCGW_ORDER, "not copied yet: unknown");
    oq.copied = 1; oq.nq = RCG_SAT;
    CHECK(rcg_decide(1, oq, zero, 2, &why, &side, &inv) == RCG_UNKNOWN && why == RCGW_COUNT, "saturated: unknown");

    // The predicate buffer's slot for query s
    CHECK(rcg_slot_holds(10, 0, 11, 11, 16), "copied, ring not wrapped");
    CHECK(!rcg_slot_holds(10, 0, 10, 11, 16), "not copied yet");
    CHECK(!rcg_slot_holds(10, 11, 20, 20, 16), "copied before the predicate buffer began");
    CHECK(rcg_slot_holds(10, 0, 20, 26, 16), "query 26 has not begun: slot 10 still holds query 10");
    CHECK(!rcg_slot_holds(10, 0, 27, 27, 16), "query 26 began: slot 10 is its now");

    printf("%s: %d cases on the GPU, %d on the CPU, %d unknown\n", fails ? "FAILED" : "ok", n_gpu, n_cpu, n_unknown);
    return fails != 0;
}
