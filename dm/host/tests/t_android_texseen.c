// vka_texseen.h: the set of textures seen at an arrival, its keys and its file
#include "../../gfx/vk_android/vka_texseen.h"
#include <stdlib.h>
#include <unistd.h>
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); return 1; } } while (0)
static vts_set a, b;
int main(void) {
    char dir[] = "/tmp/texseenXXXXXX", p[64], q[80]; CHECK(mkdtemp(dir)); snprintf(p, sizeof p, "%s/s.bin", dir);
    uint8_t pg[4096] = {0}; uint64_t k0 = vts_mix(7, pg, sizeof pg); pg[4095] = 1; CHECK(vts_mix(7, pg, sizeof pg) != k0); CHECK(vts_mix(7, pg, 5) != vts_mix(7, pg, 6));
    CHECK(!vts_has(&a, 5) && !vts_has(&a, 0) && !vts_add(&a, 0));
    CHECK(!vts_load(&a, p));   // no file
    for (uint64_t i = 1; i <= 5000; i++) CHECK(vts_add(&a, vts_mix(1ull << 40, &i, 8)));
    uint64_t i = 9; CHECK(!vts_add(&a, vts_mix(1ull << 40, &i, 8)) && a.n == 5000 && a.changed);
    CHECK(vts_save(&a, p) && !a.changed && vts_load(&b, p) == 5000);
    for (i = 1; i <= 5000; i++) CHECK(vts_has(&b, vts_mix(1ull << 40, &i, 8)));
    i = 5001; CHECK(!vts_has(&b, vts_mix(1ull << 40, &i, 8)));
    FILE *f = fopen(p, "r+b"); fseek(f, 1000, SEEK_SET); fputc(0x5a, f); fputc(0xa5, f); fclose(f);   // damaged: empty
    CHECK(!vts_load(&b, p) && !b.n && !vts_has(&b, vts_mix(1ull << 40, &i, 8)));
    CHECK(vts_save(&a, p) && !truncate(p, 20000)); memset(&b, 0, sizeof b); CHECK(!vts_load(&b, p) && !b.n);   // cut
    for (i = 1; i <= VTS_N; i++) vts_add(&a, vts_mix(3ull << 40, &i, 8));   // full: no more, and a look still ends
    CHECK(a.n == VTS_MAX && !vts_has(&a, 0x1234567)); memset(&b, 0, sizeof b); CHECK(vts_save(&a, p) && vts_load(&b, p) == VTS_MAX);
    snprintf(q, sizeof q, "%s.new", p); CHECK(remove(q)); remove(p); remove(dir);
    puts("ok"); return 0;
}
