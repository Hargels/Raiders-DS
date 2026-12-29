// vka_spv_quad_swap: a pixel shader's shuffles between the pixels of a quad as quad swaps (plain C, no Vulkan: unit-tested by dm/tools/tests/test_vka_quad_swap.py).
//
// Maxwell takes a derivative by hand with SHFL (the neighbour's value: lane ^ 1 beside, lane ^ 2 below) and FSWZADD. The translator writes the SHFL as a function that calls
// OpGroupNonUniformShuffle(x, (lane & 96) | ((lane & 31) ^ k)), k a constant each caller passes. A shuffle of any lane does not ask for helper invocations, and at a triangle's
// edge the neighbour is one: Mesa's Turnip ends them after the last instruction it knows to need them (ir3_legalize.c instr_mark_helpers has the quad operations, not SHFL), so
// the value read there is what the register last held. It also runs each such shuffle as a loop, a pass for each distinct distance. OpGroupNonUniformQuadSwap names the same
// neighbour, keeps the helpers and is one instruction. Taken: the fragment stage, 32-bit scalars, k a constant 1 to 3, or a parameter that is one in every call.
#include "vka_spvpatch.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { EntryPoint = 15, Capability = 17, TypeBool = 20, TypeInt = 21, TypeFloat = 22, Constant = 43, Function = 54, FunctionParameter = 55, FunctionEnd = 56, FunctionCall = 57,
       Load = 61, Decorate = 71, CopyObject = 83, Bitcast = 124, Select = 169, IEqual = 170, BitOr = 197, BitXor = 198, BitAnd = 199, Shuffle = 345, QuadSwap = 366,
       CapQuad = 68, Fragment = 4, DecBuiltIn = 11, LaneId = 41 };
typedef struct { const uint32_t *w; uint32_t bound; uint32_t *def; uint8_t *f; } qs_mod;   // def: word offset; f: 1 a 32-bit constant, 2 the lane's variable, 4 a 32-bit scalar type
typedef struct { size_t at; uint32_t k, seen; } qs_site;   // k: the constant, or the parameter's id with seen: which of 1 to 3 its callers pass

static const uint32_t *qs_ins(const qs_mod *m, uint32_t id, uint32_t op, uint32_t len) {
    const uint32_t *x = id < m->bound && m->def[id] ? m->w + m->def[id] : NULL; return x && (x[0] & 0xffff) == op && x[0] >> 16 >= len ? x : NULL;
}
static uint32_t qs_strip(const qs_mod *m, uint32_t id) {
    for (int n = 0; n < 16; n++) { const uint32_t *x = qs_ins(m, id, Bitcast, 4); if (!x) x = qs_ins(m, id, CopyObject, 4); if (!x) break; id = x[3]; }
    return id;
}
static int qs_const(const qs_mod *m, uint32_t id, uint32_t *v) { id = qs_strip(m, id); if (id >= m->bound || !(m->f[id] & 1)) return 0; *v = m->w[m->def[id] + 3]; return 1; }
static int qs_lane(const qs_mod *m, uint32_t id) { const uint32_t *x = qs_ins(m, qs_strip(m, id), Load, 4); return x && x[3] < m->bound && (m->f[x[3]] & 2); }
static int qs_masked(const qs_mod *m, uint32_t id, uint32_t mask) {   // lane & mask
    const uint32_t *x = qs_ins(m, qs_strip(m, id), BitAnd, 5); uint32_t c;
    return x && ((qs_lane(m, x[3]) && qs_const(m, x[4], &c) && c == mask) || (qs_lane(m, x[4]) && qs_const(m, x[3], &c) && c == mask));
}
// The other operand of an exclusive or with the lane (its low five bits, or whole), 0 when id is none
static uint32_t qs_xor(const qs_mod *m, uint32_t id, int whole) {
    const uint32_t *x = qs_ins(m, qs_strip(m, id), BitXor, 5); if (!x) return 0;
    for (int s = 0; s < 2; s++) if (whole ? qs_lane(m, x[3 + s]) : qs_masked(m, x[3 + s], 31)) return qs_strip(m, x[4 - s]);
    return 0;
}
static uint32_t qs_key(const qs_mod *m, uint32_t id) {
    uint32_t k = qs_xor(m, id, 1); if (k) return k;
    const uint32_t *x = qs_ins(m, qs_strip(m, id), BitOr, 5); if (!x) return 0;
    for (int s = 0; s < 2; s++) if (qs_masked(m, x[3 + s], 96) || qs_masked(m, x[3 + s], 0xffffffe0u)) return qs_xor(m, x[4 - s], 0);
    return 0;
}
uint32_t *vka_spv_quad_swap(const uint32_t *w, size_t nw, size_t *out_nw, int *sites, int *left, char *err, size_t errn) {
    *sites = *left = 0; err[0] = 0;
    if (nw < 5 || w[0] != 0x07230203 || !w[3] || w[3] > 1u << 22) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    uint32_t bound = w[3], u32 = 0, bty = 0; size_t first_fn = nw; int frag = 0, other = 0, has_quad = 0;
    qs_mod m = {w, bound, calloc(bound, 4), calloc(bound, 1)}; qs_site *S = NULL; int ns = 0, cap = 0; uint32_t *o = NULL; size_t on = 0;
    if (!m.def || !m.f) { snprintf(err, errn, "out of memory"); goto done; }
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) { snprintf(err, errn, "bad instruction at word %zu", i); goto done; }
        if (op == EntryPoint && len >= 3) { if (w[i + 1] == Fragment) frag = 1; else other = 1; }
        else if (op == Capability && len >= 2 && w[i + 1] == CapQuad) has_quad = 1;
        else if (op == Decorate && len >= 4 && w[i + 2] == DecBuiltIn && w[i + 3] == LaneId && w[i + 1] < bound) m.f[w[i + 1]] |= 2;
        else if ((op == TypeInt || op == TypeFloat) && len >= 3 && w[i + 1] < bound) { if (w[i + 2] == 32) { m.f[w[i + 1]] |= 4; if (op == TypeInt && !w[i + 3] && !u32) u32 = w[i + 1]; } }
        else if (op == TypeBool && len >= 2) { if (!bty) bty = w[i + 1]; }
        else if (op == Constant && len == 4 && w[i + 1] < bound && w[i + 2] < bound && (m.f[w[i + 1]] & 4)) { m.def[w[i + 2]] = (uint32_t)i; m.f[w[i + 2]] |= 1; }
        else if (op == FunctionParameter || op == Load || op == Bitcast || op == CopyObject || op == BitOr || op == BitXor || op == BitAnd) { if (len >= 3 && w[i + 2] < bound) m.def[w[i + 2]] = (uint32_t)i; }
        else if (op == Function && first_fn == nw) first_fn = i;
        i += len;
    }
    if (!frag || other || first_fn == nw || !u32) goto done;
    uint32_t fn = 0; int np = 0;
    for (size_t i = first_fn; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff;
        if (op == Function) fn = w[i + 2];
        if (op != Shuffle || w[i] >> 16 != 6) continue;
        (*left)++;
        if (w[i + 1] >= bound || !(m.f[w[i + 1]] & 4)) continue;
        uint32_t k = qs_key(&m, w[i + 5]), v = 0, seen = 0; if (!k) continue;
        if (qs_const(&m, k, &v)) { if (v < 1 || v > 3) continue; }
        else {   // a parameter of this function: its number, then what each call passes
            if (!qs_ins(&m, k, FunctionParameter, 3)) continue;
            np = -1; uint32_t f2 = 0; int n = 0, bad = 0;
            for (size_t j = first_fn; j < nw; j += w[j] >> 16) { uint32_t q = w[j] & 0xffff; if (q == Function) { f2 = w[j + 2]; n = 0; } else if (q == FunctionParameter) { if (f2 == fn && w[j + 2] == k) np = n; n++; } }
            if (np < 0) continue;
            for (size_t j = first_fn; j < nw; j += w[j] >> 16)
                if ((w[j] & 0xffff) == FunctionCall && w[j + 3] == fn) { uint32_t c = 0; if (w[j] >> 16 < 5u + (uint32_t)np || !qs_const(&m, w[j + 4 + np], &c) || c < 1 || c > 3) bad = 1; else seen |= 1u << c; }
            if (bad || !seen) continue;
            v = k;
        }
        if (ns == cap) { cap = cap ? 2 * cap : 8; qs_site *p = realloc(S, (size_t)cap * sizeof *p); if (!p) { snprintf(err, errn, "out of memory"); goto done; } S = p; }
        S[ns++] = (qs_site){i, v, seen}; (*left)--;
    }
    if (!ns) goto done;
    uint32_t nb = bound, B = bty ? bty : nb++, C[4]; for (int i = 0; i < 4; i++) C[i] = nb++;
    o = malloc((nw + 32 + (size_t)ns * 48) * 4); if (!o) { snprintf(err, errn, "out of memory"); goto done; }
#define PUT(p, n) do { memcpy(o + on, (p), (size_t)(n) * 4); on += (size_t)(n); } while (0)
#define EMIT(...) do { uint32_t e_[] = {__VA_ARGS__}; PUT(e_, sizeof e_ / 4); } while (0)
    PUT(w, 5); if (!has_quad) EMIT(2u << 16 | Capability, CapQuad);
    PUT(w + 5, first_fn - 5);
    if (!bty) EMIT(2u << 16 | TypeBool, B);
    for (uint32_t i = 0; i < 4; i++) EMIT(4u << 16 | Constant, u32, C[i], i);
    size_t at = first_fn;
    for (int s = 0; s < ns; s++) {
        size_t i = S[s].at; PUT(w + at, i - at); at = i + 6;
        uint32_t ty = w[i + 1], r = w[i + 2], sc = w[i + 3], x = w[i + 4];
        if (!S[s].seen) { EMIT(6u << 16 | QuadSwap, ty, r, sc, x, C[S[s].k - 1]); continue; }   // direction: 0 beside, 1 below, 2 across
        uint32_t last = 0; int n = 0, todo = __builtin_popcount(S[s].seen);
        for (uint32_t k = 1; k <= 3; k++) {
            if (!(S[s].seen >> k & 1)) continue;
            uint32_t q = todo == 1 ? r : nb++; EMIT(6u << 16 | QuadSwap, ty, q, sc, x, C[k - 1]);
            if (n++) { uint32_t e = nb++, t = n == todo ? r : nb++; EMIT(5u << 16 | IEqual, B, e, S[s].k, C[k]); EMIT(6u << 16 | Select, ty, t, e, q, last); q = t; }
            last = q;
        }
    }
    PUT(w + at, nw - at);
    o[3] = nb; *out_nw = on; *sites = ns;
done:
    free(m.def); free(m.f); free(S); return o;
}
