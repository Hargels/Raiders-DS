// Host unit test for dm/gfx/vk_android/vka_giveq.h (async pool give-back FIFO & region bounds).
#include "../gfx/vk_android/vka_giveq.h"
#include <stdio.h>

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fprintf(stderr, "FAIL %s:%d: ", __FILE__, __LINE__); fprintf(stderr, __VA_ARGS__); fputc('\n', stderr); fails++; } } while (0)

int main(void) {
    const vkgq_region reg[2] = {{0x100000, 0x200000}, {0x400000, 0x600000}};
    CHECK(vkgq_in_regions(reg, 0x100000, 0x110000), "range inside heap accepted");
    CHECK(vkgq_in_regions(reg, 0x400000, 0x600000), "exact alias region accepted");
    CHECK(!vkgq_in_regions(reg, 0x0f0000, 0x110000), "range starting before heap rejected");
    CHECK(!vkgq_in_regions(reg, 0x1f0000, 0x210000), "range crossing heap end rejected");
    CHECK(!vkgq_in_regions(reg, 0x200000, 0x300000), "range outside heap/alias rejected");
    CHECK(!vkgq_in_regions(reg, 0x100000, 0x100000), "empty range rejected");

    vkgq_ring q = {0};
    CHECK(vkgq_empty(&q), "new ring starts empty");
    CHECK(vkgq_push(&q, 10, 100, 128 << 20, 1, 0x100000, 0x140000, (void *)1), "first batch admitted");
    CHECK(vkgq_push(&q, 7, 200, 128 << 20, 1, 0x400000, 0x440000, (void *)2), "second batch admitted");
    CHECK(vkgq_push(&q, 15, 300, 256 << 20, 2, 0x150000, 0x190000, (void *)3), "third batch fills 512 MiB cap");
    CHECK(!vkgq_can_push(&q, 1, 4096), "512 MiB byte cap rejects overflow");
    CHECK(vkgq_wait_fence(&q, 0x410000, 0x420000) == 10, "FIFO prefix fence carries earlier batch's higher fence");
    CHECK(vkgq_wait_fence(&q, 0x160000, 0x170000) == 15, "later batch returns its own higher fence");
    CHECK(vkgq_wait_fence(&q, 0x500000, 0x510000) == 0, "non-overlapping range waits for no fence");

    vkgq_batch head = vkgq_peek(&q);
    CHECK(head.fence == 10 && head.payload == (void *)1, "peek returns FIFO head");
    CHECK(vkgq_depth(&q) == 3, "depth reports three queued batches");
    CHECK(vkgq_peek_at(&q, 1).fence == 7 && vkgq_peek_at(&q, 2).fence == 15, "peek_at inspects consecutive queued batches");
    vkgq_pop(&q);
    CHECK(q.queued_bytes == (384 << 20), "pop subtracts batch bytes");
    CHECK(vkgq_wait_fence(&q, 0x410000, 0x420000) == 7, "after head pops, second batch needs only fence 7");
    CHECK(vkgq_push(&q, 20, 400, 128 << 20, 1, 0x450000, 0x460000, (void *)4), "space reclaimed allows next push");

    while (!vkgq_empty(&q)) vkgq_pop(&q);
    CHECK(q.queued_bytes == 0, "drained queue has zero bytes");
    for (int i = 0; i < VKGQ_CAP; i++) CHECK(vkgq_push(&q, (uint64_t)(i + 1), 0, 4096, 1, 0x100000, 0x101000, NULL), "fill ring slot %d", i);
    CHECK(!vkgq_can_push(&q, 1, 4096), "full ring rejects 1025th batch");
    if (!fails) printf("t_android_giveq: ok\n");
    return fails != 0;
}
