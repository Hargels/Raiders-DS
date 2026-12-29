// Render conditions on the GPU (vka_exec.c "Render conditions on the GPU", DM_VK_RC_GPU): how a condition on two counter records is decided at record time.
// A record is either known now (its value in memory, or a constant the replay writes), or a counted samples-passed report still in flight, whose count is
// lost + the samples of its segment's nq occlusion queries (lost: draws counted 1 with no query), plus the count before it when no reset came before its segment
#ifndef VKA_RCGPU_H
#define VKA_RCGPU_H
#include <stdint.h>
enum { RCG_DRAW, RCG_SKIP, RCG_UNKNOWN, RCG_GPU, RCG_N };   // decided on the CPU (drawn / skipped), unknown (drawn, the old rule), predicated on the GPU
// Why a condition stayed unknown, in the statistics line's order
enum { RCGW_OFF, RCGW_NOGPU, RCGW_CONST, RCGW_BOTH, RCGW_CHAIN, RCGW_COUNT, RCGW_SPLIT, RCGW_ORDER, RCGW_BLOCK, RCGW_N };
enum { RCG_SAT = 0xFFFF };   // a segment's query and lost counts are kept saturated at this
typedef struct {
    int known; uint64_t v;      // known: its value
    int pend, fresh, copied;    // in flight; a reset came before its segment; its query's result is copied into the predicate buffer ahead of the condition
    uint32_t nq, lost;          // its segment's occlusion queries and draws counted 1
} rcg_side;
// mode: 0 draws when the two counts are equal, 1 when they differ (NVN RENDER_IF_EQUAL / RENDER_IF_NOT_EQUAL). gpu: 0 the switch off (only two known records decide),
// 1 on without a predicate buffer, 2 on with it. Returns RCG_*; RCG_UNKNOWN sets *why (RCGW_*); RCG_GPU sets *side (0 a, 1 b: the record whose query predicates)
// and *inverted (draw only when the query counted no sample)
static inline int rcg_decide(uint32_t mode, rcg_side a, rcg_side b, int gpu, int *why, int *side, int *inverted) {
    *why = RCGW_N; *side = 0; *inverted = 0;
    if (a.known && b.known) { int eq = a.v == b.v; return (mode ? !eq : eq) ? RCG_DRAW : RCG_SKIP; }
    if (!gpu) { *why = RCGW_OFF; return RCG_UNKNOWN; }
    if (a.pend && b.pend) { *why = RCGW_BOTH; return RCG_UNKNOWN; }
    int pa = a.pend && b.known, pb = b.pend && a.known;
    if (!pa && !pb) { *why = RCGW_CONST; return RCG_UNKNOWN; }
    rcg_side p = pa ? a : b; uint64_t k = pa ? b.v : a.v;
    if (k < p.lost) return mode ? RCG_DRAW : RCG_SKIP;   // the in-flight count is at least lost: the counts differ, whatever the GPU finds
    if (!p.fresh) { *why = RCGW_CHAIN; return RCG_UNKNOWN; }
    if (p.lost >= RCG_SAT || p.nq >= RCG_SAT) { *why = RCGW_COUNT; return RCG_UNKNOWN; }
    if (!p.nq) { int eq = k == p.lost; return (mode ? !eq : eq) ? RCG_DRAW : RCG_SKIP; }   // no query: the count is lost exactly
    if (k != p.lost) { *why = RCGW_COUNT; return RCG_UNKNOWN; }   // equal only for one nonzero sample count: no zero test
    if (p.nq > 1) { *why = RCGW_SPLIT; return RCG_UNKNOWN; }      // equal only when every query read 0: one predicate tests one
    if (gpu < 2) { *why = RCGW_NOGPU; return RCG_UNKNOWN; }
    if (!p.copied) { *why = RCGW_ORDER; return RCG_UNKNOWN; }
    *side = pa ? 0 : 1; *inverted = mode == 0;   // equal counts: the query read 0
    return RCG_GPU;
}
// A non-inverted single draw can pass the copied 32-bit query count directly to vkCmdDraw*IndirectCount with maxDrawCount=1 (min(samples, 1)).
static inline int rcg_use_count(int supported, int single, int inverted) { return supported && single && !inverted; }
// The predicate buffer has one word a query of the ring of n: query s's copy is there for a condition recorded now when it was copied (lo <= s < copied) and query
// s + n, which would copy over it, has not begun (head: the next query's sequence number)
static inline int rcg_slot_holds(uint64_t s, uint64_t lo, uint64_t copied, uint64_t head, uint64_t n) { return s >= lo && s < copied && s + n >= head; }
#endif
