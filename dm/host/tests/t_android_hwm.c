// The recent peak (dm/gfx/vk_android/vka_hwm.h): held for the window and the one after it, then it falls to what is noted since
#include <stdio.h>
#include "../../gfx/vk_android/vka_hwm.h"

static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %s:%d: ", __FILE__, __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

int main(void) {
    vkhw h = {{0, 0}, 1000};
    CHECK(vkhw_note(&h, 1000, 100, 50) == 50, "first note");
    CHECK(vkhw_note(&h, 1050, 100, 20) == 50, "a lower note in the same window keeps the peak");
    CHECK(vkhw_note(&h, 1120, 100, 10) == 50, "next window: the last window's peak still counts");
    CHECK(vkhw_note(&h, 1230, 100, 10) == 10, "two windows on: the old peak is gone");
    CHECK(vkhw_note(&h, 1240, 100, 70) == 70, "a higher note raises it at once");
    CHECK(vkhw_note(&h, 1600, 100, 5) == 5, "after a long quiet span nothing old is kept");
    h = (vkhw){0};
    CHECK(vkhw_idle_cap(&h, 64, 192, 1000, 100, 256, 0) == 64, "active peak leaves no idle demand");
    CHECK(vkhw_idle_cap(&h, 64, 192, 1010, 100, 32, 0) == 192, "idle allowance is capped");
    CHECK(vkhw_idle_cap(&h, 64, 192, 1020, 100, 32, 1) == 64, "memory warning releases excess idle blocks");
    CHECK(vkhw_idle_cap(&h, 64, 192, 1030, 100, 32, 0) == 64, "pre-warning demand does not refill the idle cache");
    CHECK(vkhw_idle_cap(&h, 32, 192, 1040, 0, 512, 0) == 32, "explicit idle budget takes precedence");
    printf("t_android_hwm: %s (%d failures)\n", fails ? "FAIL" : "ok", fails);
    return fails != 0;
}
