// Pictures by name out of a BNTX file that is handed over in pieces, so a file of 240 MB unpacked costs its head and the wanted pictures only (oot_companion.c nxhost_game_pictures).
// Also the two steps the single-picture reader shares: a format's block size, and the Switch 2 block-linear order undone.
#pragma once
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static uint16_t bp16(const uint8_t *p) { uint16_t v; memcpy(&v, p, 2); return v; }
static uint32_t bp32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint64_t bp64(const uint8_t *p) { uint64_t v; memcpy(&v, p, 8); return v; }

// A format's block: its width and height in pixels, its bytes. 0: not one of these
static int bntx_fmt_info(uint32_t fmt, uint32_t *bw, uint32_t *bh, uint32_t *bpb) {
    uint32_t code = fmt >> 8;
    if (code == 0x0b) { *bw = 1; *bh = 1; *bpb = 4; return 1; }   // R8G8B8A8
    static const uint8_t astc_dims[][2] = {
        {4,4}, {5,4}, {5,5}, {6,5}, {6,6}, {8,5}, {8,6},
        {8,8}, {10,5}, {10,6}, {10,8}, {10,10}, {12,10}, {12,12}
    };
    if (code >= 0x2d && code <= 0x3a) {
        *bw = astc_dims[code - 0x2d][0];
        *bh = astc_dims[code - 0x2d][1];
        *bpb = 16;
        return 1;
    }
    return 0;
}

// w x h pixels in rows, malloc'd; th: log2 of a block's height in GOBs; tile 1: they are in rows already
static uint8_t *bntx_linear(const uint8_t *src, size_t avail, uint32_t w, uint32_t h, uint32_t bw, uint32_t bh_blk, uint32_t bpb, uint32_t th, int tile, size_t *lin_n) {
    uint32_t blocks_w = (w + bw - 1) / bw;
    uint32_t blocks_h = (h + bh_blk - 1) / bh_blk;
    uint32_t row_bytes = blocks_w * bpb;
    size_t lin_sz = (size_t)row_bytes * blocks_h;
    uint8_t *lin = (uint8_t *)calloc(1, lin_sz);
    if (!lin) return NULL;
    *lin_n = lin_sz;
    if (th > 5) th = 5;
    if (tile == 1) {
        size_t cp = lin_sz < avail ? lin_sz : avail;
        memcpy(lin, src, cp);
        return lin;
    }
    // Switch 2 (NVN2) GOB order (matches nvn_deswizzle.c kox2/koy2)
    static const uint16_t kox2[4] = {0, 64, 256, 320};
    static const uint16_t koy2[8] = {0, 16, 32, 48, 128, 144, 160, 176};
    uint32_t bh_gobs = 1u << th;
    uint64_t block = 512ull * bh_gobs;
    uint64_t gobs_x = (uint64_t)(row_bytes + 63) >> 6;
    uint32_t full_gx = row_bytes >> 6;
    uint32_t left = row_bytes & 63;
    for (uint32_t y = 0; y < blocks_h; y++) {
        uint32_t g8 = y & ~7u;
        uint32_t ry = y & 7u;
        uint64_t g_base = (uint64_t)(g8 >> (3 + th)) * gobs_x * block
                        + (uint64_t)((g8 & (8u * bh_gobs - 1u)) >> 3) * 512ull;
        uint8_t *dst_row = lin + (size_t)y * row_bytes;
        for (uint32_t gx = 0; gx < full_gx; gx++) {
            uint64_t off = g_base + (uint64_t)gx * block;
            if (off + 512 > avail) continue;
            const uint8_t *s = src + off + koy2[ry];
            uint8_t *o = dst_row + ((size_t)gx << 6);
            memcpy(o,      s + kox2[0], 16);
            memcpy(o + 16, s + kox2[1], 16);
            memcpy(o + 32, s + kox2[2], 16);
            memcpy(o + 48, s + kox2[3], 16);
        }
        if (left) {
            uint64_t off = g_base + (uint64_t)full_gx * block;
            if (off + 512 <= avail) {
                const uint8_t *s = src + off + koy2[ry];
                uint8_t *o = dst_row + ((size_t)full_gx << 6);
                for (uint32_t q = 0; q * 16 < left; q++) {
                    size_t n = left - q * 16 < 16 ? left - q * 16 : 16;
                    memcpy(o + q * 16, s + kox2[q], n);
                }
            }
        }
    }
    return lin;
}

// BC4 blocks in rows into one byte a pixel, malloc'd
static uint8_t *bntx_bc4(const uint8_t *b, uint32_t w, uint32_t h) {
    uint8_t *o = malloc((size_t)w * h); if (!o) return NULL;
    uint32_t bw = (w + 3) / 4;
    for (uint32_t y = 0; y < h; y += 4) for (uint32_t x = 0; x < w; x += 4) {
        const uint8_t *s = b + 8ull * ((size_t)(y / 4) * bw + x / 4); int a = s[0], z = s[1]; uint8_t v[8] = {s[0], s[1]};
        if (a > z) for (int i = 1; i < 7; i++) v[i + 1] = (uint8_t)(((7 - i) * a + i * z + 3) / 7);
        else { for (int i = 1; i < 5; i++) v[i + 1] = (uint8_t)(((5 - i) * a + i * z + 2) / 5); v[6] = 0; v[7] = 255; }
        uint64_t k = 0; for (int i = 0; i < 6; i++) k |= (uint64_t)s[2 + i] << (8 * i);
        for (uint32_t j = 0; j < 4 && y + j < h; j++) for (uint32_t i = 0; i < 4 && x + i < w; i++) o[(size_t)(y + j) * w + x + i] = v[k >> (3 * (4 * j + i)) & 7];
    }
    return o;
}

#define BNTX_HEAD (2u << 20)      // the names and places of a file's pictures come first (737 KB of them for Ocarina's 878); more than this is taken for no such file
#define BNTX_PICS 128
typedef struct { char name[64]; uint32_t w, h, fmt, th, tile; uint64_t at; size_t need, got; uint8_t *raw; } bntx_pic;
typedef struct { bntx_pic p[BNTX_PICS]; int n, found, bad; uint8_t *head; size_t head_n; uint64_t pos; int read; } bntx_pics;

// names: one a line
static int bntx_pics_open(bntx_pics *s, const char *names) {
    memset(s, 0, sizeof *s); s->head = malloc(BNTX_HEAD); if (!s->head) return 0;
    for (const char *q = names; *q && s->n < BNTX_PICS;) { size_t l = strcspn(q, "\n"); if (l && l < sizeof s->p[0].name) { memcpy(s->p[s->n].name, q, l); s->n++; } q += l; if (*q) q++; }
    return s->n > 0;
}
static void bntx_pics_close(bntx_pics *s) { for (int i = 0; i < s->n; i++) free(s->p[i].raw); free(s->head); memset(s, 0, sizeof *s); }

static void bntx_pics_take(bntx_pics *s, uint64_t at, const uint8_t *b, size_t n) {
    for (int i = 0; i < s->n; i++) {
        bntx_pic *p = &s->p[i]; if (!p->raw || at + n <= p->at || at >= p->at + p->need) continue;
        uint64_t a = at > p->at ? at : p->at, z = at + n < p->at + p->need ? at + n : p->at + p->need;
        memcpy(p->raw + (a - p->at), b + (a - at), (size_t)(z - a)); p->got += (size_t)(z - a);
    }
}
static void bntx_pics_head(bntx_pics *s) {
    const uint8_t *d = s->head; size_t sz = s->head_n; s->read = 1;
    if (sz < 0x38 || memcmp(d, "BNTX", 4)) { s->bad = 1; return; }
    uint32_t n = bp32(d + 0x24); uint64_t arr = bp64(d + 0x28); if (arr >= sz || n > (sz - arr) / 8) { s->bad = 2; return; }
    for (uint32_t i = 0; i < n; i++) {
        uint64_t o = bp64(d + arr + 8ull * i); if (o > sz || sz - o < 0x78 || memcmp(d + o, "BRTI", 4)) continue;
        uint64_t nm = bp64(d + o + 0x60); if (nm > sz || sz - nm < 4) continue;
        for (int j = 0; j < s->n; j++) {
            bntx_pic *p = &s->p[j]; size_t l = strlen(p->name); if (p->raw || sz - nm < l + 3 || memcmp(d + nm + 2, p->name, l) || (d[nm + 2 + l] && d[nm + 2 + l] != '^')) continue;
            p->tile = bp16(d + o + 0x12); p->fmt = bp32(d + o + 0x1c); p->w = bp32(d + o + 0x24); p->h = bp32(d + o + 0x28); p->th = bp32(d + o + 0x34); if (p->th > 5) p->th = 5;
            uint32_t bw, bh, bpb; if (p->fmt >> 8 == 0x1d) { bw = bh = 4; bpb = 8; } else if (!bntx_fmt_info(p->fmt, &bw, &bh, &bpb)) continue;
            if (!p->w || !p->h || p->w > 8192 || p->h > 8192) continue;
            uint64_t m = bp64(d + o + 0x70); if (m > sz || sz - m < 8) continue;
            uint32_t row = (p->w + bw - 1) / bw * bpb, rows = (p->h + bh - 1) / bh, tall = 8u << p->th; p->at = bp64(d + m);
            p->need = p->tile == 1 ? (size_t)row * rows : (size_t)((row + 63) / 64) * 64 * ((rows + tall - 1) / tall) * tall; p->raw = calloc(1, p->need); if (p->raw) s->found++;
        }
    }
    bntx_pics_take(s, 0, d, sz);
}
// The next n bytes of the file. 1: that will do, nothing wanted comes later
static int bntx_pics_feed(bntx_pics *s, const uint8_t *b, size_t n) {
    while (n) {
        if (!s->read) {
            size_t k = BNTX_HEAD - s->head_n < n ? BNTX_HEAD - s->head_n : n; memcpy(s->head + s->head_n, b, k); s->head_n += k; s->pos += k; b += k; n -= k;
            if (s->head_n == BNTX_HEAD) { bntx_pics_head(s); if (s->bad) return 1; }
        } else { bntx_pics_take(s, s->pos, b, n); s->pos += n; n = 0; }
    }
    if (!s->read) return 0;
    for (int i = 0; i < s->n; i++) if (s->p[i].raw && s->pos < s->p[i].at + s->p[i].need) return 0;
    return 1;
}
// What was found goes to f: "PICS", how many, then for each its name (64), w, h, format, block width and height, its bytes' count and the bytes in rows. A BC4 picture becomes one byte a pixel
// (format 0x0201). Returns how many
static int bntx_pics_write(bntx_pics *s, FILE *f) {
    if (!s->read && s->head_n) bntx_pics_head(s);
    uint32_t count = 0; long top = ftell(f); if (fwrite("PICS", 1, 4, f) != 4 || fwrite(&count, 4, 1, f) != 1) return -1;
    for (int i = 0; i < s->n; i++) {
        bntx_pic *p = &s->p[i]; if (!p->raw || p->got < p->need) continue;   // (a file cut short: that picture stays away)
        uint32_t bw = 4, bh = 4, bpb = 8; int bc4 = p->fmt >> 8 == 0x1d; if (!bc4) bntx_fmt_info(p->fmt, &bw, &bh, &bpb);
        size_t n = 0; uint8_t *lin = bntx_linear(p->raw, p->need, p->w, p->h, bw, bh, bpb, p->th, (int)p->tile, &n); free(p->raw); p->raw = NULL; if (!lin) return -1;
        if (bc4) { uint8_t *m = bntx_bc4(lin, p->w, p->h); free(lin); lin = m; n = (size_t)p->w * p->h; bw = bh = 1; if (!lin) return -1; }
        uint32_t v[6] = {p->w, p->h, bc4 ? 0x0201 : p->fmt, bw, bh, (uint32_t)n}; int ok = fwrite(p->name, 1, sizeof p->name, f) == sizeof p->name && fwrite(v, 4, 6, f) == 6 && fwrite(lin, 1, n, f) == n; free(lin);
        if (!ok) return -1;
        count++;
    }
    if (fseek(f, top + 4, SEEK_SET) || fwrite(&count, 4, 1, f) != 1 || fseek(f, 0, SEEK_END)) return -1;
    return (int)count;
}
