// vka_memclass.h: DM_MEM_CLASS_GB lowers MemTotal to the class's and MemAvailable by the difference
#include "../../gfx/vk_android/vka_memclass.h"
#include <stdio.h>
#define CHECK(c, ...) do { if (!(c)) { printf("t_android_memclass: FAIL " __VA_ARGS__); printf("\n"); return 1; } } while (0)
int main(void) {
    setenv("DM_MEM_CLASS_GB", "8", 1);   // (read once: set before the first call)
    uint64_t t, a;
    uint64_t c = vka_mc_class_bytes(); CHECK(c == (uint64_t)(8 * 0.93 * 1073741824.0), "class bytes %llu", (unsigned long long)c);
    t = 15255ull << 20; a = 9000ull << 20; vka_mc_adjust(&t, &a, 0);
    CHECK(t == c && a == (9000ull << 20) - ((15255ull << 20) - c), "bytes: total %llu avail %llu", (unsigned long long)t, (unsigned long long)a);
    t = 15255; a = 3000; vka_mc_adjust(&t, &a, 20); CHECK(t == c >> 20 && a == 0, "MiB: total %llu avail %llu (floored at 0)", (unsigned long long)t, (unsigned long long)a);
    t = 6000; a = 1000; vka_mc_adjust(&t, &a, 20); CHECK(t == 6000 && a == 1000, "a smaller phone: changed");
    printf("t_android_memclass: ok\n"); return 0;
}
