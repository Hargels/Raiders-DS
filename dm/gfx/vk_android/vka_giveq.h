// Pure FIFO queue and region-guard bookkeeping for asynchronous memory-pool give-back
// (vka_mem.c "Async give-back worker", DM_VK_UNPLACE_ASYNC). Free of Vulkan and pthreads
// so host unit tests (dm/host/tests/t_android_giveq.c) can check admission, bounds and FIFO fence waits.
#ifndef VKA_GIVEQ_H
#define VKA_GIVEQ_H
#include <stddef.h>
#include <stdint.h>

enum { VKGQ_CAP = 1024 };
#define VKGQ_MAX_BYTES ((size_t)(512ull << 20))

typedef struct {
    uintptr_t lo, hi;
} vkgq_region;

typedef struct {
    uint64_t fence;
    uint64_t queued_ns;
    size_t bytes;
    int nseg;
    uintptr_t min_lo, max_hi;
    void *payload;
} vkgq_batch;

typedef struct {
    vkgq_batch ring[VKGQ_CAP];
    uint64_t in, out;
    size_t queued_bytes;
} vkgq_ring;

static inline int vkgq_in_regions(const vkgq_region r[2], uintptr_t lo, uintptr_t hi) {
    if (hi <= lo) return 0;
    for (int i = 0; i < 2; i++) {
        if (r[i].lo < r[i].hi && lo >= r[i].lo && hi <= r[i].hi) return 1;
    }
    return 0;
}

static inline int vkgq_empty(const vkgq_ring *q) { return q->in == q->out; }
static inline uint64_t vkgq_depth(const vkgq_ring *q) { return q->in - q->out; }
static inline vkgq_batch vkgq_peek_at(const vkgq_ring *q, uint64_t offset) { return q->ring[(q->out + offset) % VKGQ_CAP]; }

static inline int vkgq_can_push(const vkgq_ring *q, int nseg, size_t bytes) {
    if (nseg <= 0 || nseg > VKGQ_CAP) return 0;
    if (q->in - q->out >= (uint64_t)VKGQ_CAP) return 0;
    if (bytes > VKGQ_MAX_BYTES || q->queued_bytes > VKGQ_MAX_BYTES - bytes) return 0;
    return 1;
}

static inline int vkgq_push(vkgq_ring *q, uint64_t fence, uint64_t queued_ns,
                            size_t bytes, int nseg, uintptr_t min_lo, uintptr_t max_hi, void *payload) {
    if (!vkgq_can_push(q, nseg, bytes)) return 0;
    q->ring[q->in % VKGQ_CAP] = (vkgq_batch){fence, queued_ns, bytes, nseg, min_lo, max_hi, payload};
    q->in++;
    q->queued_bytes += bytes;
    return 1;
}

static inline vkgq_batch vkgq_peek(const vkgq_ring *q) { return q->ring[q->out % VKGQ_CAP]; }

static inline void vkgq_pop(vkgq_ring *q) {
    if (q->in == q->out) return;
    size_t b = q->ring[q->out % VKGQ_CAP].bytes;
    q->queued_bytes = q->queued_bytes >= b ? q->queued_bytes - b : 0;
    q->out++;
}

// Highest fence in the FIFO prefix up to and including the last batch whose bounding span overlaps [lo, hi).
// Because vk-give drains batches in order, a waiter on [lo, hi) depends on every earlier batch's fence too.
static inline uint64_t vkgq_wait_fence(const vkgq_ring *q, uintptr_t lo, uintptr_t hi) {
    if (hi <= lo) return 0;
    uint64_t want = 0, prefix = 0;
    for (uint64_t i = q->out; i != q->in; i++) {
        const vkgq_batch *b = &q->ring[i % VKGQ_CAP];
        if (b->fence > prefix) prefix = b->fence;
        if (b->min_lo < hi && lo < b->max_hi) want = prefix;
    }
    return want;
}
#endif
