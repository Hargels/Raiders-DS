// SPDX-License-Identifier: MIT
// Which area's map the game's own minimap shows (0400486024DEC000, oot_companion.c). The game opens a map file only the first time it needs it and keeps the texture, so a
// walk back into an area opens nothing. The minimap pane's texture (its registration serial, never reused) is tied to the map file opened before it first showed; when the
// pane goes back to a texture seen before, that file's area is the current one again. Pure: dm/host/tests/t_oot_mapsel.c
#ifndef OOT_MAPSEL_H
#define OOT_MAPSEL_H
#include <stdint.h>
#include <stdio.h>
#include <string.h>
enum { MAPSEL_N = 48, MAPSEL_HOLD = 8 };   // HOLD: frames a texture must stay before it counts (a fade between two maps draws both)
typedef struct { uint64_t serial; char area[64], path[128]; } mapsel_ent;
typedef struct { mapsel_ent e[MAPSEL_N]; int n, next; char pa[64], pp[128]; int pend; uint64_t cur, cand; int run; } mapsel;
static inline void mapsel_open(mapsel *m, const char *area, const char *path) {   // the game opened a map file
    snprintf(m->pa, sizeof m->pa, "%s", area); snprintf(m->pp, sizeof m->pp, "%s", path); m->pend = 1;
}
static inline const mapsel_ent *mapsel_frame(mapsel *m, uint64_t serial) {   // the pane's texture this frame: the entry when it has just become another one that is known
    if (!serial) return NULL;
    if (serial != m->cand) { m->cand = serial; m->run = 1; return NULL; }
    if (m->run < MAPSEL_HOLD && ++m->run < MAPSEL_HOLD) return NULL;
    if (serial == m->cur) return NULL;
    m->cur = serial;
    for (int i = 0; i < m->n; i++) if (m->e[i].serial == serial) return &m->e[i];
    if (!m->pend) return NULL;   // (shown before any file was seen)
    mapsel_ent *e = &m->e[m->n < MAPSEL_N ? m->n++ : m->next++ % MAPSEL_N];
    e->serial = serial; snprintf(e->area, sizeof e->area, "%s", m->pa); snprintf(e->path, sizeof e->path, "%s", m->pp); m->pend = 0;
    return e;
}
#endif
