// The companion's current area from the minimap's texture (dm/host/android/oot_mapsel.h)
#include "../android/oot_mapsel.h"
static int bad;
#define CK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); bad++; } } while (0)
static const mapsel_ent *show(mapsel *m, uint64_t s, int n) { const mapsel_ent *r = NULL; while (n--) { const mapsel_ent *e = mapsel_frame(m, s); if (e) r = e; } return r; }
int main(void) {
    static mapsel m; const mapsel_ent *e;
    CK(!show(&m, 5, 20));                                  // no file seen yet
    mapsel_open(&m, "Field", "f"); CK(!show(&m, 5, 20));   // the old picture still up
    e = show(&m, 10, 20); CK(e && !strcmp(e->area, "Field") && !strcmp(e->path, "f"));
    mapsel_open(&m, "Ranch", "r"); e = show(&m, 11, 20); CK(e && !strcmp(e->area, "Ranch"));
    CK(!show(&m, 11, 100));                                // no news while it stays
    e = show(&m, 10, 20); CK(e && !strcmp(e->area, "Field"));   // the walk back, no file opened: the report of 2.0.725
    e = show(&m, 11, 20); CK(e && !strcmp(e->area, "Ranch"));
    for (int i = 0; i < 40; i++) CK(!mapsel_frame(&m, i & 1 ? 10 : 11) || i > 40);   // both drawn in a fade: nothing
    CK(!show(&m, 0, 20));
    mapsel_open(&m, "Field", "f2"); e = show(&m, 12, 20); CK(e && !strcmp(e->area, "Field") && !strcmp(e->path, "f2"));   // dropped and loaded again: a new texture
    for (int i = 0; i < 100; i++) { char a[16]; snprintf(a, sizeof a, "A%d", i); mapsel_open(&m, a, ""); e = show(&m, 100 + (uint64_t)i, 9); CK(e && !strcmp(e->area, a)); }
    e = show(&m, 198, 20); CK(e && !strcmp(e->area, "A98"));
    printf(bad ? "FAILED %d\n" : "ok\n", bad); return bad != 0;
}
