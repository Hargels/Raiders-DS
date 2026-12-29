// The starter list's format and marker (dm/gfx/vk_android/vka_starter.h)
#include <stdio.h>
#include <stdlib.h>
#include "../../gfx/vk_android/vka_starter.h"
static int bad; 
#define CK(c) do { if (!(c)) { printf("FAIL %d: %s\n", __LINE__, #c); bad++; } } while (0)
int main(void) {
    uint8_t b[512]; memset(b, 0, sizeof b);
    sthdr h = {{'N','X','S','T','A','R','T','1'}, 2, 3, 12, 77}; memcpy(b, &h, sizeof h);
    size_t o = sizeof h; memset(b + o, 1, 12); memset(b + o + 16, 2, 12); o += 32;
    strec r[3] = {{1, 0, {5, 6, 0}}, {ST_COMPUTE, 0, {9, 0, 0}}, {2, 0, {5, 6, 0}}}; memcpy(b + o, r, sizeof r); o += sizeof r;
    stlist l; strec q; const uint8_t *body;
    CK(st_open(b, o, 77, 992, &l) && l.nrec == 3);
    CK(!st_open(b, o - 1, 77, 992, &l)); CK(!st_open(b, o + 8, 77, 992, &l)); CK(!st_open(b, o, 78, 992, &l)); CK(!st_open(b, o, 77, 8, &l)); CK(!st_open(b, 10, 77, 992, &l)); CK(!st_open(NULL, 0, 77, 992, &l));
    h.nrec = 0xffffffffu; memcpy(b, &h, sizeof h); CK(!st_open(b, o, 77, 992, &l)); h.nrec = 3; memcpy(b, &h, sizeof h);
    CK(st_open(b, o, 77, 992, &l));
    CK(st_get(&l, 0, &q, &body) && body && body[0] == 2 && q.key[1] == 6);
    CK(st_get(&l, 1, &q, &body) && !body && q.key[0] == 9);
    CK(!st_get(&l, 2, &q, &body)); CK(!st_get(&l, 3, &q, &body));
    char s[160]; st_mark_print(s, sizeof s, 1, 2, 3, 40);
    CK(st_mark_parse(s, 1, 2, 3, 100) == 40); CK(st_mark_parse(s, 1, 2, 3, 30) == 30); CK(!st_mark_parse(s, 1, 2, 4, 100)); CK(!st_mark_parse(s, 1, 9, 3, 100)); CK(!st_mark_parse("x", 1, 2, 3, 100)); CK(!st_mark_parse(NULL, 1, 2, 3, 100));
    CK(st_threads(5200, 5) == 4); CK(st_threads(5200, 2) == 2); CK(st_threads(3600, 0) == 3); CK(st_threads(1000, 5) == 1);
    const char *f = getenv("STARTER_BIN");   // the generated list, when the test tool names it
    if (f) { FILE *fp = fopen(f, "rb"); static uint8_t d[4 << 20]; size_t n = fp ? fread(d, 1, sizeof d, fp) : 0; if (fp) fclose(fp);
        CK(st_open(d, n, 0x3710792d, 992, &l)); uint32_t ok = 0; for (uint32_t i = 0; i < l.nrec; i++) ok += st_get(&l, i, &q, &body); CK(l.nrec && ok == l.nrec); printf("%u records, %u states\n", l.nrec, l.nstate); }
    printf(bad ? "FAILED %d\n" : "ok\n", bad); return bad != 0;
}
