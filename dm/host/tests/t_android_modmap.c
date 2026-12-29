// Library parts keyed by module content (vka_modmap.h, adapted from Asterwake 1.2.0's test): the same words keep one ID across a module's destroy and remake (DM_VK_MOD_RELEASE),
// a handle the driver hands out again for other words gets the other ID, and deletions keep the probe chains whole
#include <assert.h>
#include <stdio.h>
#include "../../gfx/vk_android/vka_modmap.h"

int main(void) {
    static const uint32_t early[] = {0x07230203, 0x00010000, 0, 20, 0, 0x00030010, 1, 9};
    static const uint32_t late[] = {0x07230203, 0x00010000, 0, 20, 0};
    uint32_t rewritten[sizeof early / sizeof *early]; memcpy(rewritten, early, sizeof early); rewritten[7]++;
    uint64_t base = vka_mod_id(early, sizeof early), late_id = vka_mod_id(late, sizeof late);
    assert(base && late_id && base != late_id && base != vka_mod_id(rewritten, sizeof rewritten));

    vka_modmap m = {0};
    assert(!vka_modmap_get(&m, 10) && !vka_modmap_get(&m, 0));
    assert(vka_modmap_add(&m, 10, base) == 1 && vka_modmap_add(&m, 11, late_id) == 1);
    assert(vka_modmap_get(&m, 10) == base && vka_modmap_get(&m, 11) == late_id);
    assert(vka_modmap_add(&m, 10, base) == 1);   // the driver hands out a live handle again for the same words: counted
    vka_modmap_del(&m, 10);
    assert(vka_modmap_get(&m, 10) == base);      // one destroy of two: still listed
    vka_modmap_del(&m, 10); vka_modmap_del(&m, 11);
    assert(!m.n && !vka_modmap_get(&m, 10) && !vka_modmap_get(&m, 11));
    assert(vka_modmap_add(&m, 11, vka_mod_id(early, sizeof early)) == 1);   // given back and made again under another module's old handle
    assert(vka_modmap_get(&m, 11) == base);       // the same ID as before: its library parts are found again
    assert(vka_modmap_add(&m, 11, late_id) == 2 && vka_modmap_get(&m, 11) == late_id);   // listed with other words (a destroy bypassed the hook): the new words win
    vka_modmap_del(&m, 11);
    assert(!vka_modmap_get(&m, 11));

    uint64_t h[3]; int n = 0;   // handles whose probe chain wraps at the table's end
    for (uint64_t i = 16; n < 3; i += 16) if (vka_modmap_slot(&m, i) == m.cap - 1) h[n++] = i;
    for (int i = 0; i < 3; i++) assert(vka_modmap_add(&m, h[i], (uint64_t)i + 1) == 1);
    vka_modmap_del(&m, h[0]); vka_modmap_del(&m, h[1]);
    assert(!vka_modmap_get(&m, h[0]) && !vka_modmap_get(&m, h[1]) && vka_modmap_get(&m, h[2]) == 3);
    vka_modmap_del(&m, h[2]);

    for (uint64_t i = 1; i <= 4096; i++) assert(vka_modmap_add(&m, i << 4, i) == 1);   // (grows past 256)
    for (uint64_t i = 1; i <= 4096; i += 2) vka_modmap_del(&m, i << 4);
    for (uint64_t i = 1; i <= 4096; i++) assert(vka_modmap_get(&m, i << 4) == (i & 1 ? 0 : i));
    for (uint64_t i = 2; i <= 4096; i += 2) vka_modmap_del(&m, i << 4);
    assert(!m.n);
    free(m.e);
    puts("t_android_modmap: ok");
    return 0;
}
