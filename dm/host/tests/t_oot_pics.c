// android/bntx_pics.h: pictures by name out of a BNTX handed over in pieces. By hand on a real file: build/t_oot_pics <file.bntx> <out> <name>...
#include <assert.h>
#include "../android/bntx_pics.h"

static uint8_t *g; static size_t g_n;
static void w16(size_t at, uint16_t v) { memcpy(g + at, &v, 2); }
static void w32(size_t at, uint32_t v) { memcpy(g + at, &v, 4); }
static void w64(size_t at, uint64_t v) { memcpy(g + at, &v, 8); }
// Where byte x of row y of a picture stands, written out from the order's own description (not from the code under test)
static size_t place(uint32_t x, uint32_t y, uint32_t row, uint32_t tall) {
    static const int kx[4] = {0, 64, 256, 320}, ky[8] = {0, 16, 32, 48, 128, 144, 160, 176}; uint32_t gobs = (row + 63) / 64;
    return ((size_t)(y / (8 * tall)) * gobs * tall + (size_t)(x / 64) * tall + y / 8 % tall) * 512 + kx[x % 64 / 16] + ky[y % 8] + x % 16;
}
static void tex(int i, const char *name, uint32_t w, uint32_t h, uint32_t fmt, uint32_t th, uint64_t data) {
    size_t o = 0x400 + 0x100 * i, nm = 0x2000 + 0x80 * i, mp = 0x3000 + 8 * i; w64(0x200 + 8 * i, o); memcpy(g + o, "BRTI", 4); w32(o + 0x1c, fmt); w32(o + 0x24, w); w32(o + 0x28, h); w32(o + 0x34, th);
    w64(o + 0x60, nm); w16(nm, (uint16_t)strlen(name)); strcpy((char *)g + nm + 2, name); w64(o + 0x70, mp); w64(mp, data);
}
static uint8_t byte_of(int i, uint32_t x, uint32_t y) { return (uint8_t)(x * 7 + y * 13 + i * 31 + 1); }
static void fill(int i, uint32_t row, uint32_t rows, uint32_t tall, uint64_t data) { for (uint32_t y = 0; y < rows; y++) for (uint32_t x = 0; x < row; x++) g[data + place(x, y, row, tall)] = byte_of(i, x, y); }

static int by_hand(int argc, char **argv) {
    FILE *f = fopen(argv[1], "rb"); if (!f) return 1;
    char names[8192] = ""; for (int i = 3; i < argc; i++) { strcat(names, argv[i]); strcat(names, "\n"); }
    static bntx_pics s; assert(bntx_pics_open(&s, names)); static uint8_t b[1 << 20]; size_t n, all = 0; while ((n = fread(b, 1, sizeof b, f)) > 0) { all += n; if (bntx_pics_feed(&s, b, n)) break; }
    FILE *o = fopen(argv[2], "wb"); int r = o ? bntx_pics_write(&s, o) : -1; if (o) fclose(o); fclose(f); printf("%d of %d, %zu bytes read, bad %d\n", r, s.n, all, s.bad); bntx_pics_close(&s); return r != s.n;
}

int main(int argc, char **argv) {
    if (argc > 3) return by_hand(argc, argv);
    g_n = 8u << 20; g = calloc(1, g_n); memcpy(g, "BNTX", 4); w32(0x24, 4); w64(0x28, 0x200);
    uint64_t A = 0x10000, B = (2u << 20) - 0x1000, C = 5u << 20;   // in the head, across its end, after it
    tex(0, "Small^t", 40, 20, 0x2d06, 0, A); fill(0, 160, 5, 1, A);
    tex(1, "Across", 256, 256, 0x2d06, 2, B); fill(1, 1024, 64, 4, B);
    tex(2, "Mask", 9, 6, 0x1d01, 0, C); for (uint32_t y = 0; y < 2; y++) for (uint32_t x = 0; x < 3; x++) { uint8_t k[8] = {200, 60, 0, 0, 0, 0, 0, 0}; if (x == 1) { k[0] = 10; k[1] = 80; k[2] = 7; } for (int q = 0; q < 8; q++) g[C + place(x * 8 + q, y, 24, 1)] = k[q]; }
    tex(3, "Smaller", 8, 8, 0x2d06, 0, A + 0x4000);
    for (int step = 0; step < 3; step++) {
        static bntx_pics s; assert(bntx_pics_open(&s, "Across\nSmall\nMask\nNot there")); assert(s.n == 4);
        size_t piece = step == 0 ? g_n : step == 1 ? 1 << 20 : 77777; int done = 0; for (size_t at = 0; at < g_n && !done; at += piece) done = bntx_pics_feed(&s, g + at, g_n - at < piece ? g_n - at : piece);
        assert(done); assert(s.found == 3); assert(step == 0 || s.pos < g_n);
        FILE *f = tmpfile(); assert(bntx_pics_write(&s, f) == 3); long n = ftell(f); rewind(f); uint8_t *o = malloc((size_t)n); assert(fread(o, 1, (size_t)n, f) == (size_t)n); fclose(f);
        assert(!memcmp(o, "PICS", 4) && bp32(o + 4) == 3); size_t at = 8; const char *want[3] = {"Across", "Small", "Mask"}; uint32_t bytes[3] = {1024 * 64, 160 * 5, 9 * 6};
        for (int i = 0; i < 3; i++) {
            assert(!strcmp((char *)o + at, want[i])); assert(bp32(o + at + 64 + 20) == bytes[i]); const uint8_t *d = o + at + 88;
            if (i < 2) { uint32_t row = i ? 160 : 1024; for (uint32_t k = 0; k < bytes[i]; k++) assert(d[k] == byte_of(i ? 0 : 1, k % row, k / row)); }
            else { assert(bp32(o + at + 72) == 0x0201); for (int k = 0; k < 9 * 6; k++) { int x = k % 9, y = k / 9; int v = x / 4 == 1 ? (y % 4 == 0 && x == 4 ? 255 : y % 4 == 0 && x == 5 ? 10 : 10) : 200; assert(d[k] == v); } }
            at += 88 + bytes[i];
        }
        assert(at == (size_t)n); free(o); bntx_pics_close(&s);
    }
    {   // a file cut short: what is whole comes, the rest stays away; no BNTX at all
        static bntx_pics s; assert(bntx_pics_open(&s, "Small\nMask")); assert(!bntx_pics_feed(&s, g, 3u << 20)); FILE *f = tmpfile(); assert(bntx_pics_write(&s, f) == 1); fclose(f); bntx_pics_close(&s);
        uint8_t *z = calloc(1, 3u << 20); assert(bntx_pics_open(&s, "Small")); assert(bntx_pics_feed(&s, z, 3u << 20)); assert(s.bad); bntx_pics_close(&s); free(z); assert(!bntx_pics_open(&s, "")); bntx_pics_close(&s);
    }
    free(g); puts("t_oot_pics: ok"); return 0;
}
