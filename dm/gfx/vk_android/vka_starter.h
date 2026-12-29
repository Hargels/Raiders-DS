// SPDX-License-Identifier: GPL-3.0-or-later
// The starter list (2.0.723): pipelines of a profile (dm/games/<id>/vk_starter.tsv, compiled into the profile library by dm/games/game.py seed) that a first start compiles
// into the driver's disk cache and does not keep. Shader library keys and Vulkan state only, no code. Free of Vulkan: dm/host/tests/t_android_starter.c checks it.
//   sthdr (magic NXSTART1, states, records, body: a state's vka_gkey bytes, layout: vka_pw_layout()), the states, each padded to 8, then the records
#ifndef VKA_STARTER_H
#define VKA_STARTER_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <stdio.h>
typedef struct { char magic[8]; uint32_t nstate, nrec, body, layout; } sthdr;
typedef struct { uint32_t state, pad; uint64_t key[3]; } strec;   // state: 0xffffffff a compute pipeline (key[0]); else vertex, fragment, geometry or 0
#define ST_COMPUTE 0xffffffffu
typedef struct { const uint8_t *states; const uint8_t *recs; uint32_t nstate, nrec, body, stride; } stlist;
static inline int st_open(const uint8_t *d, size_t len, uint32_t layout, size_t gkey_size, stlist *o) {   // 1 = the whole list is there and of this host's key layout
    sthdr h; memset(o, 0, sizeof *o);
    if (!d || len < sizeof h) return 0;
    memcpy(&h, d, sizeof h);
    if (memcmp(h.magic, "NXSTART1", 8) || h.layout != layout || !h.body || h.body > gkey_size) return 0;
    uint64_t stride = ((uint64_t)h.body + 7) & ~7ull;
    if (sizeof h + stride * h.nstate + (uint64_t)sizeof(strec) * h.nrec != len) return 0;
    o->states = d + sizeof h; o->recs = o->states + stride * h.nstate; o->nstate = h.nstate; o->nrec = h.nrec; o->body = h.body; o->stride = (uint32_t)stride;
    return 1;
}
static inline int st_get(const stlist *l, uint32_t i, strec *r, const uint8_t **body) {   // 0 = no such record or a state it does not hold
    if (i >= l->nrec) return 0;
    memcpy(r, l->recs + (size_t)i * sizeof *r, sizeof *r); *body = NULL;
    if (!r->key[0]) return 0;
    if (r->state == ST_COMPUTE) return 1;
    if (r->state >= l->nstate || !r->key[1]) return 0;
    *body = l->states + (size_t)r->state * l->stride;
    return 1;
}
// Where the last start stopped: the records before n are in the disk cache. The line names the list, the shader library and the driver, so a change of any starts at 0
static inline uint32_t st_mark_parse(const char *s, uint64_t list, uint64_t lib, uint64_t drv, uint32_t nrec) {
    unsigned long long a, b, c; unsigned n;
    if (!s || sscanf(s, "NXSTM1 %llx %llx %llx %u", &a, &b, &c, &n) != 4 || a != list || b != lib || c != drv) return 0;
    return n < nrec ? n : nrec;
}
static inline int st_mark_print(char *s, size_t z, uint64_t list, uint64_t lib, uint64_t drv, uint32_t n) {
    return snprintf(s, z, "NXSTM1 %llx %llx %llx %u\n", (unsigned long long)list, (unsigned long long)lib, (unsigned long long)drv, n);
}
// Compile threads for the memory left (MiB) and the performance cores: a compile takes the driver hundreds of MB at its worst
static inline int st_threads(uint64_t avail, int cores) {
    int n = avail >= 4500 ? 4 : avail >= 3500 ? 3 : avail >= 2500 ? 2 : 1;
    if (cores > 0 && n > cores) n = cores;
    return n;
}
#endif
