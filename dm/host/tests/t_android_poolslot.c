// The pool tables' slots on the Android replay (dm/gfx/vk_android/vka_poolslot.h): a slot is written only when the view it would get is another than it holds, judged by
// the view handle and its image's serial, and a write over a known view counts as a change (a slot rewritten while parts that may read it are on the GPU)
#include "../../gfx/vk_android/vka_poolslot.h"
#include <stdio.h>

static int g_fail;
#define CHECK(c, ...) do { if (!(c)) { g_fail++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void) {
    CHECK(vkps_current(17, 17), "the current registration can publish");
    CHECK(!vkps_current(17, 18), "a later registration invalidates its pending descriptor, even for the same image");
    vkps t = {0}; const void *old = (const void *)1;
    int a = 0, b = 0; const void *va = &a, *vb = &b;
    CHECK(vkps_put(&t, 5, va, 10, &old) == 1 && old == NULL && t.writes == 1 && t.changes == 0, "a first write: written, no change");
    CHECK(vkps_put(&t, 5, va, 10, &old) == 0 && t.writes == 1, "the same view again: not written");
    CHECK(vkps_put(&t, 5, vb, 10, &old) == 1 && old == va && t.changes == 1, "another view of the same image: written, a change");
    CHECK(vkps_put(&t, 5, vb, 11, &old) == 1 && old == vb && t.changes == 2, "the same handle of a new image (a handle reused after its image went): written");
    CHECK(vkps_put(&t, 5, NULL, 0, &old) == 0 && t.e[5].v == vb, "no view: nothing written, the slot keeps what it holds");
    CHECK(vkps_put(&t, 3000000, va, 1, &old) == 1 && t.n > 3000000 && t.e[5].v == vb && t.e[5].serial == 11, "a high ID: the table grows, earlier slots kept");
    CHECK(vkps_put(&t, 4096, va, 1, NULL) == 1 && vkps_put(&t, 4096, va, 1, NULL) == 0, "without old");
    // A slot's image replaced by a new one (vkps_late, vkps_serial; Asterwake's cases, Link-248/asterwake, GPL): put off only while parts older than the new image's first content
    // are on the GPU (the slot here holds serial 11 from the write above)
    CHECK(vkps_serial(&t, 5) == 11 && vkps_serial(&t, 6) == 0 && vkps_serial(&t, 0x7fffffff) == 0, "a slot's serial; 0 for a slot never written or beyond the table");
    // The images about to go that a slot still names (vkps_named): found by serial in any slot, whatever its low bits share with others
    {
        vkps q = {0}; const uint64_t ser[5] = {7, 40, 65543, 65576, 900000}; uint8_t hit[5] = {0}; int v[4];
        CHECK(vkps_named(&q, ser, 5, hit, NULL, 0) == 0, "an empty table names nothing");
        vkps_put(&q, 3, &v[0], 40, NULL); vkps_put(&q, 5000, &v[1], 900000, NULL); vkps_put(&q, 5001, &v[1], 900000, NULL); vkps_put(&q, 9, &v[2], 7 + 65536 * 2, NULL);
        CHECK(vkps_named(&q, ser, 5, hit, NULL, 0) == 2 && !hit[0] && hit[1] && !hit[2] && !hit[3] && hit[4], "two of five named, one of them by two slots; a serial with the same low bits is not one of them");
        CHECK(vkps_clear(&q, 3) == 1 && vkps_clear(&q, 3) == 0 && vkps_clear(&q, 1u << 30) == 0 && !vkps_serial(&q, 3), "a slot is emptied once, one past the table never"); (void)v[3];
        memset(hit, 0, 5);
        CHECK(vkps_named(&q, ser, 5, hit, NULL, 0) == 1 && !hit[1], "its slot emptied: no longer named");
        {
            static uint32_t last[8192]; last[5001] = 90; memset(hit, 0, 5);
            CHECK(vkps_named(&q, ser, 5, hit, last, 80) == 1 && hit[4] == 2, "one of its two slots read lately: in use");
            memset(hit, 0, 5); CHECK(vkps_named(&q, ser, 5, hit, last, 91) == 1 && hit[4] == 1, "read before that: only named");
        }
        CHECK(vkps_find(ser, 5, 65576) == 3 && vkps_find(ser, 5, 8) == -1 && vkps_find(ser, 0, 7) == -1, "the list's places");
        CHECK(vkps_put(&q, 3, &v[0], 40, NULL) == 1, "the same view into an emptied slot: written again");
        vkps_free(&q);
    }
    CHECK(vkps_late(11, 12, 100, 98) == 1, "another image whose first content is in part 100 while part 99 is not done: put off");
    CHECK(vkps_late(11, 12, 100, 99) == 0 && vkps_late(11, 12, 100, 150) == 0, "every older part done: written at once");
    CHECK(vkps_late(0, 12, 100, 98) == 0 && vkps_late(11, 0, 100, 98) == 0, "from or to the null view: written at once");
    CHECK(vkps_late(11, 11, 100, 98) == 0 && vkps_late(11, 12, 0, 98) == 0, "the same image, or a first content not known: written at once");
    vkps_free(&t);
    if (g_fail) { printf("t_android_poolslot: %d FAILED\n", g_fail); return 1; }
    printf("PASS: pool table slots (vka_poolslot.h): written only when their view changes, changes counted\n");
    return 0;
}
