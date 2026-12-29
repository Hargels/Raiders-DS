// SPIR-V rewrites the replay makes at pipeline time (plain C, no Vulkan: unit-tested on the Mac by dm/host/tests/t_android_spvpatch.c).
//
// vka_spv_vin_retype: vertex inputs fed integer formats. The translator declares every vertex input a vec4 of floats (the library's vin_types say float for all of
// Donkey Kong Bananza's 65,846 inputs) and a shader that uses one as integer bits bit-casts it. On Maxwell an attribute of an integer format (UINT8 … SINT32) puts the
// integer, widened by its own sign, into the 32-bit register the shader reads, so those bits are what the bit-cast must see (bone indices, packed data). Vulkan gives a float
// input only a float, normalized or scaled format, and a USCALED stand-in hands the shader the bits of 5.0 instead of 5. So for a pipeline whose integer attributes feed float
// inputs, the vertex module is rewritten: those inputs become uvec4 / ivec4 (Input variables of the integer vector type), and each load of one, or of a component through an
// access chain, is followed by an OpBitcast back to the float type the body expects. The bits are then Maxwell's, and the attribute keeps its own integer format.
// nvn_mtl.m reaches the same bits by converting such attributes on the CPU into float32 bits (vconv_int); the Apple chain's dmsh_vin is the reverse case (integer inputs fed float formats).
#include "vka_spvpatch.h"
#include "vka_gmem.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

enum { OpExtInst = 12, OpName = 5, OpMemberName = 6, OpEntryPoint = 15, OpTypeInt = 21, OpTypeFloat = 22, OpTypeVector = 23, OpTypePointer = 32, OpFunction = 54,
       OpVariable = 59, OpLoad = 61, OpAccessChain = 65, OpInBoundsAccessChain = 66, OpDecorate = 71, OpMemberDecorate = 72, OpBitcast = 124,
       OpDecorateId = 332, OpDecorateString = 5632, OpMemberDecorateString = 5633 };
enum { DecLocation = 30, SCInput = 1 };
enum { OpConstantFalse = 42, OpSpecConstantTrue = 48, OpSpecConstantFalse = 49, OpSpecConstant = 50, OpSpecConstantComposite = 51, OpSpecConstantOp = 52, DecSpecId = 1 };

// Words per case literal in OpSwitch: 2 when the selector is a 64-bit integer, 1 otherwise
static uint32_t spv_switch_words(const uint32_t *w, size_t nw, size_t first_fn, uint32_t sel, uint32_t t_u64, uint32_t t_i64) {
    if (!t_u64 && !t_i64) return 1;
    for (size_t j = 5; j < nw;) {
        uint32_t op = w[j] & 0xffff, len = w[j] >> 16;
        if (!len || j + len > nw) break;
        if ((j >= first_fn || op == 1u /* OpUndef */ || op == 43u /* OpConstant */ || op == 46u /* OpConstantNull */ || op == OpSpecConstant || op == OpSpecConstantOp)
            && op != OpFunction && op != OpVariable && len >= 3 && w[j + 2] == sel && (w[j + 1] == t_u64 || w[j + 1] == t_i64))
            return 2;
        j += len;
    }
    return 1;
}

// Whether operand word k (1..len-1) of a function-body instruction is a pure literal rather than an SSA id
static int spv_op_literal(uint32_t op, uint32_t k, const uint32_t *in, uint32_t sw) {
    switch (op) {
    case 8u: return k >= 2;                                              // OpLine
    case OpExtInst: return k == 4;                                       // OpExtInst instruction number
    case OpFunction: return k == 3;                                      // OpFunction FunctionControl
    case OpLoad: return k == 4 || (k == 5 && (in[4] & 2u));              // OpLoad MemoryOperands [, Aligned]
    case 62u: case 63u: return k == 3 || (k == 4 && (in[3] & 2u));       // OpStore, OpCopyMemory MemoryOperands [, Aligned]
    case 79u: return k >= 5;                                             // OpVectorShuffle component indices
    case 81u: return k >= 4;                                             // OpCompositeExtract indices
    case 82u: return k >= 5;                                             // OpCompositeInsert indices
    case 87u: case 88u: case 91u: case 92u: case 95u: case 98u:          // OpImage{Sample{,Proj}{Implicit,Explicit}Lod,Fetch,Read} ImageOperands
        return k == 5;
    case 89u: case 90u: case 93u: case 94u: case 96u: case 97u:          // OpImage{Sample{,Proj}Dref{Implicit,Explicit}Lod,{,Dref}Gather} ImageOperands
        return k == 6;
    case 99u: return k == 4;                                             // OpImageWrite ImageOperands
    case 246u: return k >= 3;                                            // OpLoopMerge LoopControl + parameters
    case 247u: return k == 2;                                            // OpSelectionMerge SelectionControl
    case 250u: return k >= 4;                                            // OpBranchConditional branch weights
    case 251u: return k >= 3 && ((k - 3) % (sw + 1)) < sw;               // OpSwitch case literals (sw words each)
    default: return 0;
    }
}

typedef struct { uint32_t *w; size_t n, cap; } vec_t;
static int put(vec_t *v, uint32_t x) {
    if (v->n == v->cap) { size_t c = v->cap ? 2 * v->cap : 4096; uint32_t *p = realloc(v->w, c * 4); if (!p) return 0; v->w = p; v->cap = c; }
    v->w[v->n++] = x; return 1;
}
static int put_n(vec_t *v, const uint32_t *x, size_t n) { for (size_t i = 0; i < n; i++) if (!put(v, x[i])) return 0; return 1; }

uint32_t *vka_spv_vin_retype(const uint32_t *w, size_t nw, uint32_t umask, uint32_t smask, size_t *out_nw, char *err, size_t errn) {
#define FAIL(...) do { snprintf(err, errn, __VA_ARGS__); goto fail; } while (0)
    uint32_t *cls = NULL; vec_t o = {0};   // cls[id]: 0 untouched, 1 a retyped input or a chain into one, as uint, 2 as int (bit 4: the id is a pointer to a vec4)
    if (nw < 5 || w[0] != 0x07230203) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    uint32_t bound = w[3];
    if (!(cls = calloc(bound, 4))) { snprintf(err, errn, "out of memory"); return NULL; }
    if ((umask | smask) == 0 || (umask & smask)) FAIL("no input, or an input both uint and int");
    // Pass 1: locations, the types, the Input variables
    uint32_t *loc = calloc(bound, 4); if (!loc) FAIL("out of memory");
    for (uint32_t i = 0; i < bound; i++) loc[i] = ~0u;
    uint32_t t_f32 = 0, t_u32 = 0, t_i32 = 0, t_u64 = 0, t_i64 = 0, t_v4f = 0, t_v4u = 0, t_v4i = 0, p_in_v4f = 0;
    uint32_t p_in[2][2] = {{0}};   // [uint/int][scalar/vec4] Input pointers that exist
    size_t first_fn = nw;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) { free(loc); FAIL("bad instruction at word %zu", i); }
        if (op == OpDecorate && len >= 4 && w[i + 2] == DecLocation && w[i + 1] < bound) loc[w[i + 1]] = w[i + 3];
        else if (op == OpTypeFloat && len >= 3 && w[i + 2] == 32) t_f32 = w[i + 1];
        else if (op == OpTypeInt && len >= 4 && w[i + 2] == 32) { if (w[i + 3]) t_i32 = w[i + 1]; else t_u32 = w[i + 1]; }
        else if (op == OpTypeInt && len >= 4 && w[i + 2] == 64) { if (w[i + 3]) t_i64 = w[i + 1]; else t_u64 = w[i + 1]; }
        else if (op == OpTypeVector && len >= 4 && w[i + 3] == 4) {
            if (w[i + 2] == t_f32 && t_f32) t_v4f = w[i + 1]; else if (w[i + 2] == t_u32 && t_u32) t_v4u = w[i + 1]; else if (w[i + 2] == t_i32 && t_i32) t_v4i = w[i + 1]; }
        else if (op == OpTypePointer && len >= 4 && w[i + 2] == SCInput) {
            uint32_t t = w[i + 3];
            if (t == t_v4f && t) p_in_v4f = w[i + 1];
            for (int c = 0; c < 2; c++) { if (t == (c ? t_i32 : t_u32) && t) p_in[c][0] = w[i + 1]; if (t == (c ? t_v4i : t_v4u) && t) p_in[c][1] = w[i + 1]; }
        }
        else if (op == OpFunction && first_fn == nw) first_fn = i;
        i += len;
    }
    if (!t_f32 || !t_v4f || !p_in_v4f) { free(loc); FAIL("no vec4 float input type"); }
    // New ids for the types the module lacks
    uint32_t nb = bound;
    int need_c[2] = {(umask != 0), (smask != 0)};
    uint32_t t_s[2] = {t_u32, t_i32}, t_v[2] = {t_v4u, t_v4i};
    uint32_t mk_s[2] = {0}, mk_v[2] = {0}, mk_p[2][2] = {{0}};
    for (int c = 0; c < 2; c++) if (need_c[c]) {
        if (!t_s[c]) t_s[c] = mk_s[c] = nb++;
        if (!t_v[c]) t_v[c] = mk_v[c] = nb++;
        if (!p_in[c][0]) p_in[c][0] = mk_p[c][0] = nb++;
        if (!p_in[c][1]) p_in[c][1] = mk_p[c][1] = nb++;
    }
    // The input variables to retype: Location in a mask, type pointer-to-vec4-float
    uint32_t moved[32]; int nmoved = 0, found = 0;
    for (size_t i = 5; i < first_fn;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (op == OpVariable && len >= 4 && w[i + 3] == SCInput && w[i + 2] < bound && w[i + 1] == p_in_v4f) {
            uint32_t id = w[i + 2], l = loc[id];
            if (l < 32 && ((umask | smask) >> l & 1)) { cls[id] = (umask >> l & 1 ? 1 : 2) | 16; if (nmoved < 32) moved[nmoved++] = id; found |= 1u << l; }
        }
        i += len;
    }
    free(loc);
    if ((uint32_t)found != (umask | smask)) FAIL("inputs %#x are not vec4 float Input variables", (umask | smask) & ~(uint32_t)found);
    // Pass 2: copy, retyping. The globals up to the first function, minus the moved variables; then the new types and the variables; then the functions
    if (!put_n(&o, w, 5)) FAIL("out of memory");
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16; const uint32_t *in = w + i;
        if (i == first_fn) {
            for (int c = 0; c < 2; c++) if (need_c[c]) {
                if (mk_s[c]) { uint32_t x[4] = {4u << 16 | OpTypeInt, mk_s[c], 32, (uint32_t)c}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
                if (mk_v[c]) { uint32_t x[4] = {4u << 16 | OpTypeVector, mk_v[c], t_s[c], 4}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
                if (mk_p[c][0]) { uint32_t x[4] = {4u << 16 | OpTypePointer, mk_p[c][0], SCInput, t_s[c]}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
                if (mk_p[c][1]) { uint32_t x[4] = {4u << 16 | OpTypePointer, mk_p[c][1], SCInput, t_v[c]}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
            }
            for (int k = 0; k < nmoved; k++) { uint32_t x[4] = {4u << 16 | OpVariable, p_in[(cls[moved[k]] & 3) - 1][1], moved[k], SCInput}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
        }
        if (op == OpVariable && len >= 4 && w[i + 2] < bound && cls[w[i + 2]] && i < first_fn) { i += len; continue; }   // re-emitted above
        if ((op == OpAccessChain || op == OpInBoundsAccessChain) && len >= 4 && w[i + 3] < bound && cls[w[i + 3]]) {
            int c = (cls[w[i + 3]] & 3) - 1; uint32_t rt = w[i + 1], r = w[i + 2];
            // The chain's result: a component (pointer to float) or the vector itself (no index)
            if (r >= bound) FAIL("bad id");
            int vec = len == 4;
            if (!vec && len != 5) FAIL("an access chain of %u indexes into a retyped input", len - 4);
            (void)rt;
            cls[r] = (uint32_t)(c + 1) | (vec ? 16 : 0);
            if (!put_n(&o, in, len)) FAIL("out of memory");
            o.w[o.n - len + 1] = p_in[c][vec];
            i += len; continue;
        }
        if (op == OpLoad && len >= 4 && w[i + 3] < bound && cls[w[i + 3]]) {
            int c = (cls[w[i + 3]] & 3) - 1, vec = (cls[w[i + 3]] & 16) != 0;
            uint32_t ft = w[i + 1], r = w[i + 2], tmp = nb++;
            if (!put_n(&o, in, len)) FAIL("out of memory");
            o.w[o.n - len + 1] = vec ? t_v[c] : t_s[c]; o.w[o.n - len + 2] = tmp;
            uint32_t x[4] = {4u << 16 | OpBitcast, ft, r, tmp}; if (!put_n(&o, x, 4)) FAIL("out of memory");
            i += len; continue;
        }
        // Any other use of a retyped variable or chain (a call argument, a copy): not understood, refused. Debug names, decorations and the entry point's interface are fine.
        // Skip pure-literal SPIR-V operands so compacted low input IDs cannot collide with indices, switch case values, or control/memory masks.
        if (op != OpName && op != OpMemberName && op != OpEntryPoint && op != OpDecorate && op != OpMemberDecorate && op != OpDecorateId && op != OpDecorateString && op != OpMemberDecorateString
            && i >= first_fn && op != OpVariable) {
            uint32_t sw = (op == 251u && len > 3) ? spv_switch_words(w, nw, first_fn, w[i + 1], t_u64, t_i64) : 1;
            for (uint32_t k = 1; k < len; k++)
                if (!spv_op_literal(op, k, in, sw) && w[i + k] < bound && cls[w[i + k]]) FAIL("opcode %u uses a retyped input (id %u)", op, w[i + k]);
        }
        if (!put_n(&o, in, len)) FAIL("out of memory");
        i += len;
    }
    o.w[3] = nb;
    free(cls);
    *out_nw = o.n; return o.w;
fail:
    free(cls); free(o.w);
    return NULL;
#undef FAIL
}

// vka_spv_subgroup_single: subgroup operations in a stage the device has none for. The Adreno 840 lists subgroup operations for the fragment and compute stages only
// (VkPhysicalDeviceSubgroupProperties::supportedStages 0xf0), and the translator emits them wherever the Maxwell code votes or shuffles: in Donkey Kong Bananza four geometry
// shaders (the terrain's culling shader 5d537f7630ec3671 among them) count each warp's surviving triangles with a ballot, let one lane add them to the chunk's indirect draw
// record and hand the base to the others with a shuffle. The driver takes the module and gives no meaningful lanes, so triangles were dropped or written over each other:
// black holes in the cave walls. Rewritten as subgroups of one invocation, which every warp-level algorithm must already handle (a warp with one active lane): the
// invocation's id is 0, the subgroup size 1, a ballot is its predicate in bit 0, the equal / less-or-equal / greater-or-equal masks are bit 0, the less / greater masks 0,
// a shuffle or broadcast returns its own value, all / any return the predicate, all-equal and elect true, an unsigned maximum over the subgroup its value. Ballot counts,
// finds and inverse ballots are refused (none met). Results named "dm_wave" (vk_android_spv.py GMEM_WAVE_NAME: the raw-load replay's subgroup-shared slots, build 426)
// hold at any subgroup size and are left as they are with keep_wave (vka_spv_subgroup_single: vka_spv_keep_wave; the host: DM_VK_REPLAY_WAVE and the stage has the
// operations, vka_shader.c single_lane); without, they are rewritten too (each vertex its own slots)
int vka_spv_keep_wave = 1;
// The raw-load replay's slots and stretches in use (vk_android_spv.py GMEM_SLOTS_NAME / GMEM_GAPS_NAME, build 430): the OpConstants named dm_replay_slots and dm_replay_gaps
// get the values asked (slots 2..4, stretches 1..2; 0 keeps the module's), in place; the driver folds the code of the slots past them away. → how many it changed
int vka_spv_replay_slots(uint32_t *w, size_t nw, uint32_t slots, uint32_t gaps) {
    if (nw < 5) return 0;
    uint32_t ids, idg; ids = idg = 0;
    size_t i = 5;
    for (; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw || op == 54 /* OpFunction */) break;
        if (op == 5 /* OpName */ && len >= 4) {
            const char *s = (const char *)&w[i + 2]; size_t n = (len - 2) * 4;
            if (n >= 16 && !memcmp(s, "dm_replay_slots", 16)) ids = w[i + 1];
            else if (n >= 15 && !memcmp(s, "dm_replay_gaps", 15)) idg = w[i + 1];
        }
        if (op == 43 /* OpConstant */ && len == 4) {
            if (ids && w[i + 2] == ids && slots >= 2 && slots <= 4) w[i + 3] = slots;
            if (idg && w[i + 2] == idg && gaps >= 1 && gaps <= 2) w[i + 3] = gaps;
        }
        i += len;
    }
    return (ids && slots) + (idg && gaps);
}
// The raw-load replay's flat window (vk_android_spv.py GMEM_FLAT_NAME, builds 475-476): the OpConstant named dm_gmem_flat set to the table's form before the module is
// made (vka_mem.c vka_flat_mode): 0 the kept slots, 1 one entry over the whole guest block (one delta), 2 one entry a 4 GiB window. → 1 when the module has it
int vka_spv_replay_flat(uint32_t *w, size_t nw, uint32_t on) {
    if (nw < 5) return 0;
    uint32_t id = 0;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw || op == 54 /* OpFunction */) break;
        if (op == 5 /* OpName */ && len >= 5) { const char *s = (const char *)&w[i + 2]; size_t n = (len - 2) * 4; if (n >= 13 && !memcmp(s, "dm_gmem_flat", 13)) id = w[i + 1]; }
        if (op == 43 /* OpConstant */ && len == 4 && id && w[i + 2] == id) { w[i + 3] = on <= 2 ? on : 0u; return 1; }
        i += len;
    }
    return 0;
}
enum { OpTypeBool = 20, OpConstantTrue = 41, OpConstant = 43, OpConstantComposite = 44, OpCompositeConstruct = 80, OpCopyObject = 83, OpSelect = 169,
       OpGNUElect = 333, OpGNUAll = 334, OpGNUAny = 335, OpGNUAllEqual = 336, OpGNUBroadcast = 337, OpGNUBroadcastFirst = 338, OpGNUBallot = 339,
       OpGNUShuffle = 345, OpGNUShuffleXor = 346, OpGNUShuffleUp = 347, OpGNUShuffleDown = 348, OpGNUUMax = 353 };
#define IS_GNU(op) (((op) >= OpGNUElect && (op) <= OpGNUShuffleDown) || (op) == OpGNUUMax)
enum { DecBuiltIn = 11, BISubgroupSize = 36, BISubgroupLocalInvocationId = 41, BIEq = 4416, BIGe = 4417, BIGt = 4418, BILe = 4419, BILt = 4420 };
static int bi_kind(uint32_t b) {   // 1 = value 0 (id, lt, gt), 2 = value 1 (size, eq, le, ge), 0 = not a subgroup built-in
    switch (b) { case BISubgroupLocalInvocationId: case BILt: case BIGt: return 1; case BISubgroupSize: case BIEq: case BILe: case BIGe: return 2; default: return 0; }
}
int vka_spv_subgroup_rows(const uint32_t *w, size_t nw) {
    enum { BINumSubgroups = 38, BISubgroupId = 40 };
    if (nw < 5 || w[0] != 0x07230203) return 0;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) return 0;
        if (op == OpDecorate && len >= 4 && w[i + 2] == DecBuiltIn && (w[i + 3] == BINumSubgroups || w[i + 3] == BISubgroupId)) return 1;
        if (op == OpFunction) return 0;   // decorations come before the functions
        i += len;
    }
    return 0;
}
uint32_t *vka_spv_subgroup_single(const uint32_t *w, size_t nw, size_t *out_nw, int *changed, char *err, size_t errn) {
    return vka_spv_subgroup_single_keep(w, nw, out_nw, changed, err, errn, vka_spv_keep_wave);
}
uint32_t *vka_spv_subgroup_single_keep(const uint32_t *w, size_t nw, size_t *out_nw, int *changed, char *err, size_t errn, int keep_wave) {
#define FAIL(...) do { snprintf(err, errn, __VA_ARGS__); goto fail; } while (0)
    uint8_t *bi = NULL, *chain = NULL, *keep = NULL; int32_t *cval = NULL; vec_t o = {0}; *changed = 0;
    if (nw < 5 || w[0] != 0x07230203) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    uint32_t bound = w[3], nb = bound;
    bi = calloc(bound, 1); chain = calloc(bound, 1); keep = calloc(bound, 1); cval = malloc((size_t)bound * 4);
    if (!bi || !chain || !keep || !cval) FAIL("out of memory");
    if (keep_wave)   // the names come before every function
        for (size_t i = 5; i < nw;) {
            uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
            if (!len || i + len > nw || op == OpFunction) break;
            if (op == OpName && len == 4 && w[i + 1] < bound && !memcmp(&w[i + 2], "dm_wave\0", 8)) keep[w[i + 1]] = 1;
            i += len;
        }
    for (uint32_t i = 0; i < bound; i++) cval[i] = -1;
    uint32_t t_u32 = 0, t_v4u = 0, t_bool = 0; size_t first_fn = nw; int any = 0;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) FAIL("bad instruction at word %zu", i);
        if (op == OpDecorate && len >= 4 && w[i + 2] == DecBuiltIn && w[i + 1] < bound && bi_kind(w[i + 3])) bi[w[i + 1]] = (uint8_t)bi_kind(w[i + 3]) | (w[i + 3] >= BIEq ? 4 : 0);   // bit 2: a vec4 mask
        else if (op == OpTypeInt && len >= 4 && w[i + 2] == 32 && !w[i + 3]) t_u32 = w[i + 1];
        else if (op == OpTypeBool && len >= 2) t_bool = w[i + 1];
        else if (op == OpTypeVector && len >= 4 && w[i + 3] == 4 && w[i + 2] == t_u32 && t_u32) t_v4u = w[i + 1];
        else if (op == OpConstant && len >= 4 && w[i + 2] < bound) cval[w[i + 2]] = (int32_t)w[i + 3];
        else if (op == OpFunction && first_fn == nw) first_fn = i;
        else if (IS_GNU(op) && len >= 3 && !(w[i + 2] < bound && keep[w[i + 2]])) any = 1;
        i += len;
    }
    for (uint32_t i = 0; i < bound && !any; i++) any = bi[i] != 0;
    if (!any) { free(bi); free(chain); free(keep); free(cval); return NULL; }   // nothing to do
    if (!t_u32) FAIL("no 32-bit unsigned type");
    uint32_t mk_v4 = t_v4u ? 0 : nb++, mk_bool = t_bool ? 0 : nb++; if (!t_v4u) t_v4u = mk_v4; if (!t_bool) t_bool = mk_bool;
    uint32_t c0 = nb++, c1 = nb++, cv0 = nb++, cv1 = nb++, ctrue = nb++;   // uint 0, uint 1, uvec4(0), uvec4(1, 0, 0, 0), true
    if (!put_n(&o, w, 5)) FAIL("out of memory");
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16; const uint32_t *in = w + i;
        if (i == first_fn) {
            if (mk_bool) { uint32_t x[2] = {2u << 16 | OpTypeBool, mk_bool}; if (!put_n(&o, x, 2)) FAIL("out of memory"); }
            if (mk_v4) { uint32_t x[4] = {4u << 16 | OpTypeVector, mk_v4, t_u32, 4}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
            uint32_t x[] = {4u << 16 | OpConstant, t_u32, c0, 0, 4u << 16 | OpConstant, t_u32, c1, 1, 7u << 16 | OpConstantComposite, t_v4u, cv0, c0, c0, c0, c0,
                            7u << 16 | OpConstantComposite, t_v4u, cv1, c1, c0, c0, c0, 3u << 16 | OpConstantTrue, t_bool, ctrue};
            if (!put_n(&o, x, sizeof x / 4)) FAIL("out of memory");
        }
        if (i >= first_fn) {
            if ((op == OpAccessChain || op == OpInBoundsAccessChain) && len >= 4 && w[i + 3] < bound && bi[w[i + 3]]) {   // a component of a mask
                if (len != 5 || w[i + 4] >= bound || cval[w[i + 4]] < 0) FAIL("an access chain into a subgroup mask with a non-constant index");
                int k = bi[w[i + 3]] & 3; chain[w[i + 2]] = (uint8_t)(k == 2 && cval[w[i + 4]] == 0 ? 2 : 1);   // bit 0 only for eq / le / ge
                i += len; continue;   // dropped: its loads become constants
            }
            if (op == OpLoad && len >= 4 && w[i + 3] < bound && (bi[w[i + 3]] || chain[w[i + 3]])) {
                uint32_t v = chain[w[i + 3]] ? (chain[w[i + 3]] == 2 ? c1 : c0) : (bi[w[i + 3]] & 4) ? ((bi[w[i + 3]] & 3) == 2 ? cv1 : cv0) : ((bi[w[i + 3]] & 3) == 2 ? c1 : c0);
                uint32_t x[4] = {4u << 16 | OpCopyObject, w[i + 1], w[i + 2], v}; if (!put_n(&o, x, 4)) FAIL("out of memory");
                i += len; *changed = 1; continue;
            }
            if (IS_GNU(op) && !(len >= 3 && w[i + 2] < bound && keep[w[i + 2]])) {
                uint32_t rt = w[i + 1], r = w[i + 2], v;
                switch (op) {
                case OpGNUElect: case OpGNUAllEqual: v = ctrue; break;
                case OpGNUAll: case OpGNUAny: case OpGNUBroadcast: case OpGNUBroadcastFirst: case OpGNUShuffle: case OpGNUShuffleXor: case OpGNUShuffleUp: case OpGNUShuffleDown:
                    if (len < 5) FAIL("short subgroup instruction %u", op);
                    v = w[i + 4]; break;
                case OpGNUUMax:   // (scope, group operation, value): Reduce only
                    if (len < 6 || w[i + 4] != 0) FAIL("an unsigned maximum that is not a reduction");
                    v = w[i + 5]; break;
                case OpGNUBallot: {
                    if (len < 5 || rt != t_v4u) FAIL("a ballot of an unexpected type");
                    uint32_t tmp = nb++;
                    uint32_t x[] = {6u << 16 | OpSelect, t_u32, tmp, w[i + 4], c1, c0, 7u << 16 | OpCompositeConstruct, t_v4u, r, tmp, c0, c0, c0};
                    if (!put_n(&o, x, sizeof x / 4)) FAIL("out of memory");
                    i += len; *changed = 1; continue; }
                default: FAIL("subgroup instruction %u not rewritten", op);
                }
                uint32_t x[4] = {4u << 16 | OpCopyObject, rt, r, v}; if (!put_n(&o, x, 4)) FAIL("out of memory");
                i += len; *changed = 1; continue;
            }
        }
        if (!put_n(&o, in, len)) FAIL("out of memory");
        i += len;
    }
    o.w[3] = nb;
    free(bi); free(chain); free(keep); free(cval);
    *out_nw = o.n; return o.w;
fail:
    free(bi); free(chain); free(keep); free(cval); free(o.w);
    return NULL;
#undef FAIL
}

// vka_spv_gs_claim: a geometry shader that writes memory, made to write it once per primitive. The Adreno 840 runs a geometry shader several times for each primitive (three
// times for a triangle in and three vertices out, counted with an atomic add per gl_PrimitiveIDIn), each run executing the whole body: whatever the shader writes to memory
// is written that many times. Donkey Kong Bananza's terrain culling shader 5d537f7630ec3671 added each surviving triangle 3 times to its chunk's indirect draw record and wrote
// its indices 3 times, past the chunk's index buffer into the next chunk's: black holes in the cave walls. Vulkan says nothing of how many times a geometry shader runs, so the
// module claims its primitive first: one word per primitive in a storage buffer the replay binds at set 0 binding `binding` (VKA_GS_CLAIM_BINDING, zeroed for each draw), set by an atomic exchange
// at gl_PrimitiveIDIn; only the run that finds it 0 writes memory. Every store and copy into Uniform / StorageBuffer / PhysicalStorageBuffer / Image memory, image write and
// atomic is put under that condition (its block split around it); the other runs see an atomic's result as the memory's value (a compare-exchange its comparator, so a
// compare-exchange loop ends). What the shader emits is left alone: every run emits as before. Returns the count of memory writes (0: nothing to do, *out NULL), -1 with err
// on failure; with out and a count above 0, the rewritten module (malloc'd, *out_nw words)
enum { OpUndef = 1, OpExecutionMode = 16, OpTypeRuntimeArray = 29, OpTypeStruct = 30, OpTypeForwardPointer = 39,
       OpFunctionEnd = 56, OpFunctionParameter = 55, OpImageTexelPointer = 60, OpStore = 62, OpCopyMemory = 63, OpCopyMemorySized = 64, OpPtrAccessChain = 67,
       OpInBoundsPtrAccessChain = 70, OpImageWrite = 99, OpConvertUToPtr = 120, OpIEqual = 170, OpPhi = 245, OpLoopMerge = 246, OpSelectionMerge = 247, OpLabel = 248,
       OpBranch = 249, OpBranchConditional = 250, OpSwitch = 251, OpKill = 252, OpReturn = 253, OpReturnValue = 254, OpUnreachable = 255, OpTerminateInvocation = 4416,
       OpAtomicStore = 228, OpAtomicExchange = 229, OpAtomicCompareExchange = 230, OpAtomicCompareExchangeWeak = 231, OpAtomicXor = 242,
       OpAtomicFMinEXT = 5614, OpAtomicFMaxEXT = 5615, OpAtomicFAddEXT = 6035, OpDecorationGroup = 73, OpGroupDecorate = 74, OpGroupMemberDecorate = 75 };
enum { SCUniform = 2, SCPrivate = 6, SCImage = 11, SCStorageBuffer = 12, SCPhysicalStorageBuffer = 5349, DecBufferBlock = 3, DecArrayStride = 6, DecOffset = 35,
       DecBinding = 33, DecDescriptorSet = 34, BIPrimitiveId = 7 };
static int sc_mem(uint32_t sc) { return sc == SCUniform || sc == SCImage || sc == SCStorageBuffer || sc == SCPhysicalStorageBuffer; }
static int is_term(uint32_t op) { return op == OpBranch || op == OpBranchConditional || op == OpSwitch || op == OpKill || op == OpReturn || op == OpReturnValue || op == OpUnreachable || op == OpTerminateInvocation; }
static int is_annot(uint32_t op) { return op == OpDecorate || op == OpMemberDecorate || op == OpDecorationGroup || op == OpGroupDecorate || op == OpGroupMemberDecorate || op == OpDecorateId || op == OpDecorateString || op == OpMemberDecorateString; }
// One pass of the rewrite, run twice: the first records in rec where each split block of the input ends, the second gives that to the phis (last) that name such a block
// as their parent (the new ids are the same in both passes)
static int claim_pass(const uint32_t *w, size_t nw, uint32_t binding, const uint32_t *last, uint32_t *rec, vec_t *o, int *found, char *err, size_t errn) {
#define FAIL(...) do { snprintf(err, errn, __VA_ARGS__); goto fail; } while (0)
    uint32_t bound = w[3], nb = bound;
    // From SPIR-V 1.4 (a module vka_spv_no_int64 moved to 1.5) the claim buffer is a Block in the StorageBuffer class (BufferBlock is gone) and the entry point lists it and the
    // guard variable (every global it uses); before, a BufferBlock in the Uniform class
    const int v14 = w[1] >= 0x10400; const uint32_t scb = v14 ? SCStorageBuffer : SCUniform, blk = v14 ? 2u /* Block */ : DecBufferBlock;
    uint32_t *psc = calloc(bound, 4), *ty = calloc(bound, 4);   // psc[pointer type]: storage class + 1; ty[id]: the type of a pointer-valued id
    if (!psc || !ty) FAIL("out of memory");
    uint32_t t_bool = 0, t_u32 = 0, t_i32 = 0, p_in_i32 = 0, p_priv_bool = 0, p_uni_u32 = 0, main_fn = 0, prim_var = 0;
    size_t first_fn = nw, first_annot = nw, ep_at = nw;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) FAIL("bad instruction at word %zu", i);
        if ((op == OpTypePointer || op == OpTypeForwardPointer) && len >= 3 && w[i + 1] < bound) psc[w[i + 1]] = w[i + 2] + 1;
        if (op == OpTypePointer && len >= 4) {
            if (w[i + 2] == SCInput && w[i + 3] && w[i + 3] == t_i32) p_in_i32 = w[i + 1];
            if (w[i + 2] == SCPrivate && w[i + 3] && w[i + 3] == t_bool) p_priv_bool = w[i + 1];
            if (w[i + 2] == scb && w[i + 3] && w[i + 3] == t_u32) p_uni_u32 = w[i + 1];
        }
        else if ((op == OpVariable || op == OpAccessChain || op == OpInBoundsAccessChain || op == OpPtrAccessChain || op == OpInBoundsPtrAccessChain || op == OpConvertUToPtr ||
                  op == OpBitcast || op == OpCopyObject || op == OpImageTexelPointer || op == OpFunctionParameter) && len >= 3 && w[i + 2] < bound) ty[w[i + 2]] = w[i + 1];
        if (op == OpTypeBool) t_bool = w[i + 1];
        else if (op == OpTypeInt && len >= 4 && w[i + 2] == 32) { if (w[i + 3]) t_i32 = w[i + 1]; else t_u32 = w[i + 1]; }
        else if (op == OpEntryPoint && len >= 3) { if (main_fn) FAIL("more than one entry point"); main_fn = w[i + 2]; ep_at = i; }
        else if (op == OpDecorate && len >= 4 && w[i + 2] == DecBuiltIn && w[i + 3] == BIPrimitiveId) prim_var = w[i + 1];
        else if (op == OpExecutionMode && len >= 4 && w[i + 2] == 0 && w[i + 3] > 1) FAIL("%u invocations a primitive: they would share its claim", w[i + 3]);   // Invocations
        if (is_annot(op) && first_annot == nw) first_annot = i;
        if (op == OpFunction && first_fn == nw) first_fn = i;
        i += len;
    }
    if (!main_fn || first_fn == nw || !t_u32) FAIL("no entry point, function or 32-bit unsigned type");
    if (first_annot > first_fn) first_annot = first_fn;
    if (prim_var && (!p_in_i32 || ty[prim_var] != p_in_i32)) FAIL("a PrimitiveId input that is not a 32-bit int");
    // New ids: types missing, the claim buffer's types and variable, the constants, the guard variable
    uint32_t mk_bool = t_bool ? 0 : nb++, mk_i32 = t_i32 ? 0 : nb++; if (!t_bool) t_bool = mk_bool; if (!t_i32) t_i32 = mk_i32;
    uint32_t mk_pin = p_in_i32 && !mk_i32 ? 0 : nb++, mk_ppb = p_priv_bool && !mk_bool ? 0 : nb++, mk_pu = p_uni_u32 ? 0 : nb++;
    if (mk_pin) p_in_i32 = mk_pin; if (mk_ppb) p_priv_bool = mk_ppb; if (mk_pu) p_uni_u32 = mk_pu;
    uint32_t mk_prim = prim_var ? 0 : nb++; if (!prim_var) prim_var = mk_prim;
    uint32_t rta = nb++, st = nb++, pst = nb++, cvar = nb++, c0 = nb++, c1 = nb++, gvar = nb++;
    if (!put_n(o, w, 5)) FAIL("out of memory");
    uint32_t cur = 0, cur_orig = 0; int in_fn = 0, in_main_entry = 0;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16; const uint32_t *in = w + i;
        if (i == ep_at) {   // the PrimitiveId input joins the interface, and from 1.4 the claim buffer and the guard
            size_t at = o->n;
            if (!put_n(o, in, len) || (mk_prim && !put(o, prim_var)) || (v14 && (!put(o, cvar) || !put(o, gvar)))) FAIL("out of memory");
            o->w[at] = (uint32_t)(o->n - at) << 16 | OpEntryPoint; i += len; continue;
        }
        if (i == first_annot) {
            uint32_t x[] = {4u << 16 | OpDecorate, rta, DecArrayStride, 4, 3u << 16 | OpDecorate, st, blk, 5u << 16 | OpMemberDecorate, st, 0, DecOffset, 0,
                            4u << 16 | OpDecorate, cvar, DecDescriptorSet, 0, 4u << 16 | OpDecorate, cvar, DecBinding, binding};
            if (!put_n(o, x, sizeof x / 4)) FAIL("out of memory");
            if (mk_prim) { uint32_t y[] = {4u << 16 | OpDecorate, mk_prim, DecBuiltIn, BIPrimitiveId}; if (!put_n(o, y, 4)) FAIL("out of memory"); }
        }
        if (i == first_fn) {
            if (mk_bool) { uint32_t x[] = {2u << 16 | OpTypeBool, mk_bool}; if (!put_n(o, x, 2)) FAIL("out of memory"); }
            if (mk_i32) { uint32_t x[] = {4u << 16 | OpTypeInt, mk_i32, 32, 1}; if (!put_n(o, x, 4)) FAIL("out of memory"); }
            if (mk_pin) { uint32_t x[] = {4u << 16 | OpTypePointer, mk_pin, SCInput, t_i32}; if (!put_n(o, x, 4)) FAIL("out of memory"); }
            if (mk_ppb) { uint32_t x[] = {4u << 16 | OpTypePointer, mk_ppb, SCPrivate, t_bool}; if (!put_n(o, x, 4)) FAIL("out of memory"); }
            if (mk_pu) { uint32_t x[] = {4u << 16 | OpTypePointer, mk_pu, scb, t_u32}; if (!put_n(o, x, 4)) FAIL("out of memory"); }
            if (mk_prim) { uint32_t x[] = {4u << 16 | OpVariable, p_in_i32, mk_prim, SCInput}; if (!put_n(o, x, 4)) FAIL("out of memory"); }
            uint32_t x[] = {3u << 16 | OpTypeRuntimeArray, rta, t_u32, 3u << 16 | OpTypeStruct, st, rta, 4u << 16 | OpTypePointer, pst, scb, st,
                            4u << 16 | OpVariable, pst, cvar, scb, 4u << 16 | OpConstant, t_u32, c0, 0, 4u << 16 | OpConstant, t_u32, c1, 1,
                            4u << 16 | OpVariable, p_priv_bool, gvar, SCPrivate};
            if (!put_n(o, x, sizeof x / 4)) FAIL("out of memory");
        }
        if (op == OpFunction) { in_fn = 1; in_main_entry = w[i + 2] == main_fn ? 1 : 0; }
        else if (op == OpFunctionEnd) in_fn = 0;
        if (op == OpLabel) { cur = cur_orig = w[i + 1]; if (!put_n(o, in, len)) FAIL("out of memory"); i += len; continue; }
        if (in_main_entry == 1 && op != OpVariable && cur) {   // the claim, after the entry block's variables
            uint32_t pid = nb++, ptr = nb++, old = nb++, first = nb++;
            uint32_t x[] = {4u << 16 | OpLoad, t_i32, pid, prim_var, 6u << 16 | OpAccessChain, p_uni_u32, ptr, cvar, c0, pid,
                            7u << 16 | OpAtomicExchange, t_u32, old, ptr, c1, c0, c1, 5u << 16 | OpIEqual, t_bool, first, old, c0, 3u << 16 | OpStore, gvar, first};
            if (!put_n(o, x, sizeof x / 4)) FAIL("out of memory");
            in_main_entry = 2;
        }
        if (op == OpPhi && last) {   // a parent block that was split ends in its last piece
            if (!put_n(o, in, 3)) FAIL("out of memory");
            for (uint32_t k = 3; k + 1 < len; k += 2) { uint32_t par = in[k + 1]; if (!put(o, in[k]) || !put(o, par < bound && last[par] ? last[par] : par)) FAIL("out of memory"); }
            i += len; continue;
        }
        #define SC(id) ((id) < bound && ty[id] < bound && psc[ty[id]] ? psc[ty[id]] - 1 : 0u)
        int drop = 0, atomic = 0;
        if (in_fn && (op == OpStore || op == OpCopyMemory || op == OpCopyMemorySized || op == OpAtomicStore) && len >= 2 && sc_mem(SC(in[1]))) drop = 1;
        else if (in_fn && op == OpImageWrite) drop = 1;
        else if (in_fn && ((op >= OpAtomicExchange && op <= OpAtomicXor) || op == OpAtomicFMinEXT || op == OpAtomicFMaxEXT || op == OpAtomicFAddEXT) && len >= 4 && sc_mem(SC(in[3]))) atomic = 1;
        if (drop || atomic) {
            (*found)++;
            for (size_t j = i; j < nw;) { uint32_t oj = w[j] & 0xffff; if (oj == OpLoopMerge) FAIL("a memory write in a loop header block"); if (is_term(oj)) break; j += w[j] >> 16; }
            uint32_t g = nb++, a = nb++, l = nb++, fb = 0;
            if (atomic) {
                uint32_t sc = SC(in[3]);
                if ((op == OpAtomicCompareExchange || op == OpAtomicCompareExchangeWeak) && len >= 9) fb = in[8];
                else { fb = nb++;
                    if (sc == SCImage) { uint32_t x[] = {3u << 16 | OpUndef, in[1], fb}; if (!put_n(o, x, 3)) FAIL("out of memory"); }
                    else if (sc == SCPhysicalStorageBuffer) { uint32_t x[] = {6u << 16 | OpLoad, in[1], fb, in[3], 2, 4}; if (!put_n(o, x, 6)) FAIL("out of memory"); }   // Aligned 4
                    else { uint32_t x[] = {4u << 16 | OpLoad, in[1], fb, in[3]}; if (!put_n(o, x, 4)) FAIL("out of memory"); } }
            }
            uint32_t x[] = {4u << 16 | OpLoad, t_bool, g, gvar, 3u << 16 | OpSelectionMerge, l, 0, 4u << 16 | OpBranchConditional, g, a, l, 2u << 16 | OpLabel, a};
            if (!put_n(o, x, sizeof x / 4)) FAIL("out of memory");
            if (atomic) { uint32_t r = in[2]; if (!put(o, in[0]) || !put(o, in[1]) || !put(o, nb) || !put_n(o, in + 3, len - 3)) FAIL("out of memory");
                uint32_t ra = nb++, y[] = {2u << 16 | OpBranch, l, 2u << 16 | OpLabel, l, 7u << 16 | OpPhi, in[1], r, ra, a, fb, cur};
                if (!put_n(o, y, sizeof y / 4)) FAIL("out of memory"); }
            else { if (!put_n(o, in, len)) FAIL("out of memory"); uint32_t y[] = {2u << 16 | OpBranch, l, 2u << 16 | OpLabel, l}; if (!put_n(o, y, 4)) FAIL("out of memory"); }
            cur = l; if (rec && cur_orig < bound) rec[cur_orig] = l;
            i += len; continue;
        }
        #undef SC
        if (!put_n(o, in, len)) FAIL("out of memory");
        i += len;
    }
    o->w[3] = nb;
    free(psc); free(ty);
    return 0;
fail:
    free(psc); free(ty);
    return -1;
#undef FAIL
}
int vka_spv_gs_claim(const uint32_t *w, size_t nw, uint32_t binding, uint32_t **out, size_t *out_nw, char *err, size_t errn) {
    if (out) *out = NULL;
    if (nw < 5 || w[0] != 0x07230203) { snprintf(err, errn, "not SPIR-V"); return -1; }
    uint32_t *rec = calloc(w[3], 4); vec_t o = {0}; int found = 0;
    if (!rec) { snprintf(err, errn, "out of memory"); return -1; }
    if (claim_pass(w, nw, binding, NULL, rec, &o, &found, err, errn)) { free(rec); free(o.w); return -1; }
    if (found && out) {
        free(o.w); o = (vec_t){0}; int f2 = 0;
        if (claim_pass(w, nw, binding, rec, NULL, &o, &f2, err, errn)) { free(rec); free(o.w); return -1; }
        *out = o.w; *out_nw = o.n; o.w = NULL;
    }
    free(rec); free(o.w);
    return found;
}

// vka_spv_fout_retype: float colour outputs drawn into integer targets. On Maxwell / Ampere a colour output is a 32-bit register per component and the target's format decides
// how its bits are read: a pixel shader the translator types as float (its outputs computed with float instructions, or moved through float registers) still writes the bits
// it holds into a UINT / SINT target. Vulkan leaves a float output to an integer attachment undefined, and the library's MOD_UINT / MOD_UINT_MIXED variants exist only for
// shaders whose outputs come from integer bits or constants (vk_android_build.py ps_variants). So for a pipeline where a float output meets an integer attachment, the module's
// Output variables at those locations (a float or a float vector) become the unsigned / signed integer type of as many components, each store into one (whole, or a component
// through an access chain) stores the OpBitcast of its value, and each load of one is bit-cast back. The bits reach the target unchanged, as on the Switch.
// Mario Kart World's fragment dcb0504c844f1ecc (DrivePassShaderDefault, paired with task-less mesh programs: by their shape ShadingRateWrite) writes its UINT target 0 this way
enum { SCOutput = 3 };
uint32_t *vka_spv_fout_retype(const uint32_t *w, size_t nw, uint32_t umask, uint32_t smask, size_t *out_nw, char *err, size_t errn) {
#define FAIL(...) do { snprintf(err, errn, __VA_ARGS__); goto fail; } while (0)
    uint32_t *cls = NULL, *loc = NULL, *ty = NULL; vec_t o = {0};   // cls[id]: 1 uint / 2 int, bit 4 the whole variable (else a component chain); ty: for each float type id its components (1..4), 0 none
    if (nw < 5 || w[0] != 0x07230203) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    uint32_t bound = w[3];
    if ((umask | smask) == 0 || (umask & smask)) { snprintf(err, errn, "no output, or an output both uint and int"); return NULL; }
    if (!(cls = calloc(bound, 4)) || !(loc = calloc(bound, 4)) || !(ty = calloc(bound, 4))) FAIL("out of memory");
    for (uint32_t i = 0; i < bound; i++) loc[i] = ~0u;
    uint32_t t_f32 = 0, t_int[2] = {0}, t_ivec[2][5] = {{0}}, p_out_int[2][5] = {{0}};   // [uint/int][components]; the existing types
    uint32_t *ptee = calloc(bound, 4); if (!ptee) FAIL("out of memory");                // Output pointer type → its pointee
    size_t first_fn = nw;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) { free(ptee); FAIL("bad instruction at word %zu", i); }
        if (op == OpDecorate && len >= 4 && w[i + 2] == DecLocation && w[i + 1] < bound) loc[w[i + 1]] = w[i + 3];
        else if (op == OpTypeFloat && len >= 3 && w[i + 2] == 32 && w[i + 1] < bound) { t_f32 = w[i + 1]; ty[t_f32] = 1; }
        else if (op == OpTypeInt && len >= 4 && w[i + 2] == 32) t_int[w[i + 3] ? 1 : 0] = w[i + 1];
        else if (op == OpTypeVector && len >= 4 && w[i + 3] >= 2 && w[i + 3] <= 4 && w[i + 1] < bound) {
            if (w[i + 2] == t_f32 && t_f32) ty[w[i + 1]] = w[i + 3];
            for (int c = 0; c < 2; c++) if (w[i + 2] == t_int[c] && t_int[c]) t_ivec[c][w[i + 3]] = w[i + 1];
        }
        else if (op == OpTypePointer && len >= 4 && w[i + 2] == SCOutput && w[i + 1] < bound) {
            ptee[w[i + 1]] = w[i + 3];
            for (int c = 0; c < 2; c++) { if (w[i + 3] == t_int[c] && t_int[c]) p_out_int[c][1] = w[i + 1]; for (int n = 2; n <= 4; n++) if (w[i + 3] == t_ivec[c][n] && t_ivec[c][n]) p_out_int[c][n] = w[i + 1]; }
        }
        else if (op == OpFunction && first_fn == nw) first_fn = i;
        i += len;
    }
    for (int c = 0; c < 2; c++) t_ivec[c][1] = t_int[c];
    // The output variables to retype: Location in a mask, a pointer to a float or float vector
    uint32_t moved[32], mcomp[32]; int nmoved = 0; uint32_t found = 0, need[2] = {0};   // need[c]: bit n = the integer type of n components (and its pointers) is used
    for (size_t i = 5; i < first_fn;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (op == OpVariable && len >= 4 && w[i + 3] == SCOutput && w[i + 1] < bound && w[i + 2] < bound) {
            uint32_t id = w[i + 2], l = loc[id], pt = ptee[w[i + 1]], n = pt < bound ? ty[pt] : 0;
            if (l < 32 && ((umask | smask) >> l & 1)) {
                if (!n) { free(ptee); FAIL("output %u is not a float or float vector", l); }
                if (len > 4) { free(ptee); FAIL("output %u has an initializer", l); }   // (the translator emits none; re-emitted without it, unwritten components would change)
                if (nmoved == 32) { free(ptee); FAIL("too many outputs"); }
                int c = umask >> l & 1 ? 0 : 1;
                cls[id] = (uint32_t)(c + 1) | 16; mcomp[nmoved] = n; moved[nmoved++] = id;
                found |= 1u << l; need[c] |= 1u << n | 2u;   // (the scalar for component chains)
            }
        }
        i += len;
    }
    free(ptee);
    if (found != (umask | smask)) FAIL("outputs %#x are not float Output variables", (umask | smask) & ~found);
    // New ids for the types the module lacks
    uint32_t nb = bound, mk_t[2][5] = {{0}}, mk_p[2][5] = {{0}};
    for (int c = 0; c < 2; c++) for (int n = 1; n <= 4; n++) if (need[c] >> n & 1) {
        if (!t_ivec[c][n]) t_ivec[c][n] = mk_t[c][n] = nb++;
        if (!p_out_int[c][n]) p_out_int[c][n] = mk_p[c][n] = nb++;
    }
    if ((need[0] && !t_ivec[0][1]) || (need[1] && !t_ivec[1][1])) FAIL("no scalar type");
    // Pass 2: copy, retyping (the new types and the moved variables go right before the first function, as in vka_spv_vin_retype)
    if (!put_n(&o, w, 5)) FAIL("out of memory");
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16; const uint32_t *in = w + i;
        if (i == first_fn) {
            for (int c = 0; c < 2; c++) {
                if (mk_t[c][1]) { uint32_t x[4] = {4u << 16 | OpTypeInt, mk_t[c][1], 32, (uint32_t)c}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
                for (int n = 2; n <= 4; n++) if (mk_t[c][n]) { uint32_t x[4] = {4u << 16 | OpTypeVector, mk_t[c][n], t_ivec[c][1], (uint32_t)n}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
                for (int n = 1; n <= 4; n++) if (mk_p[c][n]) { uint32_t x[4] = {4u << 16 | OpTypePointer, mk_p[c][n], SCOutput, t_ivec[c][n]}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
            }
            for (int k = 0; k < nmoved; k++) { uint32_t x[4] = {4u << 16 | OpVariable, p_out_int[(cls[moved[k]] & 3) - 1][mcomp[k]], moved[k], SCOutput}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
        }
        if (op == OpVariable && len >= 4 && w[i + 2] < bound && cls[w[i + 2]] && i < first_fn) { i += len; continue; }   // re-emitted above
        if ((op == OpAccessChain || op == OpInBoundsAccessChain) && len >= 4 && w[i + 3] < bound && cls[w[i + 3]]) {
            int c = (cls[w[i + 3]] & 3) - 1; uint32_t r = w[i + 2];
            if (r >= bound) FAIL("bad id");
            if (len != 5 || !(cls[w[i + 3]] & 16)) FAIL("an access chain of %u indexes into a retyped output", len - 4);
            cls[r] = (uint32_t)(c + 1);   // a component: pointer to the integer scalar
            if (!put_n(&o, in, len)) FAIL("out of memory");
            o.w[o.n - len + 1] = p_out_int[c][1];
            i += len; continue;
        }
        if (op == OpStore && len >= 3 && w[i + 1] < bound && cls[w[i + 1]]) {
            uint32_t p = w[i + 1], c = (cls[p] & 3) - 1, n = 1;
            if (cls[p] & 16) { for (int k = 0; k < nmoved; k++) if (moved[k] == p) n = mcomp[k]; }
            uint32_t tmp = nb++;
            uint32_t x[4] = {4u << 16 | OpBitcast, t_ivec[c][n], tmp, w[i + 2]}; if (!put_n(&o, x, 4)) FAIL("out of memory");
            if (!put_n(&o, in, len)) FAIL("out of memory");
            o.w[o.n - len + 2] = tmp;
            i += len; continue;
        }
        if (op == OpLoad && len >= 4 && w[i + 3] < bound && cls[w[i + 3]]) {
            uint32_t p = w[i + 3], c = (cls[p] & 3) - 1, n = 1, ft = w[i + 1], r = w[i + 2], tmp = nb++;
            if (cls[p] & 16) { for (int k = 0; k < nmoved; k++) if (moved[k] == p) n = mcomp[k]; }
            if (!put_n(&o, in, len)) FAIL("out of memory");
            o.w[o.n - len + 1] = t_ivec[c][n]; o.w[o.n - len + 2] = tmp;
            uint32_t x[4] = {4u << 16 | OpBitcast, ft, r, tmp}; if (!put_n(&o, x, 4)) FAIL("out of memory");
            i += len; continue;
        }
        if (op != OpName && op != OpMemberName && op != OpEntryPoint && op != OpDecorate && op != OpMemberDecorate && op != OpDecorateId && op != OpDecorateString && op != OpMemberDecorateString
            && i >= first_fn)
            for (uint32_t k = 1; k < len; k++) if (!(op == OpExtInst && k == 4) && w[i + k] < bound && cls[w[i + k]]) FAIL("opcode %u uses a retyped output (id %u)", op, w[i + k]);
        if (!put_n(&o, in, len)) FAIL("out of memory");
        i += len;
    }
    o.w[3] = nb;
    free(cls); free(loc); free(ty);
    *out_nw = o.n; return o.w;
fail:
    free(cls); free(loc); free(ty); free(o.w);
    return NULL;
#undef FAIL
}

// vka_spv_spec_freeze: Qualcomm's Adreno 840 driver (Vulkan 1.4, driver 2150932524) reads SubgroupLocalInvocationId as 0 in every invocation of a compute or mesh shader
// whose module has a specialization constant (any SpecId, used or not, with or without VkSpecializationInfo), and the subgroup masks derived from it (Eq/Ge/Gt/Le/Lt) as
// those of lane 0; the subgroup operations themselves (shuffle, ballot, scans) still use the real lanes, and pixel shaders are not affected. Such a module with its
// specialization constants made plain constants reads its lanes right: SpecId spec_id takes value (a bool one: nonzero is true), the others keep their defaults, and the SpecId
// decorations are dropped. A malloc'd copy (*out_nw words); NULL when the module reads no lane built-in or has no SpecId (nothing to do), or has a specialization constant
// composite or operation (not folded here)
uint32_t *vka_spv_spec_freeze(const uint32_t *w, size_t nw, uint32_t spec_id, uint32_t value, size_t *out_nw) {
    if (nw < 5 || w[0] != 0x07230203) return NULL;
    enum { MAXSPEC = 16 }; uint32_t sid[MAXSPEC], sval[MAXSPEC]; int ns = 0, lane = 0;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) return NULL;
        if (op == OpDecorate && len >= 4 && w[i + 2] == DecSpecId) { if (ns == MAXSPEC) return NULL; sid[ns] = w[i + 1]; sval[ns++] = w[i + 3]; }
        else if (op == OpDecorate && len >= 4 && w[i + 2] == DecBuiltIn && (w[i + 3] == BISubgroupLocalInvocationId || (w[i + 3] >= BIEq && w[i + 3] <= BILt))) lane = 1;
        else if (op == OpSpecConstantComposite || op == OpSpecConstantOp) return NULL;
        i += len;
    }
    if (!lane || !ns) return NULL;
    uint32_t *o = malloc(nw * 4); if (!o) return NULL;
    size_t n = 0; memcpy(o, w, 5 * 4); n = 5;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (op == OpDecorate && len >= 4 && w[i + 2] == DecSpecId) { i += len; continue; }
        memcpy(o + n, w + i, len * 4);
        if ((op == OpSpecConstantTrue || op == OpSpecConstantFalse || op == OpSpecConstant) && len >= 3) {
            int k = 0; while (k < ns && sid[k] != w[i + 2]) k++;
            int mine = k < ns && sval[k] == spec_id;
            if (op == OpSpecConstant) { o[n] = len << 16 | OpConstant; if (mine && len == 4) o[n + 3] = value; }
            else o[n] = len << 16 | (mine ? (value ? OpConstantTrue : OpConstantFalse) : op == OpSpecConstantTrue ? OpConstantTrue : OpConstantFalse);
        }
        n += len; i += len;
    }
    *out_nw = n; return o;
}

// vka_spv_img_retype: shader images and textures the translator types as float, bound to textures of an integer format. On Maxwell / Ampere a formatted surface access
// (SULD.P / SUST.P) and a texture fetch move 32-bit registers, and the bound texture's format decides how their bits are read and written: a float typed shader that packs RGB9E5
// or R11G11B10 texels into integer bits and stores them through an R32_UINT texture view writes those bits (Ocarina of Time's agl_ndsr_vr_light compute shader a335c1db6270c355),
// and one that samples an R16G16_UINT, R32_UINT or RGBA8_UINT view gets the integers in its registers. The translator knows an image's format and a texture's class only from
// the shader facts, and without them (no PC pairing) it declares every formatted image a float image of unknown format and every texture a float texture. Vulkan leaves another
// class than the view's undefined, and a float view of the same size in its place (vka_tex.c class_twin) converts: an R16G16 or R8G8B8A8 one as floats or normalized values,
// and even an R32 float view may flush the bits that make a denormal or NaN. So for a pipeline that binds integer textures there, the module's UniformConstant image and
// sampled image variables at set 0 bindings base + n (n in umask / smask) become images of uint / int sampled type, each read, fetch, sample or gather is bit-cast back to
// the float vector the body expects and each texel written is the bit-cast of its float vector: the bits pass unchanged, as on the Switch. Taken: non-arrayed bindings of an
// unknown-format float storage image, a float sampled image or a combined float image and sampler (not a depth image); any other use of them (a depth comparison, a sparse
// read, an atomic through a texel pointer, a copy, a call argument) refuses the module
enum { OpConstantNull = 46, OpTypeImage = 25, OpTypeSampledImage = 27, OpSampledImage = 86, OpImageSampleImplicitLod = 87, OpImageSampleExplicitLod = 88,
       OpImageSampleProjImplicitLod = 91, OpImageSampleProjExplicitLod = 92, OpImageFetch = 95, OpImageGather = 96, OpImageRead = 98, OpImage = 100,
       OpImageQuerySizeLod = 103, OpImageQuerySize = 104, OpImageQueryLod = 105, OpImageQueryLevels = 106, OpImageQuerySamples = 107, SCUniformConstant = 0 };
static int texel_read_op(uint32_t op) {   // a read whose result is the texel vector (operand 3 the image or sampled image)
    return op == OpImageSampleImplicitLod || op == OpImageSampleExplicitLod || op == OpImageSampleProjImplicitLod || op == OpImageSampleProjExplicitLod
        || op == OpImageFetch || op == OpImageGather || op == OpImageRead;
}
uint32_t *vka_spv_img_retype(const uint32_t *w, size_t nw, uint32_t base, uint64_t umask, uint64_t smask, size_t *out_nw, char *err, size_t errn) {
#define FAIL(...) do { snprintf(err, errn, __VA_ARGS__); goto fail; } while (0)
    uint32_t *cls = NULL, *bind = NULL, *set = NULL, *ty = NULL, *rt = NULL, *ptee = NULL, *si_of = NULL, *limg = NULL; vec_t o = {0};
    // cls[id]: 1 uint / 2 int (bit 4: a retyped variable, else a loaded image; bit 5: a sampled image); ty[id]: components of a float scalar / vector type; rt[id]: an id's
    // result type; si_of[id]: the image type of sampled image type id
    if (nw < 5 || w[0] != 0x07230203) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    uint32_t bound = w[3];
    if ((umask | smask) == 0 || (umask & smask)) { snprintf(err, errn, "no image, or an image both uint and int"); return NULL; }
    if (!(cls = calloc(bound, 4)) || !(bind = calloc(bound, 4)) || !(set = calloc(bound, 4)) || !(ty = calloc(bound, 4)) || !(rt = calloc(bound, 4)) || !(ptee = calloc(bound, 4))
        || !(si_of = calloc(bound, 4)) || !(limg = calloc(bound, 4))) FAIL("out of memory");
    for (uint32_t i = 0; i < bound; i++) bind[i] = set[i] = ~0u;
    enum { MAXIMG = 16 };
    struct { uint32_t f[8]; } img[MAXIMG]; uint32_t img_id[MAXIMG]; int nimg = 0;   // every OpTypeImage: its 8 operand words after the result (sampled type .. format)
    uint32_t t_f32 = 0, t_int[2] = {0}, t_ivec[2][5] = {{0}};
    size_t first_fn = nw;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) FAIL("bad instruction at word %zu", i);
        if (op == OpDecorate && len >= 4 && w[i + 1] < bound) { if (w[i + 2] == DecBinding) bind[w[i + 1]] = w[i + 3]; else if (w[i + 2] == DecDescriptorSet) set[w[i + 1]] = w[i + 3]; }
        else if (op == OpTypeFloat && len >= 3 && w[i + 2] == 32 && w[i + 1] < bound) { t_f32 = w[i + 1]; ty[t_f32] = 1; }
        else if (op == OpTypeInt && len >= 4 && w[i + 2] == 32) t_int[w[i + 3] ? 1 : 0] = w[i + 1];
        else if (op == OpTypeVector && len >= 4 && w[i + 3] >= 2 && w[i + 3] <= 4 && w[i + 1] < bound) {
            if (w[i + 2] == t_f32 && t_f32) ty[w[i + 1]] = w[i + 3];
            for (int c = 0; c < 2; c++) if (w[i + 2] == t_int[c] && t_int[c]) t_ivec[c][w[i + 3]] = w[i + 1];
        }
        else if (op == OpTypeImage && len >= 9 && w[i + 1] < bound) { if (nimg == MAXIMG) FAIL("more than %d image types", MAXIMG); img_id[nimg] = w[i + 1]; memset(img[nimg].f, 0, 32); memcpy(img[nimg].f, w + i + 2, 7 * 4); nimg++; }
        else if (op == OpTypeSampledImage && len >= 3 && w[i + 1] < bound) si_of[w[i + 1]] = w[i + 2];
        else if (op == OpTypePointer && len >= 4 && w[i + 2] == SCUniformConstant && w[i + 1] < bound) ptee[w[i + 1]] = w[i + 3];
        else if (op == OpFunction && first_fn == nw) first_fn = i;
        if ((i >= first_fn || op == OpConstant || op == OpConstantComposite || op == OpConstantNull || op == OpUndef) && len >= 3 && w[i + 1] < bound && w[i + 2] < bound
            && op != OpStore && op != OpImageWrite && op != OpDecorate && op != OpName && op != OpFunction) rt[w[i + 2]] = w[i + 1];
        i += len;
    }
    for (int c = 0; c < 2; c++) t_ivec[c][1] = t_int[c];
    // The variables to retype: set 0, binding base + n of a mask, a pointer to a float, non-arrayed, unknown-format storage image (Sampled 2), a float sampled image (Sampled 1)
    // or a sampled image type of one (a combined image and sampler)
    enum { MAXV = 64 };
    uint32_t vid[MAXV], vimg[MAXV]; int nv = 0; uint64_t found = 0;
    for (size_t i = 5; i < first_fn;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (op == OpVariable && len >= 4 && w[i + 3] == SCUniformConstant && w[i + 2] < bound && w[i + 1] < bound) {
            uint32_t id = w[i + 2], b = bind[id];
            if (set[id] == 0 && b >= base && b - base < 64 && ((umask | smask) >> (b - base) & 1)) {
                uint32_t pt = ptee[w[i + 1]]; int comb = 0;
                if (pt && pt < bound && si_of[pt]) { pt = si_of[pt]; comb = 1; }
                int k = 0; while (k < nimg && img_id[k] != pt) k++;
                if (k == nimg) FAIL("binding %u is not an image (or an array of them)", b);
                const uint32_t *f = img[k].f;   // sampled type, dim, depth, arrayed, ms, sampled, format
                int storage = f[5] == 2 && f[6] == 0 && !comb, sampled = f[5] == 1 && f[2] != 1;
                if (f[0] != t_f32 || !(storage || sampled)) FAIL("binding %u is not a float storage image of unknown format or a float texture", b);
                if (nv == MAXV) FAIL("too many images");
                int c = umask >> (b - base) & 1 ? 0 : 1;
                cls[id] = (uint32_t)(c + 1) | 16 | (comb ? 32 : 0); vid[nv] = id; vimg[nv++] = (uint32_t)k;
                found |= 1ull << (b - base);
            }
        }
        i += len;
    }
    if (found != (umask | smask)) FAIL("bindings %#llx are not image or texture variables", (unsigned long long)((umask | smask) & ~found));
    // New ids: the integer scalar / vector types the module lacks, an integer twin of each image type taken (or the existing one), its sampled image type (for a texture),
    // and pointers to them
    uint32_t nb = bound, mk_t[2][5] = {{0}}, need[2] = {0};
    for (int k = 0; k < nv; k++) need[(cls[vid[k]] & 3) - 1] = 1;
    for (int c = 0; c < 2; c++) if (need[c]) for (int n = 1; n <= 4; n++) if (!t_ivec[c][n]) t_ivec[c][n] = mk_t[c][n] = nb++;
    uint32_t twin[MAXIMG][2] = {{0}}, mk_twin[MAXIMG][2] = {{0}}, ptwin[MAXIMG][2] = {{0}}, mk_ptwin[MAXIMG][2] = {{0}};
    uint32_t stwin[MAXIMG][2] = {{0}}, mk_stwin[MAXIMG][2] = {{0}}, pstwin[MAXIMG][2] = {{0}}, mk_pstwin[MAXIMG][2] = {{0}};
    for (int k = 0; k < nv; k++) {
        int c = (cls[vid[k]] & 3) - 1, m = (int)vimg[k], comb = (cls[vid[k]] & 32) != 0;
        if (!twin[m][c]) {
            for (int j = 0; j < nimg; j++) if (img[j].f[0] == t_int[c] && t_int[c] && !memcmp(img[j].f + 1, img[m].f + 1, 6 * 4)) twin[m][c] = img_id[j];
            if (!twin[m][c]) twin[m][c] = mk_twin[m][c] = nb++;
            if (img[m].f[5] == 1) {   // a texture: its sampled image type (OpSampledImage of a separate one makes it too)
                for (uint32_t x = 0; x < bound && !mk_twin[m][c] && !stwin[m][c]; x++) if (si_of[x] == twin[m][c]) stwin[m][c] = x;
                if (!stwin[m][c]) stwin[m][c] = mk_stwin[m][c] = nb++;
            }
        }
        uint32_t (*pt)[2] = comb ? pstwin : ptwin, (*mk)[2] = comb ? mk_pstwin : mk_ptwin, pointee = comb ? stwin[m][c] : twin[m][c];
        if (pt[m][c]) continue;
        for (uint32_t p = 0; p < bound && !pt[m][c]; p++) if (ptee[p] == pointee && pointee < bound) pt[m][c] = p;
        if (!pt[m][c]) pt[m][c] = mk[m][c] = nb++;
    }
    // Pass 2: copy, retyping (the new types and the moved variables go right before the first function)
    if (!put_n(&o, w, 5)) FAIL("out of memory");
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16; const uint32_t *in = w + i;
        if (i == first_fn) {
            for (int c = 0; c < 2; c++) {
                if (mk_t[c][1]) { uint32_t x[4] = {4u << 16 | OpTypeInt, mk_t[c][1], 32, (uint32_t)c}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
                for (int n = 2; n <= 4; n++) if (mk_t[c][n]) { uint32_t x[4] = {4u << 16 | OpTypeVector, mk_t[c][n], t_ivec[c][1], (uint32_t)n}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
            }
            for (int m = 0; m < nimg; m++) for (int c = 0; c < 2; c++) {
                if (mk_twin[m][c]) { uint32_t x[9] = {9u << 16 | OpTypeImage, mk_twin[m][c], t_ivec[c][1]}; memcpy(x + 3, img[m].f + 1, 6 * 4); if (!put_n(&o, x, 9)) FAIL("out of memory"); }
                if (mk_stwin[m][c]) { uint32_t x[3] = {3u << 16 | OpTypeSampledImage, mk_stwin[m][c], twin[m][c]}; if (!put_n(&o, x, 3)) FAIL("out of memory"); }
                if (mk_ptwin[m][c]) { uint32_t x[4] = {4u << 16 | OpTypePointer, mk_ptwin[m][c], SCUniformConstant, twin[m][c]}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
                if (mk_pstwin[m][c]) { uint32_t x[4] = {4u << 16 | OpTypePointer, mk_pstwin[m][c], SCUniformConstant, stwin[m][c]}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
            }
            for (int k = 0; k < nv; k++) { int c = (cls[vid[k]] & 3) - 1; uint32_t x[4] = {4u << 16 | OpVariable, cls[vid[k]] & 32 ? pstwin[vimg[k]][c] : ptwin[vimg[k]][c], vid[k], SCUniformConstant};
                                           if (!put_n(&o, x, 4)) FAIL("out of memory"); }
        }
        if (op == OpVariable && len >= 4 && w[i + 2] < bound && cls[w[i + 2]] && i < first_fn) { i += len; continue; }   // re-emitted above
        if (op == OpLoad && len >= 4 && w[i + 3] < bound && (cls[w[i + 3]] & 16) && w[i + 2] < bound) {
            uint32_t v = w[i + 3], c = (cls[v] & 3) - 1; int k = 0; while (vid[k] != v) k++;
            cls[w[i + 2]] = (c + 1) | (cls[v] & 32); limg[w[i + 2]] = vimg[k] + 1;
            if (!put_n(&o, in, len)) FAIL("out of memory");
            o.w[o.n - len + 1] = cls[v] & 32 ? stwin[vimg[k]][c] : twin[vimg[k]][c];
            i += len; continue;
        }
        if ((op == OpSampledImage || op == OpImage) && len >= 4 && w[i + 3] < bound && cls[w[i + 3]] && w[i + 2] < bound) {   // a texture and a sampler combined, or the image of a combined one
            uint32_t x3 = w[i + 3], c = (cls[x3] & 3) - 1, m = limg[x3] - 1;
            if (!limg[x3] || (op == OpSampledImage) == ((cls[x3] & 32) != 0)) FAIL("opcode %u on a retyped image of the other kind (id %u)", op, x3);
            if (op == OpSampledImage && !stwin[m][c]) FAIL("a storage image combined with a sampler (id %u)", x3);
            cls[w[i + 2]] = (c + 1) | (op == OpSampledImage ? 32 : 0); limg[w[i + 2]] = m + 1;
            if (!put_n(&o, in, len)) FAIL("out of memory");
            o.w[o.n - len + 1] = op == OpSampledImage ? stwin[m][c] : twin[m][c];
            i += len; continue;
        }
        if (texel_read_op(op) && len >= 5 && w[i + 3] < bound && cls[w[i + 3]]) {
            uint32_t c = (cls[w[i + 3]] & 3) - 1, ft = w[i + 1], r = w[i + 2], n = ft < bound ? ty[ft] : 0, tmp = nb++;
            if (!n) FAIL("a read of a retyped image into a non-float type %u", ft);
            if (!put_n(&o, in, len)) FAIL("out of memory");
            o.w[o.n - len + 1] = t_ivec[c][n]; o.w[o.n - len + 2] = tmp;
            uint32_t x[4] = {4u << 16 | OpBitcast, ft, r, tmp}; if (!put_n(&o, x, 4)) FAIL("out of memory");
            i += len; continue;
        }
        if (op == OpImageWrite && len >= 4 && w[i + 1] < bound && cls[w[i + 1]]) {
            uint32_t c = (cls[w[i + 1]] & 3) - 1, tx = w[i + 3], ft = tx < bound ? rt[tx] : 0, n = ft && ft < bound ? ty[ft] : 0, tmp = nb++;
            if (!n) FAIL("a write of a non-float texel (id %u) into a retyped image", tx);
            uint32_t x[4] = {4u << 16 | OpBitcast, t_ivec[c][n], tmp, tx}; if (!put_n(&o, x, 4)) FAIL("out of memory");
            if (!put_n(&o, in, len)) FAIL("out of memory");
            o.w[o.n - len + 3] = tmp;
            i += len; continue;
        }
        int query = op == OpImageQuerySize || op == OpImageQuerySizeLod || op == OpImageQueryLevels || op == OpImageQuerySamples || op == OpImageQueryLod;   // (the image operand only: their results are integers, or the LOD)
        if (!query && op != OpName && op != OpMemberName && op != OpEntryPoint && op != OpDecorate && op != OpMemberDecorate && op != OpDecorateId && op != OpDecorateString
            && op != OpMemberDecorateString && i >= first_fn)
            for (uint32_t k = 1; k < len; k++) if (!(op == OpExtInst && k == 4) && w[i + k] < bound && cls[w[i + k]]) FAIL("opcode %u uses a retyped image (id %u)", op, w[i + k]);
        if (!put_n(&o, in, len)) FAIL("out of memory");
        i += len;
    }
    o.w[3] = nb;
    free(cls); free(bind); free(set); free(ty); free(rt); free(ptee); free(si_of); free(limg);
    *out_nw = o.n; return o.w;
fail:
    free(cls); free(bind); free(set); free(ty); free(rt); free(ptee); free(si_of); free(limg); free(o.w);
    return NULL;
#undef FAIL
}

// vka_spv_instance: an instanced variant of a vertex or pixel shader (vka_draw.c's instanced runs, DM_VK_INSTANCE). Draws that repeat one mesh with only one uniform
// block's offset changed become one instanced draw: every read of the block at `binding` (the translator's vec4 data[4096] constant buffer) goes to data[i + d],
// d (vec4 units) a uint vertex input at location `loc`, fed per instance by the replay, and passed on as a flat uint output at the same location; in the pixel shader a
// flat uint input at `loc`. Checked against a Python reference built on SPIRV-Tools (for Donkey Kong Bananza's 14 most used
// pairs both give the same module byte for byte once reassembled, and spirv-val accepts it), made at pipeline time. Where a read of the block could not be moved (a chain with one index, a load of the whole
// block, the block handed to a function) this refuses the shader instead
enum { OpTypeVoid = 19, OpTypeForwardPointerX = 39, OpFunctionCall = 57, OpIAdd = 128, DecFlat = 14, BIInstanceIndex = 43 };
static int no_result(uint32_t op) {   // function-body instructions without a result type (the rest carry [type, result] in words 1-2)
    return op == OpStore || op == OpBranch || op == OpBranchConditional || op == OpSwitch || op == OpReturn || op == OpReturnValue || op == OpKill || op == OpUnreachable
        || op == OpSelectionMerge || op == OpLoopMerge || op == OpLabel || op == OpCopyMemory || op == OpCopyMemorySized || op == OpImageWrite || op == OpAtomicStore
        || op == OpTerminateInvocation || op == OpFunctionEnd || op == 224 || op == 225 || op == 8 || op == 317 || op == 5380 || op == 218 || op == 219;
}
uint32_t *vka_spv_instance(const uint32_t *w, size_t nw, uint32_t binding, uint32_t loc, size_t *out_nw, char *err, size_t errn) {
#undef FAIL
#define FAIL(...) do { snprintf(err, errn, __VA_ARGS__); goto fail; } while (0)
    uint32_t *type_of = NULL; vec_t o = {0};
    if (nw < 5 || w[0] != 0x07230203) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    uint32_t bound = w[3];
    if (!(type_of = calloc(bound, 4))) { snprintf(err, errn, "out of memory"); return NULL; }
    // Pass 1: the stage and entry point, the block's variable, the int types, the places the additions go, the result type of every value an index can be
    int model = -1; uint32_t entry = 0, var = 0, t_u = 0, t_s = 0;
    size_t first_type = 0, first_dec = 0, first_fn = 0, last_gvar = 0;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) FAIL("bad instruction at word %zu", i);
        if (op == OpEntryPoint && model < 0 && len >= 3) { model = (int)w[i + 1]; entry = w[i + 2]; }
        else if (op == OpDecorate && len >= 4 && w[i + 2] == DecBinding && w[i + 3] == binding) var = w[i + 1];
        else if (op == OpDecorate && len >= 4 && w[i + 2] == DecLocation && w[i + 3] == loc) FAIL("location %u is taken", loc);
        else if (op == OpDecorate && len >= 4 && w[i + 2] == DecBuiltIn && w[i + 3] == BIInstanceIndex) FAIL("the shader reads its instance index");
        else if (op == OpTypeInt && len >= 4 && w[i + 2] == 32) { if (w[i + 3] && !t_s) t_s = w[i + 1]; else if (!w[i + 3] && !t_u) t_u = w[i + 1]; }
        if (op == OpDecorate && !first_dec) first_dec = i;
        if (op >= OpTypeVoid && op < OpTypeForwardPointerX && !first_type) first_type = i;
        if (op == OpFunction && !first_fn) first_fn = i;
        if (op == OpVariable && !first_fn) last_gvar = i;
        if ((op == OpConstant || op == OpSpecConstant) && len >= 3 && w[i + 2] < bound) type_of[w[i + 2]] = w[i + 1];
        else if (first_fn && op != OpFunction && !no_result(op) && len >= 3 && w[i + 2] < bound) type_of[w[i + 2]] = w[i + 1];
        i += len;
    }
    if (model != 0 && model != 4) FAIL("only vertex and pixel shaders (execution model %d)", model);
    if (!var) FAIL("no variable at binding %u", binding);
    if (!first_type || !first_dec || !first_fn || !last_gvar) FAIL("no types, decorations, functions or global variables");
    // New ids in the tool's order: uint (when missing), the Input pointer, the input; for a vertex shader the Output pointer and the output
    uint32_t nid = bound, u_new = 0;
    if (!t_u) t_u = u_new = nid++;
    uint32_t p_in = nid++, v_in = nid++, p_out = 0, v_out = 0;
    if (model == 0) { p_out = nid++; v_out = nid++; }
    // Pass 2: the module with the additions; per function the input loaded once (after the entry block's variables) and every chain into the block moved by it
    if (!put_n(&o, w, 5)) FAIL("out of memory");
    int in_fn = 0, need_load = 0; uint32_t fn = 0, ld = 0, ldi = 0, moved = 0;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (i == first_dec) {
            uint32_t d[] = {4u << 16 | OpDecorate, v_in, DecLocation, loc, 3u << 16 | OpDecorate, v_in, DecFlat};
            if (model == 0) { uint32_t dv[] = {4u << 16 | OpDecorate, v_in, DecLocation, loc, 4u << 16 | OpDecorate, v_out, DecLocation, loc, 3u << 16 | OpDecorate, v_out, DecFlat};
                              if (!put_n(&o, dv, 11)) FAIL("out of memory"); }
            else if (!put_n(&o, d, 7)) FAIL("out of memory");
        }
        if (op == OpFunction) { in_fn = 1; fn = w[i + 2]; need_load = 0; if (!put_n(&o, w + i, len)) FAIL("out of memory"); i += len; continue; }
        if (op == OpLabel && in_fn && !need_load && !ld) { need_load = 1; if (!put_n(&o, w + i, len)) FAIL("out of memory"); i += len; continue; }
        if (in_fn && need_load == 1 && op != OpVariable) {   // the entry block's loads, after its variables
            ld = nid++; ldi = t_s ? nid++ : 0;
            uint32_t l[] = {4u << 16 | OpLoad, t_u, ld, v_in}; if (!put_n(&o, l, 4)) FAIL("out of memory");
            if (ldi) { uint32_t b[] = {4u << 16 | OpBitcast, t_s, ldi, ld}; if (!put_n(&o, b, 4)) FAIL("out of memory"); }
            if (v_out && fn == entry) { uint32_t s[] = {3u << 16 | OpStore, v_out, ld}; if (!put_n(&o, s, 3)) FAIL("out of memory"); }
            need_load = 2;
        }
        if ((op == OpAccessChain || op == OpInBoundsAccessChain) && len >= 4 && w[i + 3] == var) {
            if (len < 6) FAIL("a chain into the block with one index");
            uint32_t idx = w[i + 5], it = idx < bound ? type_of[idx] : 0, add = nid++;
            if (it != t_u && !(it == t_s && t_s)) FAIL("an index of a type other than a 32-bit int");
            uint32_t a[] = {5u << 16 | OpIAdd, it, add, idx, it == t_u ? ld : ldi}; if (!put_n(&o, a, 5)) FAIL("out of memory");
            size_t at = o.n; if (!put_n(&o, w + i, len)) FAIL("out of memory");
            o.w[at + 5] = add; moved++; i += len; continue;
        }
        if ((op == OpLoad && len >= 4 && w[i + 3] == var) || (op == OpStore && len >= 3 && w[i + 1] == var) || (op == OpCopyObject && len >= 4 && w[i + 3] == var)
            || ((op == OpPtrAccessChain || op == OpInBoundsPtrAccessChain) && len >= 4 && w[i + 3] == var)) FAIL("the block used other than through chains");
        if (op == OpFunctionCall) for (uint32_t k = 4; k < len; k++) if (w[i + k] == var) FAIL("the block handed to a function");
        if (op == OpFunctionEnd) { in_fn = 0; ld = ldi = 0; }
        if (op == OpEntryPoint) {   // the interface gets the new variables
            size_t at = o.n; if (!put_n(&o, w + i, len) || !put(&o, v_in) || (v_out && !put(&o, v_out))) FAIL("out of memory");
            o.w[at] = (len + 1 + (v_out != 0)) << 16 | OpEntryPoint; i += len; continue;
        }
        if (!put_n(&o, w + i, len)) FAIL("out of memory");
        if (i == first_type) {
            if (u_new) { uint32_t t[] = {4u << 16 | OpTypeInt, u_new, 32, 0}; if (!put_n(&o, t, 4)) FAIL("out of memory"); }
            uint32_t p[] = {4u << 16 | OpTypePointer, p_in, SCInput, t_u}; if (!put_n(&o, p, 4)) FAIL("out of memory");
            if (p_out) { uint32_t q[] = {4u << 16 | OpTypePointer, p_out, SCOutput, t_u}; if (!put_n(&o, q, 4)) FAIL("out of memory"); }
        }
        if (i == last_gvar) {
            uint32_t v[] = {4u << 16 | OpVariable, p_in, v_in, SCInput}; if (!put_n(&o, v, 4)) FAIL("out of memory");
            if (v_out) { uint32_t x[] = {4u << 16 | OpVariable, p_out, v_out, SCOutput}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
        }
        i += len;
    }
    if (!moved) FAIL("no reads of the block");
    o.w[3] = nid;
    free(type_of); *out_nw = o.n; return o.w;
fail:
    free(type_of); free(o.w); return NULL;
#undef FAIL
}

// vka_spv_gs_link: the pixel shader's inputs a geometry shader does not write. A passthrough geometry shader (SPH word 0 bit 24) hands the rasterizer its input primitive
// with every vertex attribute as the vertex shader wrote it; the device has no SPV_NV_geometry_shader_passthrough, so the translator emits the vertices itself
// (EmitterContext gs_passthrough false) and copies the attributes the next stage reads, which it learns only from a linked pixel shader (AttributeUsage.PassthroughAttributes,
// set by TranslatorContext.SetNextStage). The library translates each shader alone, so those copies are missing: DKB's terrain culling geometry shader 5d537f7630ec3671
// writes only gl_Position while the ground's pixel shader 7f7781d3621f0ce6 reads location 19. Turnip links that (the input reads undefined values); Qualcomm's Adreno
// driver (build 718a07726a) refuses the whole pipeline with VK_ERROR_UNKNOWN (-13), so the breakable ground was never drawn. Here, at pipeline time, where the three modules
// are known: each scalar or vector pixel input (32-bit float, int or uint) at a location the geometry shader has no output for gets an output, written before every
// OpEmitVertex from the vertex shader's output at that location for the vertex being emitted (the gl_in index of that vertex's position read, as the translator writes it
// right before; else vertex 0), or a null value when the vertex shader does not write that location either (undefined on the hardware too). *copied / *nulled: the locations.
// NULL with err empty: nothing to add
enum { OpTypeArrayL = 28, OpConstantNullL = 46, OpEmitVertexL = 218, OpEmitStreamVertexL = 220, OpMemberDecorateL = 72, BIPositionL = 0, DecComponentL = 2 };
typedef struct { const uint32_t *w; size_t n; uint32_t bound, *op, *a1, *a2, *a3; } spvmod_t;   // per id declared before the first function: its opcode and operands (smod_open)
static int smod_open(spvmod_t *m, const uint32_t *w, size_t n) {
    memset(m, 0, sizeof *m); m->w = w; m->n = n;
    if (n < 5 || w[0] != 0x07230203) return 0;
    m->bound = w[3];
    if (!(m->op = calloc(m->bound, 4)) || !(m->a1 = calloc(m->bound, 4)) || !(m->a2 = calloc(m->bound, 4)) || !(m->a3 = calloc(m->bound, 4))) return 0;
    for (size_t i = 5; i < n;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > n) return 0;
        if (op == OpFunction) break;
        // a type: its operands after the result; a variable or constant: its type, then the operands after the result (storage class; value)
        uint32_t r = 0, a[3] = {0};
        if (op == OpTypeFloat || op == OpTypeInt || op == OpTypeVector || op == OpTypePointer || op == OpTypeArrayL || op == OpTypeStruct) {
            r = w[i + 1]; for (int k = 0; k < 3; k++) a[k] = 2u + k < len ? w[i + 2 + k] : 0; }
        else if ((op == OpVariable || op == OpConstant) && len >= 4) { r = w[i + 2]; a[0] = w[i + 1]; a[1] = w[i + 3]; a[2] = len > 4 ? w[i + 4] : 0; }
        if (r && r < m->bound) { m->op[r] = op; m->a1[r] = a[0]; m->a2[r] = a[1]; m->a3[r] = a[2]; }
        i += len;
    }
    return 1;
}
static void smod_close(spvmod_t *m) { free(m->op); free(m->a1); free(m->a2); free(m->a3); }
// A type's signature: kind (1 float, 2 int, 3 uint, all 32-bit) << 4 | components; 0 = not a 32-bit scalar or vector
static uint32_t smod_sig(const spvmod_t *m, uint32_t t) {
    if (t >= m->bound) return 0;
    uint32_t n = 1;
    if (m->op[t] == OpTypeVector) { n = m->a2[t]; t = m->a1[t]; if (t >= m->bound || n < 2 || n > 4) return 0; }
    if (m->op[t] == OpTypeFloat && m->a1[t] == 32) return 1u << 4 | n;
    if (m->op[t] == OpTypeInt && m->a1[t] == 32) return (m->a2[t] ? 2u : 3u) << 4 | n;
    return 0;
}
// The user Input or Output variables (sc) by Location: sig[loc] their type's signature (0 none, 0xff a location whose variable has another type or a Component)
static void smod_io(const spvmod_t *m, uint32_t sc, uint8_t sig[32]) {
    memset(sig, 0, 32);
    uint8_t *comp = calloc(m->bound, 1); uint32_t *loc = malloc(m->bound * 4); if (!comp || !loc) { free(comp); free(loc); return; }
    for (uint32_t i = 0; i < m->bound; i++) loc[i] = ~0u;
    for (size_t i = 5; i < m->n;) {
        uint32_t op = m->w[i] & 0xffff, len = m->w[i] >> 16;
        if (op == OpFunction) break;
        if (op == OpDecorate && len >= 4 && m->w[i + 1] < m->bound) { if (m->w[i + 2] == DecLocation) loc[m->w[i + 1]] = m->w[i + 3]; else if (m->w[i + 2] == DecComponentL) comp[m->w[i + 1]] = 1; }
        i += len;
    }
    for (uint32_t v = 0; v < m->bound; v++) {
        if (m->op[v] != OpVariable || m->a2[v] != sc || loc[v] >= 32) continue;
        uint32_t pt = m->a1[v], s = pt < m->bound && m->op[pt] == OpTypePointer ? smod_sig(m, m->a2[pt]) : 0;
        sig[loc[v]] = comp[v] || !s ? 0xff : (uint8_t)s;
    }
    free(comp); free(loc);
}
uint32_t *vka_spv_gs_link(const uint32_t *gw, size_t gn, const uint32_t *vw, size_t vn, const uint32_t *fw, size_t fn, uint32_t *copied, uint32_t *nulled, size_t *out_nw, char *err, size_t errn) {
#define FAIL(...) do { snprintf(err, errn, __VA_ARGS__); goto fail; } while (0)
    spvmod_t G, Vm, F; vec_t o = {0}, decl = {0}, annot = {0}; uint8_t *isconst = NULL;   // isconst: 2 a Position block, then 1 an integer constant
    *copied = *nulled = 0; err[0] = 0;
    int okg = smod_open(&G, gw, gn), okv = smod_open(&Vm, vw, vn), okf = smod_open(&F, fw, fn);
    if (!okg || !okv || !okf) FAIL("not SPIR-V (%s)", !okg ? "geometry" : !okv ? "vertex" : "pixel");
    uint8_t fin[32], vout[32], gout[32]; smod_io(&F, SCInput, fin); smod_io(&Vm, SCOutput, vout); smod_io(&G, SCOutput, gout);
    uint32_t need = 0;
    for (int l = 0; l < 32; l++) if (fin[l] && fin[l] != 0xff && !gout[l]) need |= 1u << l;
    if (!need) goto none;
    // gl_in: the Input array of a block whose member 0 is BuiltIn Position; its length; constant ids (indexes taken from its access chains)
    uint32_t glin = 0, nvert = 0, ep_at = 0, first_fn = 0, first_annot = 0;
    if (!(isconst = calloc(G.bound, 1))) FAIL("out of memory");   // first: the blocks with a Position member 0 (gl_PerVertex in and out), then the integer constants
    for (size_t i = 5; i < gn;) {
        uint32_t op = gw[i] & 0xffff, len = gw[i] >> 16;
        if (op == OpFunction) { first_fn = (uint32_t)i; break; }
        if (op == OpEntryPoint) ep_at = (uint32_t)i;
        if (is_annot(op) && !first_annot) first_annot = (uint32_t)i;
        if (op == OpMemberDecorateL && len >= 5 && gw[i + 2] == 0 && gw[i + 3] == DecBuiltIn && gw[i + 4] == BIPositionL && gw[i + 1] < G.bound) isconst[gw[i + 1]] = 2;
        i += len;
    }
    if (!first_fn || !ep_at || !first_annot) FAIL("no function, entry point or decoration");
    for (uint32_t v = 0; v < G.bound; v++) {
        if (G.op[v] != OpVariable || G.a2[v] != SCInput) continue;
        uint32_t pt = G.a1[v], at = pt < G.bound ? G.a2[pt] : 0;
        if (at < G.bound && G.op[at] == OpTypeArrayL && G.a1[at] < G.bound && isconst[G.a1[at]] == 2 && G.a2[at] < G.bound && G.op[G.a2[at]] == OpConstant) { glin = v; nvert = G.a2[G.a2[at]]; }
    }
    if (!glin || !nvert || nvert > 6) FAIL("no gl_in array");
    for (uint32_t v = 0; v < G.bound; v++) isconst[v] = G.op[v] == OpConstant && G.a1[v] < G.bound && G.op[G.a1[v]] == OpTypeInt;
    // Types: reused when the module has them (a second declaration of a scalar, vector or pointer type is invalid), else declared before the first function
    uint32_t nb = G.bound;
    #define FIND(cond) ({ uint32_t _r = 0; for (uint32_t _t = 1; _t < G.bound && !_r; _t++) if (cond) _r = _t; _r; })
    uint32_t sc_t[4] = {0}, vec_t_[4][5] = {{0}};
    uint32_t mkp_sc[64], mkp_pt[64], mkp_id[64]; int nmkp = 0;   // pointer types made here
    uint32_t outv[32] = {0}, inv[32] = {0}, pin[32] = {0}, nul[32] = {0}, ty[32] = {0};
    for (int l = 0; l < 32; l++) if (need >> l & 1) {
        uint32_t s = fin[l], k = s >> 4, n = s & 15;
        if (!sc_t[k]) {
            sc_t[k] = k == 1 ? FIND(G.op[_t] == OpTypeFloat && G.a1[_t] == 32) : FIND(G.op[_t] == OpTypeInt && G.a1[_t] == 32 && G.a2[_t] == (k == 2));
            if (!sc_t[k]) { sc_t[k] = nb++; uint32_t x[4] = {(k == 1 ? 3u : 4u) << 16 | (k == 1 ? OpTypeFloat : OpTypeInt), sc_t[k], 32, k == 2}; if (!put_n(&decl, x, k == 1 ? 3 : 4)) FAIL("out of memory"); }
        }
        uint32_t t = sc_t[k];
        if (n > 1) {
            if (!vec_t_[k][n]) { vec_t_[k][n] = FIND(G.op[_t] == OpTypeVector && G.a1[_t] == sc_t[k] && G.a2[_t] == n);
                                 if (!vec_t_[k][n]) { vec_t_[k][n] = nb++; uint32_t x[4] = {4u << 16 | OpTypeVector, vec_t_[k][n], sc_t[k], n}; if (!put_n(&decl, x, 4)) FAIL("out of memory"); } }
            t = vec_t_[k][n];
        }
        ty[l] = t;
        for (int pass = 0; pass < 2; pass++) {   // the Output pointer, then (a copy) the Input pointer to the same type
            uint32_t sc = pass ? SCInput : SCOutput;
            if (pass && vout[l] != s) break;
            uint32_t p = FIND(G.op[_t] == OpTypePointer && G.a1[_t] == sc && G.a2[_t] == t);
            for (int q = 0; q < nmkp && !p; q++) if (mkp_sc[q] == sc && mkp_pt[q] == t) p = mkp_id[q];
            if (!p) { if (nmkp == 64) FAIL("too many types"); p = nb++; mkp_sc[nmkp] = sc; mkp_pt[nmkp] = t; mkp_id[nmkp++] = p; uint32_t x[4] = {4u << 16 | OpTypePointer, p, sc, t}; if (!put_n(&decl, x, 4)) FAIL("out of memory"); }
            if (!pass) { outv[l] = nb++; uint32_t x[4] = {4u << 16 | OpVariable, p, outv[l], SCOutput}; if (!put_n(&decl, x, 4)) FAIL("out of memory"); }
            else pin[l] = p;
        }
        uint32_t d[4] = {4u << 16 | OpDecorate, outv[l], DecLocation, (uint32_t)l}; if (!put_n(&annot, d, 4)) FAIL("out of memory");
        if (pin[l]) {   // uint length, the array type, its Input pointer, the variable
            uint32_t u = FIND(G.op[_t] == OpTypeInt && G.a1[_t] == 32 && G.a2[_t] == 0);
            if (!u) { if (!sc_t[3]) { sc_t[3] = nb++; uint32_t x[4] = {4u << 16 | OpTypeInt, sc_t[3], 32, 0}; if (!put_n(&decl, x, 4)) FAIL("out of memory"); } u = sc_t[3]; }
            uint32_t len_c = nb++, arr = nb++, parr = nb++; inv[l] = nb++;
            uint32_t x[] = {4u << 16 | OpConstant, u, len_c, nvert, 4u << 16 | OpTypeArrayL, arr, t, len_c, 4u << 16 | OpTypePointer, parr, SCInput, arr, 4u << 16 | OpVariable, parr, inv[l], SCInput};
            if (!put_n(&decl, x, sizeof x / 4)) FAIL("out of memory");
            uint32_t y[4] = {4u << 16 | OpDecorate, inv[l], DecLocation, (uint32_t)l}; if (!put_n(&annot, y, 4)) FAIL("out of memory");
            *copied |= 1u << l;
        } else { nul[l] = nb++; uint32_t x[3] = {3u << 16 | OpConstantNullL, t, nul[l]}; if (!put_n(&decl, x, 3)) FAIL("out of memory"); *nulled |= 1u << l; }
    }
    #undef FIND
    uint32_t zero = 0;   // vertex 0 when no gl_in read names the vertex: a uint constant
    { uint32_t u = sc_t[3]; if (!u) for (uint32_t t = 1; t < G.bound && !u; t++) if (G.op[t] == OpTypeInt && G.a1[t] == 32 && G.a2[t] == 0) u = t;
      if (!u) { u = sc_t[3] = nb++; uint32_t x[4] = {4u << 16 | OpTypeInt, u, 32, 0}; if (!put_n(&decl, x, 4)) FAIL("out of memory"); }
      zero = nb++; uint32_t x[4] = {4u << 16 | OpConstant, u, zero, 0}; if (!put_n(&decl, x, 4)) FAIL("out of memory"); }
    // Copy: annotations before the first one, declarations before the first function, the entry point's interface grown, the copies before each vertex emitted
    if (!put_n(&o, gw, 5)) FAIL("out of memory");
    uint32_t vtx = zero;
    for (size_t i = 5; i < gn;) {
        uint32_t op = gw[i] & 0xffff, len = gw[i] >> 16; const uint32_t *in = gw + i;
        if (i == first_annot && !put_n(&o, annot.w, annot.n)) FAIL("out of memory");
        if (i == first_fn && !put_n(&o, decl.w, decl.n)) FAIL("out of memory");
        if (i == ep_at) {
            size_t at = o.n; if (!put_n(&o, in, len)) FAIL("out of memory");
            for (int l = 0; l < 32; l++) { if (outv[l] && !put(&o, outv[l])) FAIL("out of memory"); if (inv[l] && !put(&o, inv[l])) FAIL("out of memory"); }
            o.w[at] = (uint32_t)(o.n - at) << 16 | OpEntryPoint; i += len; continue;
        }
        if (op == OpFunction) vtx = zero;
        if ((op == OpAccessChain || op == OpInBoundsAccessChain) && len >= 5 && gw[i + 3] == glin && gw[i + 4] < G.bound && isconst[gw[i + 4]]) vtx = gw[i + 4];
        if (op == OpEmitVertexL || op == OpEmitStreamVertexL)
            for (int l = 0; l < 32; l++) {
                if (!outv[l]) continue;
                uint32_t val = nul[l];
                if (inv[l]) { uint32_t p = nb++; val = nb++; uint32_t x[] = {5u << 16 | OpAccessChain, pin[l], p, inv[l], vtx, 4u << 16 | OpLoad, ty[l], val, p}; if (!put_n(&o, x, 9)) FAIL("out of memory"); }
                uint32_t s[3] = {3u << 16 | OpStore, outv[l], val}; if (!put_n(&o, s, 3)) FAIL("out of memory");
            }
        if (!put_n(&o, in, len)) FAIL("out of memory");
        i += len;
    }
    o.w[3] = nb;
    smod_close(&G); smod_close(&Vm); smod_close(&F); free(decl.w); free(annot.w); free(isconst);
    *out_nw = o.n; return o.w;
none:
fail:
    smod_close(&G); smod_close(&Vm); smod_close(&F); free(decl.w); free(annot.w); free(isconst); free(o.w);
    *copied = *nulled = 0;
    return NULL;
#undef FAIL
}

// vka_spv_gs_fill: a geometry shader that may end without emitting anything is made to emit one degenerate primitive instead (its vertices all at (0, 0, 0, -1), outside
// the clip volume), so every input primitive has the same output count. Adreno renders in tiles: a binning pass runs the vertex and geometry stages to sort the primitives
// into screen tiles, and the rendering pass runs them again. A geometry shader that decides by a float test whether to emit (Donkey Kong Bananza's terrain culling
// shader 5d537f7630ec3671 emits only front-facing, on-screen triangles that cover a pixel) can decide differently in the two passes for a triangle on the edge; with the
// camera inside the ground there are many, and Qualcomm's driver then draws stray triangles and stops the GPU for good (kgsl "possible gpu syncpoint deadlock", a fence never
// reached). The same shader emitting every triangle, or deciding by an exact test, does not; with a degenerate primitive in place of none it does not either (2026-11-08,
// Odin 2 Portal, Adreno 740). Taken: one Geometry entry point, a strip or point output whose OutputVertices holds one primitive, every OpEmitVertex / OpEndPrimitive in the
// entry function (no streams), gl_Position as member 0 of an Output block or a BuiltIn Position Output variable, a vec4 of 32-bit floats. A Private flag cleared at the
// start of the entry function and set after each OpEmitVertex; before each OpReturn of the entry function, when it is still clear, the degenerate primitive is emitted
// (the other outputs as they are: the primitive covers nothing). NULL with err empty: nothing to do (not such a shader); with err: not rewritten
uint32_t *vka_spv_gs_fill(const uint32_t *w, size_t nw, size_t *out_nw, char *err, size_t errn) {
#define FAIL(...) do { snprintf(err, errn, __VA_ARGS__); goto fail; } while (0)
    enum { ModeOutputVertices = 26, ModeOutputPoints = 27, ModeOutputLineStrip = 28, ModeOutputTriangleStrip = 29, ExecGeometry = 3,
           OpEndPrimitiveF = 219, OpEndStreamPrimitiveF = 221, OpLineF = 8, OpNoLineF = 317 };
    spvmod_t G; vec_t o = {0}, decl = {0}; uint8_t *posblk = NULL;
    err[0] = 0;
    if (!smod_open(&G, w, nw)) FAIL("not SPIR-V");
    uint32_t ep = 0, ep_at = 0, neps = 0, nv = 0, maxv = 0, first_fn = 0, t_bool = 0, posvar_direct = 0;
    if (!(posblk = calloc(G.bound, 1))) FAIL("out of memory");   // 1: a struct whose member 0 is BuiltIn Position; 2: a variable decorated BuiltIn Position
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (op == OpFunction) { first_fn = (uint32_t)i; break; }
        if (op == OpEntryPoint && len >= 3) { neps++; if (w[i + 1] == ExecGeometry) { ep = w[i + 2]; ep_at = (uint32_t)i; } }
        if (op == OpExecutionMode && len >= 3 && w[i + 1] == ep) {
            uint32_t m = w[i + 2];
            if (m == ModeOutputVertices && len >= 4) maxv = w[i + 3];
            else if (m == ModeOutputPoints) nv = 1; else if (m == ModeOutputLineStrip) nv = 2; else if (m == ModeOutputTriangleStrip) nv = 3;
        }
        if (op == OpMemberDecorateL && len >= 5 && w[i + 2] == 0 && w[i + 3] == DecBuiltIn && w[i + 4] == BIPositionL && w[i + 1] < G.bound) posblk[w[i + 1]] = 1;
        if (op == OpDecorate && len >= 4 && w[i + 2] == DecBuiltIn && w[i + 3] == BIPositionL && w[i + 1] < G.bound) posblk[w[i + 1]] = 2;
        if (op == OpTypeBool && len >= 2) t_bool = w[i + 1];
        i += len;
    }
    if (!ep || neps != 1 || !nv || maxv < nv || !first_fn) goto none;
    // The emits: all in the entry function, none to a stream
    uint32_t fn = 0, nemit = 0;
    for (size_t i = first_fn; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) FAIL("bad instruction length");
        if (op == OpFunction && len >= 3) fn = w[i + 2];
        if (op == OpEmitStreamVertexL || op == OpEndStreamPrimitiveF) goto none;
        if (op == OpEmitVertexL || op == OpEndPrimitiveF) { if (fn != ep) goto none; nemit += op == OpEmitVertexL; }
        i += len;
    }
    if (!nemit) goto none;
    // gl_Position: an Output variable of a block with member 0 Position (a chain to member 0), or one decorated Position itself
    uint32_t posvar = 0, v4 = 0;
    for (uint32_t v = 1; v < G.bound && !posvar; v++) {
        if (G.op[v] != OpVariable || G.a2[v] != SCOutput || G.a1[v] >= G.bound) continue;
        uint32_t t = G.a2[G.a1[v]];
        if (t < G.bound && G.op[t] == OpTypeStruct && posblk[t] == 1) { posvar = v; v4 = G.a1[t]; }
        else if (posblk[v] == 2) { posvar = v; posvar_direct = 1; v4 = t; }
    }
    if (!posvar || v4 >= G.bound || G.op[v4] != OpTypeVector || G.a2[v4] != 4) goto none;
    uint32_t t_f = G.a1[v4];
    if (t_f >= G.bound || G.op[t_f] != OpTypeFloat || G.a1[t_f] != 32) goto none;
    // Declarations (types reused when the module has them: a second scalar, vector or pointer type of the same kind is invalid), before the first function
    uint32_t nb = G.bound;
    #define FIND(cond) ({ uint32_t _r = 0; for (uint32_t _t = 1; _t < G.bound && !_r; _t++) if (cond) _r = _t; _r; })
    uint32_t t_u = FIND(G.op[_t] == OpTypeInt && G.a1[_t] == 32 && G.a2[_t] == 0);
    if (!t_u) { t_u = nb++; uint32_t x[4] = {4u << 16 | OpTypeInt, t_u, 32, 0}; if (!put_n(&decl, x, 4)) FAIL("out of memory"); }
    if (!t_bool) { t_bool = nb++; uint32_t x[2] = {2u << 16 | OpTypeBool, t_bool}; if (!put_n(&decl, x, 2)) FAIL("out of memory"); }
    uint32_t p_priv = FIND(G.op[_t] == OpTypePointer && G.a1[_t] == SCPrivate && G.a2[_t] == t_u);
    if (!p_priv) { p_priv = nb++; uint32_t x[4] = {4u << 16 | OpTypePointer, p_priv, SCPrivate, t_u}; if (!put_n(&decl, x, 4)) FAIL("out of memory"); }
    uint32_t p_out = 0;
    if (!posvar_direct) { p_out = FIND(G.op[_t] == OpTypePointer && G.a1[_t] == SCOutput && G.a2[_t] == v4);
                          if (!p_out) { p_out = nb++; uint32_t x[4] = {4u << 16 | OpTypePointer, p_out, SCOutput, v4}; if (!put_n(&decl, x, 4)) FAIL("out of memory"); } }
    #undef FIND
    uint32_t u0 = nb++, u1 = nb++, f0 = nb++, fm1 = nb++, dead = nb++, flag = nb++;
    { uint32_t x[] = {4u << 16 | OpConstant, t_u, u0, 0, 4u << 16 | OpConstant, t_u, u1, 1, 4u << 16 | OpConstant, t_f, f0, 0, 4u << 16 | OpConstant, t_f, fm1, 0xbf800000u,
                      7u << 16 | OpConstantComposite, v4, dead, f0, f0, f0, fm1, 4u << 16 | OpVariable, p_priv, flag, SCPrivate};
      if (!put_n(&decl, x, sizeof x / 4)) FAIL("out of memory"); }
    // Copy: the flag in the entry point's interface from SPIR-V 1.4 (every global there), the declarations before the first function, the entry function rewritten
    if (!put_n(&o, w, 5)) FAIL("out of memory");
    int in_ep = 0, cleared = 0, nret = 0;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16; const uint32_t *in = w + i;
        if (i == first_fn && !put_n(&o, decl.w, decl.n)) FAIL("out of memory");
        if (i == ep_at && w[1] >= 0x10400) {
            size_t at = o.n; if (!put_n(&o, in, len) || !put(&o, flag)) FAIL("out of memory");
            o.w[at] = (uint32_t)(o.n - at) << 16 | OpEntryPoint; i += len; continue;
        }
        if (op == OpFunction && len >= 3) { in_ep = w[i + 2] == ep; cleared = 0; }
        if (in_ep && !cleared && op != OpFunction && op != OpFunctionParameter && op != OpLabel && op != OpVariable && op != OpLineF && op != OpNoLineF) {
            uint32_t x[3] = {3u << 16 | OpStore, flag, u0}; if (!put_n(&o, x, 3)) FAIL("out of memory"); cleared = 1;
        }
        if (in_ep && op == OpReturn) {
            uint32_t ld = nb++, z = nb++, fill = nb++, merge = nb++;
            uint32_t x[] = {4u << 16 | OpLoad, t_u, ld, flag, 5u << 16 | OpIEqual, t_bool, z, ld, u0, 3u << 16 | OpSelectionMerge, merge, 0,
                            4u << 16 | OpBranchConditional, z, fill, merge, 2u << 16 | OpLabel, fill};
            if (!put_n(&o, x, sizeof x / 4)) FAIL("out of memory");
            for (uint32_t k = 0; k < nv; k++) {
                uint32_t dst = posvar;
                if (!posvar_direct) { dst = nb++; uint32_t c[5] = {5u << 16 | OpAccessChain, p_out, dst, posvar, u0}; if (!put_n(&o, c, 5)) FAIL("out of memory"); }
                uint32_t st[4] = {3u << 16 | OpStore, dst, dead, 1u << 16 | OpEmitVertexL}; if (!put_n(&o, st, 4)) FAIL("out of memory");
            }
            uint32_t y[] = {1u << 16 | OpEndPrimitiveF, 2u << 16 | OpBranch, merge, 2u << 16 | OpLabel, merge};
            if (!put_n(&o, y, sizeof y / 4)) FAIL("out of memory");
            nret++;
        }
        if (!put_n(&o, in, len)) FAIL("out of memory");
        if (in_ep && op == OpEmitVertexL) { uint32_t x[3] = {3u << 16 | OpStore, flag, u1}; if (!put_n(&o, x, 3)) FAIL("out of memory"); }
        i += len;
    }
    if (!nret) FAIL("no OpReturn in the entry function");
    o.w[3] = nb;
    smod_close(&G); free(decl.w); free(posblk);
    *out_nw = o.n; return o.w;
none:
fail:
    smod_close(&G); free(decl.w); free(posblk); free(o.w);
    return NULL;
#undef FAIL
}

// A pixel shader's colour outputs by location: the components it can write (bit c of comp[loc], loc < 8), for the colour write mask (vka_draw.c). A whole-variable store
// writes all of the variable's components, a chain with a constant index its component, any other use of the variable (a chain with a variable index, a copy, a call) all
// of them; a component the variable does not have (a vec3 output at an RGBA target) is never written. 0 = done; -1 when the module is not read (outputs split by Component
// decorations, not SPIR-V): the caller then masks nothing more than before
int vka_spv_fout_comps(const uint32_t *w, size_t nw, uint8_t comp[8]) {
    enum { DecComponent = 2 };
    memset(comp, 0, 8);
    if (nw < 5 || w[0] != 0x07230203) return -1;
    uint32_t bound = w[3];
    uint32_t *loc = calloc(bound, 4), *ty = calloc(bound, 4), *ptee = calloc(bound, 4), *cval = calloc(bound, 4); uint8_t *isc = calloc(bound, 1), *var = calloc(bound, 1);
    int rc = -1;
    if (!loc || !ty || !ptee || !cval || !isc || !var) goto out;
    for (uint32_t i = 0; i < bound; i++) loc[i] = ~0u;
    uint32_t t_f32 = 0, ncomp_of[8] = {0}, var_of[8] = {0};
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) goto out;
        if (op == OpDecorate && len >= 4 && w[i + 1] < bound) { if (w[i + 2] == DecLocation) loc[w[i + 1]] = w[i + 3]; else if (w[i + 2] == DecComponent) goto out; }
        else if (op == OpTypeFloat && len >= 3 && w[i + 2] == 32 && w[i + 1] < bound) { t_f32 = w[i + 1]; ty[t_f32] = 1; }
        else if (op == OpTypeInt && len >= 4 && w[i + 2] == 32 && w[i + 1] < bound) ty[w[i + 1]] = 1;   // (an integer output: its components count the same)
        else if (op == OpTypeVector && len >= 4 && w[i + 2] < bound && ty[w[i + 2]] && w[i + 1] < bound) ty[w[i + 1]] = w[i + 3];
        else if (op == OpTypePointer && len >= 4 && w[i + 2] == SCOutput && w[i + 1] < bound) ptee[w[i + 1]] = w[i + 3];
        else if (op == OpConstant && len >= 4 && w[i + 2] < bound) { isc[w[i + 2]] = 1; cval[w[i + 2]] = w[i + 3]; }
        else if (op == OpVariable && len >= 4 && w[i + 3] == SCOutput && w[i + 1] < bound && w[i + 2] < bound) {
            uint32_t id = w[i + 2], l = loc[id], pt = ptee[w[i + 1]], n = pt < bound ? ty[pt] : 0;
            if (l < 8 && n >= 1 && n <= 4) { var[id] = 1; var_of[l] = id; ncomp_of[l] = n; if (len > 4) comp[l] = (uint8_t)((1u << n) - 1); }   // (an initializer writes them all)
        }
        i += len;
    }
    (void)t_f32;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (op != OpVariable && op != OpDecorate && op != OpName && op != OpEntryPoint && op != OpLoad && op != OpConstant && op > 17) {   // (not the literals of debug, mode and constant instructions)
            int chain = (op == OpAccessChain || op == OpInBoundsAccessChain) && len >= 5;
            for (uint32_t k = 1; k < len; k++) {
                uint32_t id = w[i + k]; if (id >= bound || !var[id]) continue;
                uint32_t l = loc[id], all = (1u << ncomp_of[l]) - 1;
                if (chain && k == 3) { uint32_t x = w[i + 4]; comp[l] |= (uint8_t)(x < bound && isc[x] && cval[x] < ncomp_of[l] ? 1u << cval[x] : all); }
                else comp[l] |= (uint8_t)all;
            }
        }
        i += len;
    }
    (void)var_of;
    rc = 0;
out:
    free(loc); free(ty); free(ptee); free(cval); free(isc); free(var);
    return rc;
}

// vka_spv_pool_fb: texture-use feedback for the texture pool. A shader whose texture handle the translator could not trace to a slot reads the NVN texture pool, the
// update-after-bind sampled-image array at set 1 binding 0 (dmsh_abi_vk.h DMSH_VK_POOL_TEX_BINDING), at the handle's texture ID: agl / gsys lit materials read their
// lightmaps that way, from a handle in a material record in a storage buffer. The host cannot see those IDs (no draw binds them), so it could only make an image for every
// registered texture (DM_VK_EAGER_TEX=1: Ocarina of Time's 6,000 images, issue #97) or for none (the lightmaps read 0: black walls). With this rewrite the GPU says which:
// before each access chain into the pool it loads word id >> 5 of a storage buffer (set `fb_set` binding `fb_binding`, a Block of uint words) and, when bit id & 31 is
// clear, sets it with an atomic OR; vka_tex.c reads the bits back after each submission and makes the images of the IDs read. The same index read again in the same block
// gets no second test. In a loop header block (whose first instructions must stay the header's) the atomic OR is done without the test. The idea and the bitmap's layout
// follow Anka Native's texture-use feedback (MIT, copyright 2026 seedds and 2026 EddizEge: vk_android_spv.py tex_feedback), which rewrites the library's modules at build time; here
// the replay rewrites them at pipeline time, so no library changes. A pixel shader with a store loses its early depth test (its stores must not happen for fragments the
// test would kill): VKA_PFB_EARLY adds EarlyFragmentTests where that gives the same result, which the module decides here (no discard, demote or terminate, no depth, sample
// mask or stencil export, no other memory write; or one discard, the alpha test's under the alpha_spec constant, which the pipeline turns off) except for alpha to coverage
// and the alpha test, which the pipeline decides (vka_tex.c vka_tex_pfb_module gives a pipeline that needs late tests the module without the mode)
enum { PF_BitwiseAnd = 199, PF_ShiftRightLogical = 194, PF_ShiftLeftLogical = 196, PF_AtomicOr = 241, PF_Demote = 5380, PF_EarlyFragmentTests = 9, PF_DepthReplacing = 12,
       PF_BISampleMask = 20, PF_BIFragDepth = 22, PF_BIStencilRef = 5014, PF_Fragment = 4, PF_GLCompute = 5 };
// Word k of an instruction of opcode op (length len) is a literal, not an id, in the instructions a function body has that carry literals among ids (others: none)
static int pf_lit(uint32_t op, uint32_t k) {
    switch (op) {
    case OpExtInst: return k == 4;
    case OpLoad: return k >= 4;
    case OpStore: return k >= 3;
    case 79: return k >= 5;                         // OpVectorShuffle: its components
    case 81: return k >= 4;                         // OpCompositeExtract: its indices
    case 82: return k >= 5;                         // OpCompositeInsert
    case OpSelectionMerge: return k == 2;
    case OpLoopMerge: return k >= 3;
    case OpBranchConditional: return k >= 4;        // branch weights
    case OpSwitch: return k >= 3 && !((k - 3) & 1);
    case 87: case 88: case 91: case 92: case 95: case 98: return k == 5;   // image operands' mask (the operands after it are ids)
    case 89: case 90: case 93: case 94: case 96: case 97: return k == 6;
    default: return 0;
    }
}
static int pf_mem_write(uint32_t op) { return op == OpStore || op == OpCopyMemory || op == OpCopyMemorySized || (op >= 228 && op <= 242) || op == 5614 || op == 5615 || op == 6035; }
static int pf_pass(const uint32_t *w, size_t nw, uint32_t set, uint32_t tex_binding, uint32_t fb_set, uint32_t fb_binding, unsigned flags, uint32_t alpha_spec, const uint32_t *last, uint32_t *rec, vec_t *o,
                   int *sites, int *early, char *err, size_t errn) {
#define FAIL(...) do { snprintf(err, errn, __VA_ARGS__); goto fail; } while (0)
    uint32_t bound = w[3], nb = bound;
    uint32_t *psc = calloc(bound, 4), *rt = calloc(bound, 4), *dset = malloc(bound * 4), *dbind = malloc(bound * 4), *ity = calloc(bound, 4), *bi = calloc(bound, 4), *vsc = calloc(bound, 4);
    uint8_t *pool = calloc(bound, 1);
    if (!psc || !rt || !dset || !dbind || !ity || !bi || !vsc || !pool) FAIL("out of memory");
    memset(dset, 0xff, bound * 4); memset(dbind, 0xff, bound * 4);
    uint32_t t_u32 = 0, t_bool = 0, p_uni_u32 = 0, model = UINT32_MAX;
    const uint32_t scb = w[1] >= 0x10300 ? SCStorageBuffer : SCUniform, blk = w[1] >= 0x10300 ? 2u : DecBufferBlock;   // (1.3 on: StorageBuffer and Block; before: Uniform and BufferBlock)
    int vtx = 0, kill = 0, mem_writes = 0, has_early = 0, depth_mode = 0, nsites = 0, aspec = 0;
    size_t first_fn = nw, first_annot = nw, last_ep = nw;
    for (size_t i = 5; i < nw;) {   // what the rewrite needs: types, the pool's variables, the sites, and whether a pixel shader's tests can run early
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) FAIL("bad instruction at word %zu", i);
        if (op == OpEntryPoint && len >= 3) { last_ep = i; if (model == UINT32_MAX) model = w[i + 1]; else if (model != w[i + 1]) FAIL("entry points of two execution models"); if (w[i + 1] >= 1 && w[i + 1] <= 3) vtx = 1; if (w[i + 1] == 0) vtx = 1; }
        else if (op == OpExecutionMode && len >= 3) { if (w[i + 2] == PF_EarlyFragmentTests) has_early = 1; if (w[i + 2] == PF_DepthReplacing || (w[i + 2] >= 14 && w[i + 2] <= 16)) depth_mode = 1; }
        else if (op == OpDecorate && len >= 4 && w[i + 1] < bound) {
            if (w[i + 2] == DecDescriptorSet) dset[w[i + 1]] = w[i + 3];
            else if (w[i + 2] == DecBinding) dbind[w[i + 1]] = w[i + 3];
            else if (w[i + 2] == DecBuiltIn) bi[w[i + 1]] = w[i + 3] + 1;
            else if (w[i + 2] == DecSpecId && w[i + 3] == alpha_spec) aspec = 1;
        }
        else if (op == OpTypeInt && len >= 4 && w[i + 1] < bound) { ity[w[i + 1]] = w[i + 2] | (w[i + 3] ? 0x100u : 0); if (w[i + 2] == 32 && !w[i + 3] && !t_u32) t_u32 = w[i + 1]; }
        else if (op == OpTypeBool && len >= 2 && !t_bool) t_bool = w[i + 1];
        else if ((op == OpTypePointer || op == OpTypeForwardPointer) && len >= 3 && w[i + 1] < bound) {
            psc[w[i + 1]] = w[i + 2] + 1;
            if (op == OpTypePointer && len >= 4 && w[i + 2] == scb && w[i + 3] && w[i + 3] == t_u32 && !p_uni_u32) p_uni_u32 = w[i + 1];
        }
        else if (op == OpVariable && len >= 4 && w[i + 2] < bound) { rt[w[i + 2]] = w[i + 1]; vsc[w[i + 2]] = w[i + 3] + 1; if (dset[w[i + 2]] == set && dbind[w[i + 2]] == tex_binding) pool[w[i + 2]] = 1; }
        else if ((op == OpConstant || op == OpSpecConstant || op == OpConstantNull || op == OpUndef) && len >= 3 && w[i + 2] < bound) rt[w[i + 2]] = w[i + 1];
        if (is_annot(op) && first_annot == nw) first_annot = i;
        if (op == OpFunction && first_fn == nw) first_fn = i;
        if (first_fn < nw) {   // a function's body
            if (op == OpKill || op == OpTerminateInvocation || op == PF_Demote) kill++;
            if (op == OpImageWrite) mem_writes = 1;
            else if (pf_mem_write(op) && len >= 2) { uint32_t p = op == OpStore || op == OpCopyMemory || op == OpCopyMemorySized || op == 228 ? w[i + 1] : len >= 4 ? w[i + 3] : 0;
                uint32_t sc = p < bound && rt[p] < bound && psc[rt[p]] ? psc[rt[p]] - 1 : SCUniform;   // (a pointer of unknown class: counted as memory)
                if (sc_mem(sc)) mem_writes = 1; }
            if (!no_result(op) && op != OpLabel && op != OpFunction && len >= 3 && w[i + 2] < bound) rt[w[i + 2]] = w[i + 1];
            else if (op == OpFunction && len >= 3 && w[i + 2] < bound) rt[w[i + 2]] = w[i + 1];
            int site = (op == OpAccessChain || op == OpInBoundsAccessChain) && len >= 4 && w[i + 3] < bound && pool[w[i + 3]];
            if (site) {
                if (len != 5) FAIL("a texture pool access chain with %u indices", len - 4);
                uint32_t x = w[i + 4], t = x < bound ? rt[x] : 0;
                if (!t || t >= bound || (ity[t] & 0xff) != 32) FAIL("a texture pool index that is not a 32-bit integer");
                nsites++;
            }
            for (uint32_t k = 1; k < len; k++) if (w[i + k] < bound && pool[w[i + k]] && !(site && k == 3) && !pf_lit(op, k)) FAIL("the texture pool used by opcode %u, not a one-index access chain", op);
        }
        i += len;
    }
    if (!nsites) { free(psc); free(rt); free(dset); free(dbind); free(ity); free(bi); free(vsc); free(pool); return 0; }
    if (model == UINT32_MAX || first_fn == nw) FAIL("no entry point or function");
    if (vtx && !(flags & VKA_PFB_VTX_STORES)) FAIL("a vertex-pipeline stage on a device without vertexPipelineStoresAndAtomics");
    int exports = depth_mode;
    for (uint32_t id = 1; id < bound; id++) if (bi[id] && vsc[id] == SCOutput + 1 && (bi[id] - 1 == PF_BIFragDepth || bi[id] - 1 == PF_BISampleMask || bi[id] - 1 == PF_BIStencilRef)) exports = 1;
    // Early tests give the result late ones do: kind 1 always, kind 2 when the alpha test is off (its one discard, under the alpha_spec constant, the only one), 0 never
    int kind = model != PF_Fragment || has_early || exports || mem_writes ? 0 : !kill ? 1 : kill == 1 && aspec ? 2 : 0;
    int add_early = (flags & VKA_PFB_EARLY) && kind;
    if (first_annot > first_fn) first_annot = first_fn;
    // New ids, in the same order in both passes: missing types, the buffer's types and variable, the constants; then each site's
    uint32_t mk_u32 = t_u32 ? 0 : nb++, mk_bool = t_bool ? 0 : nb++; if (!t_u32) t_u32 = mk_u32; if (!t_bool) t_bool = mk_bool;
    uint32_t mk_pu = p_uni_u32 && !mk_u32 ? 0 : nb++; if (mk_pu) p_uni_u32 = mk_pu;
    uint32_t rta = nb++, st = nb++, pst = nb++, fbv = nb++, c0 = nb++, c1 = nb++, c5 = nb++, c31 = nb++, cmask = nb++;
    if (!put_n(o, w, 5)) FAIL("out of memory");
    uint32_t cur = 0, cur_orig = 0, done[16]; int ndone = 0, in_fn = 0;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16; const uint32_t *in = w + i;
        if (op == OpEntryPoint && w[1] >= 0x10400) {   // SPIR-V 1.4 on: every global variable the entry point uses is in its interface
            if (!put(o, (len + 1) << 16 | OpEntryPoint) || !put_n(o, in + 1, len - 1) || !put(o, fbv)) FAIL("out of memory");
            if (i == last_ep && add_early) { uint32_t x[] = {3u << 16 | OpExecutionMode, in[2], PF_EarlyFragmentTests}; if (!put_n(o, x, 3)) FAIL("out of memory"); }
            i += len; continue;
        }
        if (i == first_annot) {
            uint32_t x[] = {4u << 16 | OpDecorate, rta, DecArrayStride, 4, 3u << 16 | OpDecorate, st, blk, 5u << 16 | OpMemberDecorate, st, 0, DecOffset, 0,
                            4u << 16 | OpDecorate, fbv, DecDescriptorSet, fb_set, 4u << 16 | OpDecorate, fbv, DecBinding, fb_binding};
            if (!put_n(o, x, sizeof x / 4)) FAIL("out of memory");
        }
        if (i == first_fn) {
            if (mk_u32) { uint32_t x[] = {4u << 16 | OpTypeInt, mk_u32, 32, 0}; if (!put_n(o, x, 4)) FAIL("out of memory"); }
            if (mk_bool) { uint32_t x[] = {2u << 16 | OpTypeBool, mk_bool}; if (!put_n(o, x, 2)) FAIL("out of memory"); }
            if (mk_pu) { uint32_t x[] = {4u << 16 | OpTypePointer, mk_pu, scb, t_u32}; if (!put_n(o, x, 4)) FAIL("out of memory"); }
            uint32_t x[] = {3u << 16 | OpTypeRuntimeArray, rta, t_u32, 3u << 16 | OpTypeStruct, st, rta, 4u << 16 | OpTypePointer, pst, scb, st,
                            4u << 16 | OpVariable, pst, fbv, scb, 4u << 16 | OpConstant, t_u32, c0, 0, 4u << 16 | OpConstant, t_u32, c1, 1,
                            4u << 16 | OpConstant, t_u32, c5, 5, 4u << 16 | OpConstant, t_u32, c31, 31, 4u << 16 | OpConstant, t_u32, cmask, 0xFFFFFu};
            if (!put_n(o, x, sizeof x / 4)) FAIL("out of memory");
        }
        if (op == OpFunction) in_fn = 1;
        else if (op == OpFunctionEnd) in_fn = 0;
        if (op == OpEntryPoint && i == last_ep && add_early) {   // (before 1.4: the mode after the last entry point)
            if (!put_n(o, in, len)) FAIL("out of memory");
            uint32_t x[] = {3u << 16 | OpExecutionMode, in[2], PF_EarlyFragmentTests}; if (!put_n(o, x, 3)) FAIL("out of memory");
            i += len; continue;
        }
        if (op == OpLabel) { cur = cur_orig = in[1]; ndone = 0; if (!put_n(o, in, len)) FAIL("out of memory"); i += len; continue; }
        if (op == OpPhi && last) {   // a parent block that was split ends in its last piece
            if (!put_n(o, in, 3)) FAIL("out of memory");
            for (uint32_t k = 3; k + 1 < len; k += 2) { uint32_t par = in[k + 1]; if (!put(o, in[k]) || !put(o, par < bound && last[par] ? last[par] : par)) FAIL("out of memory"); }
            i += len; continue;
        }
        if (in_fn && (op == OpAccessChain || op == OpInBoundsAccessChain) && len == 5 && in[3] < bound && pool[in[3]]) {
            uint32_t x = in[4]; int seen = 0;
            for (int k = 0; k < ndone; k++) if (done[k] == x) seen = 1;
            if (!seen) {
                if (ndone < 16) done[ndone++] = x;
                (*sites)++;
                int header = 0;
                for (size_t j = i; j < nw;) { uint32_t oj = w[j] & 0xffff; if (oj == OpLoopMerge) header = 1; if (is_term(oj)) break; j += w[j] >> 16; }
                uint32_t iu = x;
                if (rt[x] != t_u32) { iu = nb++; uint32_t y[] = {4u << 16 | OpBitcast, t_u32, iu, x}; if (!put_n(o, y, 4)) FAIL("out of memory"); }
                uint32_t m = nb++, wi = nb++, bt = nb++, bit = nb++, p = nb++;
                uint32_t y[] = {5u << 16 | PF_BitwiseAnd, t_u32, m, iu, cmask, 5u << 16 | PF_ShiftRightLogical, t_u32, wi, m, c5, 5u << 16 | PF_BitwiseAnd, t_u32, bt, m, c31,
                                5u << 16 | PF_ShiftLeftLogical, t_u32, bit, c1, bt, 6u << 16 | OpAccessChain, p_uni_u32, p, fbv, c0, wi};
                if (!put_n(o, y, sizeof y / 4)) FAIL("out of memory");
                if (header) { uint32_t r = nb++, z[] = {7u << 16 | PF_AtomicOr, t_u32, r, p, c1, c0, bit}; if (!put_n(o, z, 7)) FAIL("out of memory"); }   // (scope Device, semantics None)
                else {
                    uint32_t old = nb++, has = nb++, clr = nb++, a = nb++, l = nb++, r = nb++;
                    uint32_t z[] = {4u << 16 | OpLoad, t_u32, old, p, 5u << 16 | PF_BitwiseAnd, t_u32, has, old, bit, 5u << 16 | OpIEqual, t_bool, clr, has, c0,
                                    3u << 16 | OpSelectionMerge, l, 0, 4u << 16 | OpBranchConditional, clr, a, l, 2u << 16 | OpLabel, a,
                                    7u << 16 | PF_AtomicOr, t_u32, r, p, c1, c0, bit, 2u << 16 | OpBranch, l, 2u << 16 | OpLabel, l};
                    if (!put_n(o, z, sizeof z / 4)) FAIL("out of memory");
                    cur = l; if (rec && cur_orig < bound) rec[cur_orig] = l;
                }
            }
        }
        if (!put_n(o, in, len)) FAIL("out of memory");
        i += len;
    }
    (void)cur;
    o->w[3] = nb;
    if (early) *early = add_early ? kind : 0;
    free(psc); free(rt); free(dset); free(dbind); free(ity); free(bi); free(vsc); free(pool);
    return 1;
fail:
    free(psc); free(rt); free(dset); free(dbind); free(ity); free(bi); free(vsc); free(pool);
    return -1;
#undef FAIL
}
uint32_t *vka_spv_pool_fb(const uint32_t *w, size_t nw, uint32_t set, uint32_t tex_binding, uint32_t fb_set, uint32_t fb_binding, unsigned flags, uint32_t alpha_spec, size_t *out_nw, int *sites, int *early, char *err, size_t errn) {
    int s0 = 0, e0 = 0; if (!sites) sites = &s0; if (!early) early = &e0;
    *sites = 0; *early = 0; if (errn) err[0] = 0;
    if (nw < 5 || w[0] != 0x07230203) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    uint32_t *rec = calloc(w[3], 4); vec_t o = {0};
    if (!rec) { snprintf(err, errn, "out of memory"); return NULL; }
    int r = pf_pass(w, nw, set, tex_binding, fb_set, fb_binding, flags, alpha_spec, NULL, rec, &o, sites, early, err, errn);
    if (r <= 0) { free(rec); free(o.w); *sites = 0; return NULL; }   // (0: no pool read, err empty)
    free(o.w); o = (vec_t){0}; *sites = 0;
    r = pf_pass(w, nw, set, tex_binding, fb_set, fb_binding, flags, alpha_spec, rec, NULL, &o, sites, early, err, errn);
    free(rec);
    if (r <= 0) { free(o.w); *sites = 0; return NULL; }
    *out_nw = o.n;
    return o.w;
}

// vka_spv_input_remap: a pixel shader drawn behind another stage than the one it was made for. A depth-only prepass whose own mesh modules Qualcomm's driver draws wrong
// is drawn with its colour pass's mesh module instead (vka_draw.c mesh_cut, profile mesh_prepass_cut): that module writes the values the prepass's pixel shader reads at
// other locations, and some not at all. So each user Input variable at location L (L < 16) moves to location (map >> 4L) & 0xf, or, where that nibble is 0xf, becomes a
// Private vec4 holding (0, 0, 0, 1): what Maxwell reads for a generic attribute no earlier stage writes, and what a vertex shader's padded outputs give (vk_android_spv.py
// init_outputs). Its decorations go, and before SPIR-V 1.4 it leaves the entry point's interface; access chains into it are retyped as Private pointers
uint32_t *vka_spv_input_remap(const uint32_t *w, size_t nw, uint64_t map, size_t *out_nw, uint32_t *moved, uint32_t *consts, char *err, size_t errn) {
    *moved = *consts = 0; if (errn) err[0] = 0;
    if (nw < 5 || w[0] != 0x07230203) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    uint32_t bound = w[3], ver = w[1];
    uint32_t *loc = calloc(bound, 4), *ptr_sc = calloc(bound, 4), *ptr_to = calloc(bound, 4), *var_ty = calloc(bound, 4);
    uint8_t *kind = calloc(bound, 1);   // 1 an Input variable with a location, 2 a built-in, 4 a constant input (or a pointer into one), 8 a moved input
    vec_t o = {0}; char *e = err;
    if (!loc || !ptr_sc || !ptr_to || !var_ty || !kind) { snprintf(e, errn, "out of memory"); goto fail; }
    for (uint32_t i = 0; i < bound; i++) loc[i] = ~0u;
    uint32_t t_f32 = 0, t_v4f = 0;
    for (size_t i = 5; i < nw;) {   // pass 1: types, Input variables, their locations
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) { snprintf(e, errn, "bad instruction at word %zu", i); goto fail; }
        if (op == OpDecorate && len >= 4 && w[i + 1] < bound) { if (w[i + 2] == DecLocation) loc[w[i + 1]] = w[i + 3]; else if (w[i + 2] == 11) kind[w[i + 1]] |= 2; }
        else if (op == OpTypeFloat && len >= 3 && w[i + 2] == 32 && !t_f32) t_f32 = w[i + 1];
        else if (op == OpTypeVector && len >= 4 && w[i + 2] == t_f32 && t_f32 && w[i + 3] == 4 && !t_v4f) t_v4f = w[i + 1];
        else if (op == OpTypePointer && len >= 4 && w[i + 1] < bound) { ptr_sc[w[i + 1]] = w[i + 2]; ptr_to[w[i + 1]] = w[i + 3]; }
        else if (op == OpVariable && len >= 4 && w[i + 2] < bound && w[i + 3] == SCInput) var_ty[w[i + 2]] = w[i + 1];
        i += len;
    }
    uint16_t taken = 0;
    for (uint32_t v = 0; v < bound; v++) {
        if (!var_ty[v] || (kind[v] & 2)) continue;
        if (loc[v] >= 16) { snprintf(e, errn, "input %u at location %u (%s)", v, loc[v], loc[v] == ~0u ? "none" : "past 15"); goto fail; }
        uint32_t to = (uint32_t)(map >> (4 * loc[v])) & 0xf;
        if (to == 0xf) {
            if (ptr_to[var_ty[v]] != t_v4f || !t_v4f) { snprintf(e, errn, "input at location %u is not a float vec4", loc[v]); goto fail; }
            kind[v] |= 4; (*consts) |= 1u << loc[v];
        } else {
            if (taken >> to & 1) { snprintf(e, errn, "two inputs moved to location %u", to); goto fail; }
            taken |= (uint16_t)(1u << to);
            if (to != loc[v]) { kind[v] |= 8; (*moved) |= 1u << loc[v]; loc[v] = to; }
        }
    }
    if (!*consts && !*moved) { e[0] = 0; goto fail; }
    // Pass 2: pointers derived from a constant input (access chains into it), and refusals: a pointer to it stored, copied, passed or selected
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if ((op == OpAccessChain || op == OpInBoundsAccessChain) && len >= 4 && w[i + 3] < bound && (kind[w[i + 3]] & 4)) {
            if (ptr_sc[w[i + 1]] != SCInput) { snprintf(e, errn, "access chain %u into a constant input with a pointer of another storage class", w[i + 2]); goto fail; }
            kind[w[i + 2]] |= 4;
            continue;
        }
        uint32_t from = op == 62 /*OpStore*/ || op == 63 /*OpCopyMemory*/ ? 1 : op == 57 /*OpFunctionCall*/ ? 4 : op == 83 /*OpCopyObject*/ || op == 67 /*OpPtrAccessChain*/ ? 3
                      : op == 245 /*OpPhi*/ || op == 169 /*OpSelect*/ ? 3 : 0;
        for (uint32_t k = from; from && k < len; k++) if (w[i + k] < bound && (kind[w[i + k]] & 4)) { snprintf(e, errn, "a constant input's pointer used by opcode %u", op); goto fail; }
    }
    // New ids: a Private pointer per pointee a constant input or a chain into one has, the constants 0.0, 1.0 and (0, 0, 0, 1)
    uint32_t nb = bound, priv_of[8][2], npriv = 0;   // [pointee, Private pointer]
    for (uint32_t v = 0; v < bound; v++) {
        if (!(kind[v] & 4)) continue;
        if (!var_ty[v] || (kind[v] & 2)) continue;
        uint32_t pt = ptr_to[var_ty[v]]; int f = 0; for (uint32_t k = 0; k < npriv; k++) f |= priv_of[k][0] == pt;
        if (!f) { if (npriv == 8) { snprintf(e, errn, "too many pointee types"); goto fail; } priv_of[npriv][0] = pt; priv_of[npriv++][1] = nb++; }
    }
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff;
        if ((op == OpAccessChain || op == OpInBoundsAccessChain) && w[i + 2] < bound && (kind[w[i + 2]] & 4)) {
            uint32_t pt = ptr_to[w[i + 1]]; int f = 0;
            for (uint32_t k = 0; k < npriv; k++) f |= priv_of[k][0] == pt;
            if (!f) { if (npriv == 8) { snprintf(e, errn, "too many pointee types"); goto fail; } priv_of[npriv][0] = pt; priv_of[npriv++][1] = nb++; }
        }
    }
    uint32_t c0 = 0, c1 = 0, cc = 0;
    if (*consts) { c0 = nb++; c1 = nb++; cc = nb++; }
    // Pass 3: the module
    put_n(&o, w, 5); o.w[3] = nb;
    int decl_done = 0;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (op == OpEntryPoint && ver < 0x00010400) {
            size_t at = o.n; if (!put(&o, 0)) goto oom;
            uint32_t k = 3; while (k < len && (w[i + k] & 0xff000000u) && (w[i + k] & 0xff) && (w[i + k] >> 8 & 0xff) && (w[i + k] >> 16 & 0xff)) k++;   // the name's words (a word with a zero byte ends it)
            k++; if (k > len) k = len;
            for (uint32_t j = 1; j < k; j++) if (!put(&o, w[i + j])) goto oom;
            for (uint32_t j = k; j < len; j++) if (!(w[i + j] < bound && (kind[w[i + j]] & 4) && var_ty[w[i + j]])) { if (!put(&o, w[i + j])) goto oom; }
            o.w[at] = (uint32_t)(o.n - at) << 16 | OpEntryPoint;
        } else if ((op == OpDecorate || op == OpDecorateId || op == OpDecorateString) && len >= 3 && w[i + 1] < bound && (kind[w[i + 1]] & 4) && var_ty[w[i + 1]]) {
            /* dropped: a Private variable takes no interface decoration */
        } else if (op == OpDecorate && len >= 4 && w[i + 2] == DecLocation && w[i + 1] < bound && (kind[w[i + 1]] & 8)) {
            if (!put_n(&o, w + i, 3) || !put(&o, loc[w[i + 1]])) goto oom;
        } else if (op == OpVariable && len >= 4 && w[i + 2] < bound && (kind[w[i + 2]] & 4) && var_ty[w[i + 2]]) {
            if (!decl_done) {   // the new types and constants, before the first constant input (its pointee types are declared before it)
                for (uint32_t k = 0; k < npriv; k++) { uint32_t x[] = {4u << 16 | OpTypePointer, priv_of[k][1], SCPrivate, priv_of[k][0]}; if (!put_n(&o, x, 4)) goto oom; }
                uint32_t x[] = {4u << 16 | OpConstant, t_f32, c0, 0, 4u << 16 | OpConstant, t_f32, c1, 0x3f800000u, 7u << 16 | OpConstantComposite, t_v4f, cc, c0, c0, c0, c1};
                if (!put_n(&o, x, sizeof x / 4)) goto oom;
                decl_done = 1;
            }
            uint32_t pp = 0; for (uint32_t k = 0; k < npriv; k++) if (priv_of[k][0] == ptr_to[w[i + 1]]) pp = priv_of[k][1];
            uint32_t x[] = {5u << 16 | OpVariable, pp, w[i + 2], SCPrivate, cc};
            if (!put_n(&o, x, 5)) goto oom;
        } else if ((op == OpAccessChain || op == OpInBoundsAccessChain) && len >= 4 && w[i + 2] < bound && (kind[w[i + 2]] & 4)) {
            uint32_t pp = 0; for (uint32_t k = 0; k < npriv; k++) if (priv_of[k][0] == ptr_to[w[i + 1]]) pp = priv_of[k][1];
            if (!put(&o, w[i]) || !put(&o, pp) || !put_n(&o, w + i + 2, len - 2)) goto oom;
        } else if (!put_n(&o, w + i, len)) goto oom;
        i += len;
    }
    free(loc); free(ptr_sc); free(ptr_to); free(var_ty); free(kind);
    *out_nw = o.n;
    return o.w;
oom:
    snprintf(e, errn, "out of memory");
fail:
    free(loc); free(ptr_sc); free(ptr_to); free(var_ty); free(kind); free(o.w);
    return NULL;
}

// vka_spv_gmem_cache: the pool table entry of the translator's raw global-memory helpers kept in registers.
// The translator reaches global memory it traced to no storage buffer through the memory pool table (DMSH_KIND_GMEM_MAP: entries of 8 words, start, end, delta at words
// 0..5). Its helper keeps the last entry it found in a Private index and, at every call, reloads that entry's start and end from the table to test the address, then reloads
// the delta to make the pointer: six table loads before the one load the game asked for, in a vertex shader that pulls its vertices through it (61 calls a vertex in Ocarina of
// Time's field shaders b1f06157308e3b22 / b59c52d1500ceb3f / c69940618fada15d, 1-3 ms a draw of 4-8k vertices on the Adreno 740). This pass keeps six Private copies of that
// entry's words 0..5, refilled from the table after every store of the index and once at each entry point, so the copies always equal table[index * 8 + k]; each load of
// such a word at the index's current value (found through bit-casts, a Function variable stored from the index or storing it, index * 8 + k) reads its copy instead. The table
// is only ever read (checked: its access chains are only loaded) and the index only loaded and stored (checked), so the result is the same; a hit costs no table load.
enum { GOpFunctionEnd = 56, GOpFunctionCall = 57, GOpFunctionParameter = 55, GOpStore = 62, GOpCopyMemory = 63, GOpCopyMemorySized = 64, GOpArrayLength = 68, GOpConstant = 43,
       GOpCopyObject = 83, GOpIAdd = 128, GOpIMul = 132, GOpLabel = 248, GOpBranch = 249, GOpBranchConditional = 250, GOpSwitch = 251, GOpKill = 252, GOpReturn = 253,
       GOpReturnValue = 254, GOpUnreachable = 255, GOpTerminateInvocation = 4416, GOpLoopMerge = 246, GOpSelectionMerge = 247, GOpCompositeExtract = 81,
       GOpCompositeInsert = 82, GOpVectorShuffle = 79 };
enum { GSCUniform = 2, GSCPrivate = 6, GSCFunction = 7, GSCStorageBuffer = 12, GC_WORDS = 6 };
// The words of an instruction that may be ids (a superset; literals are left out where the grammar is known): [*a, *b)
static void gc_idwords(const uint32_t *w, size_t i, uint32_t len, uint32_t *a, uint32_t *b) {
    uint32_t op = w[i] & 0xffff; *a = 1; *b = len;
    switch (op) {
    case 2: case 3: case 4: case 5: case 6: case 7: case 8: case 10: case 11: case 14: case 15: case 16: case 17: case 330: case 331:
    case OpDecorate: case OpMemberDecorate: case OpDecorateId: case OpDecorateString: case OpMemberDecorateString: *b = 1; return;   // debug, modes, decorations, entry points
    case GOpConstant: case OpSpecConstant: *b = 1; return;
    case OpLoad: case GOpStore: if (len > 4 - (op == GOpStore)) *b = 4 - (op == GOpStore); return;
    case GOpCopyMemory: if (len > 3) *b = 3; return;
    case GOpCopyMemorySized: if (len > 4) *b = 4; return;
    case GOpCompositeExtract: if (len > 4) *b = 4; return;
    case GOpCompositeInsert: case GOpVectorShuffle: if (len > 5) *b = 5; return;
    case GOpSelectionMerge: *b = 2 < len ? 2 : len; return;
    case GOpLoopMerge: *b = 3 < len ? 3 : len; return;
    case GOpSwitch: *b = 3 < len ? 3 : len; return;
    default: if (op >= 19 && op <= 39) *b = 1; return;   // types
    }
}
uint32_t *vka_spv_gmem_cache(const uint32_t *w, size_t nw, size_t *out_nw, int *loads, char *err, size_t errn) {
    *loads = 0; err[0] = 0;
    if (nw < 5 || w[0] != 0x07230203) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    uint32_t bound = w[3], *A = calloc((size_t)bound * 10, 4); uint8_t *mark = calloc(nw, 1); vec_t o = {0};
    if (!A || !mark) { free(A); free(mark); snprintf(err, errn, "out of memory"); return NULL; }
    uint32_t *is32 = A, *cval = A + bound, *ptr_sc = A + 2 * (size_t)bound, *ptr_to = A + 3 * (size_t)bound, *var_t = A + 4 * (size_t)bound;   // var_t: a variable's pointer type
    uint32_t *tagP = A + 5 * (size_t)bound, *vval = A + 6 * (size_t)bound, *mul = A + 7 * (size_t)bound, *addk = A + 8 * (size_t)bound, *ack = A + 9 * (size_t)bound;
    // is32: 1 int 32, 2 float 32; cval: 1 + value of a 32-bit integer GOpConstant (values above 15 as 0: only small ones matter)
    size_t first_fn = nw;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) { snprintf(err, errn, "bad instruction at word %zu", i); goto fail; }
        if (op == OpTypeInt && len >= 4 && w[i + 2] == 32 && w[i + 1] < bound) is32[w[i + 1]] = 1;
        else if (op == OpTypeFloat && len >= 3 && w[i + 2] == 32 && w[i + 1] < bound) is32[w[i + 1]] = 2;
        else if (op == GOpConstant && len == 4 && w[i + 1] < bound && w[i + 2] < bound && is32[w[i + 1]] == 1 && w[i + 3] < 16) cval[w[i + 2]] = 1 + w[i + 3];
        else if (op == OpTypePointer && len >= 4 && w[i + 1] < bound) { ptr_sc[w[i + 1]] = w[i + 2]; ptr_to[w[i + 1]] = w[i + 3]; }
        else if (op == OpVariable && len >= 4 && w[i + 2] < bound && w[i + 1] < bound) var_t[w[i + 2]] = w[i + 1];
        else if (op == OpFunction && first_fn == nw) first_fn = i;
        i += len;
    }
    if (first_fn == nw) goto none;
#define ID(x) ((x) < bound)
#define PVAR(v) (ID(v) && var_t[v] && ptr_sc[var_t[v]] == GSCPrivate && ID(ptr_to[var_t[v]]) && is32[ptr_to[var_t[v]]] == 1)
#define TVAR(v) (ID(v) && var_t[v] && (ptr_sc[var_t[v]] == GSCUniform || ptr_sc[var_t[v]] == GSCStorageBuffer))
    // The pair (index P, table T) most loads are of: table words at (a value loaded from a Private 32-bit integer, through bit-casts) * 8 + k, k < 6
    uint32_t pairs[8][3]; int np = 0;   // P, T, count
    for (size_t i = first_fn; i < nw;) {   // tagP: the P a value was loaded from; mul: of its * 8; addk: of its * 8 + k (k in ack)
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (op == OpLoad && len >= 4 && ID(w[i + 2]) && PVAR(w[i + 3])) tagP[w[i + 2]] = w[i + 3];
        else if ((op == OpBitcast || op == GOpCopyObject) && len == 4 && ID(w[i + 2]) && ID(w[i + 3]) && ID(w[i + 1]) && is32[w[i + 1]]) tagP[w[i + 2]] = tagP[w[i + 3]];
        else if (op == GOpIMul && len == 5 && ID(w[i + 2]) && ID(w[i + 3]) && ID(w[i + 4])) {
            uint32_t a = w[i + 3], b = w[i + 4];
            mul[w[i + 2]] = tagP[a] && cval[b] == 9 ? tagP[a] : tagP[b] && cval[a] == 9 ? tagP[b] : 0;
        } else if (op == GOpIAdd && len == 5 && ID(w[i + 2]) && ID(w[i + 3]) && ID(w[i + 4])) {
            uint32_t a = w[i + 3], b = w[i + 4];
            if (mul[a] && cval[b] && cval[b] <= GC_WORDS) addk[w[i + 2]] = mul[a], ack[w[i + 2]] = cval[b] - 1;
            else if (mul[b] && cval[a] && cval[a] <= GC_WORDS) addk[w[i + 2]] = mul[b], ack[w[i + 2]] = cval[a] - 1;
        } else if ((op == OpAccessChain || op == OpInBoundsAccessChain) && len == 6 && TVAR(w[i + 3]) && ID(w[i + 5])) {
            uint32_t ix = w[i + 5], p = addk[ix] ? addk[ix] : mul[ix];
            if (p) {
                int j = 0;
                while (j < np && !(pairs[j][0] == p && pairs[j][1] == w[i + 3])) j++;
                if (j == np && np < 8) { pairs[np][0] = p; pairs[np][1] = w[i + 3]; pairs[np][2] = 0; np++; }
                if (j < np) pairs[j][2]++;
            }
        }
        i += w[i] >> 16;
    }
    if (!np) goto none;
    int best = 0; for (int j = 1; j < np; j++) if (pairs[j][2] > pairs[best][2]) best = j;
    uint32_t P = pairs[best][0], T = pairs[best][1], pu = ptr_to[var_t[P]], pP = var_t[P];
    // No other variable at the table's descriptor binding (one that could write it)
    {
        uint32_t set = ~0u, bnd = ~0u;
        for (size_t i = 5; i < first_fn; i += w[i] >> 16)
            if ((w[i] & 0xffff) == OpDecorate && (w[i] >> 16) >= 4 && w[i + 1] == T) { if (w[i + 2] == 34) set = w[i + 3]; else if (w[i + 2] == 33) bnd = w[i + 3]; }
        for (size_t i = 5; i < first_fn; i += w[i] >> 16)
            if ((w[i] & 0xffff) == OpDecorate && (w[i] >> 16) >= 4 && w[i + 1] != T && w[i + 2] == 33 && w[i + 3] == bnd) {
                uint32_t v = w[i + 1], vs = ~0u;
                for (size_t j = 5; j < first_fn; j += w[j] >> 16) if ((w[j] & 0xffff) == OpDecorate && (w[j] >> 16) >= 4 && w[j + 1] == v && w[j + 2] == 34) vs = w[j + 3];
                if (vs == set) { snprintf(err, errn, "the pool table %%%u shares its binding (set %u binding %u) with %%%u", T, set, bnd, v); goto fail; }
            }
    }
    // The index only loaded and stored, the table only read through access chains (whose results are only loaded or chained further); the element pointer type
    memset(tagP, 0, (size_t)bound * 4 * 5);   // reuse: tagP as "an access chain into T"
    uint32_t ptT = 0, elemT = 0, c0 = 0;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16, a, b;
        gc_idwords(w, i, len, &a, &b);
        for (uint32_t k = a; k < b; k++) {
            uint32_t x = w[i + k];
            if (op == OpExtInst && k == 4) continue;   // the instruction's number
            if (x == P && !((op == OpVariable && k == 2) || (op == OpLoad && k == 3) || (op == GOpStore && k == 1))) { snprintf(err, errn, "the pool index %%%u is used other than loaded or stored (op %u)", P, op); goto fail; }
            if (x == T && !((op == OpVariable && k == 2) || ((op == OpAccessChain || op == OpInBoundsAccessChain || op == GOpArrayLength) && k == 3))) { snprintf(err, errn, "the pool table %%%u is used other than read (op %u)", T, op); goto fail; }
            if (ID(x) && tagP[x] && !((op == OpLoad || op == OpAccessChain || op == OpInBoundsAccessChain) && k == 3)) { snprintf(err, errn, "the pool table %%%u is written (op %u)", T, op); goto fail; }
        }
        if ((op == OpAccessChain || op == OpInBoundsAccessChain) && len >= 4 && ID(w[i + 2]) && (w[i + 3] == T || (ID(w[i + 3]) && tagP[w[i + 3]]))) {
            tagP[w[i + 2]] = 1;
            if (w[i + 3] == T && len == 6 && !ptT && ID(w[i + 1]) && ID(w[i + 4]) && cval[w[i + 4]] == 1 && ptr_to[w[i + 1]] == pu) ptT = w[i + 1], elemT = pu, c0 = w[i + 4];
        }
        i += len;
    }
    if (!ptT) { snprintf(err, errn, "no access chain of the pool table %%%u to a word of the index's type", T); goto fail; }
    // New ids: the six copies, the constants 8 and 1..5 of the index's type
    uint32_t nb = bound, C[GC_WORDS], K8 = nb++, K[GC_WORDS] = {0};
    for (int k = 0; k < GC_WORDS; k++) C[k] = nb++;
    for (int k = 1; k < GC_WORDS; k++) K[k] = nb++;
    // Per function: blocks, the Function variables of 32-bit scalars (up to 64), the dataflow of "this variable holds the index's value" (eq bits) to a fixpoint; then the
    // loads to replace (mark 1 + k), the stores of the index to follow with a refill (mark 8), the entry points' first instruction after their variables (mark 16)
    memset(tagP, 0, (size_t)bound * 4 * 5);
    uint32_t E = 1;   // epochs: tagP / mul / addk / ack hold the epoch at which a value was the index's current value (or * 8, * 8 + k, an access chain to word k)
    for (size_t i = 5; i < first_fn;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (op == OpEntryPoint && len >= 3) {   // the entry function's first block, after its variables
            for (size_t j = first_fn; j < nw; j += w[j] >> 16) if ((w[j] & 0xffff) == OpFunction && w[j + 2] == w[i + 2]) {
                size_t q = j; while (q < nw && (w[q] & 0xffff) != GOpLabel) q += w[q] >> 16;
                if (q < nw) q += w[q] >> 16;
                while (q < nw && (w[q] & 0xffff) == OpVariable) q += w[q] >> 16;
                if (q < nw) mark[q] |= 16;
                break;
            }
        }
        i += len;
    }
    uint32_t *lvar = calloc((size_t)bound * 2, 4), *lab2b = lvar ? lvar + bound : NULL;   // lvar: 1 + bit of a tracked Function variable; lab2b: 1 + a label's block
    if (!lvar) { snprintf(err, errn, "out of memory"); goto fail; }
    for (size_t f = first_fn; f < nw;) {
        if ((w[f] & 0xffff) != OpFunction) { f += w[f] >> 16; continue; }
        size_t fe = f; while (fe < nw && (w[fe] & 0xffff) != GOpFunctionEnd) fe += w[fe] >> 16;
        // blocks
        int nbk = 0, cap = 64; size_t *bs = malloc(cap * sizeof *bs); uint32_t *succ = malloc(cap * 2 * sizeof *succ * 4); int *nsucc = malloc(cap * sizeof *nsucc);
        uint64_t *in = malloc(cap * 8), *out = malloc(cap * 8); int nv = 0; uint32_t vars[64];
        if (!bs || !succ || !nsucc || !in || !out) { free(bs); free(succ); free(nsucc); free(in); free(out); free(lvar); snprintf(err, errn, "out of memory"); goto fail; }
        uint32_t *lab_ids = NULL; size_t lab_cap = 0;
        for (size_t i = f; i < fe; i += w[i] >> 16) {
            uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
            if (op == GOpLabel) {
                if (nbk == cap) { cap *= 2; bs = realloc(bs, cap * sizeof *bs); succ = realloc(succ, cap * 8 * sizeof *succ); nsucc = realloc(nsucc, cap * sizeof *nsucc); in = realloc(in, cap * 8); out = realloc(out, cap * 8);
                                  if (!bs || !succ || !nsucc || !in || !out) { free(lvar); snprintf(err, errn, "out of memory"); goto fail; } }
                if ((size_t)nbk >= lab_cap) { lab_cap = lab_cap ? lab_cap * 2 : 64; lab_ids = realloc(lab_ids, lab_cap * 4); if (!lab_ids) { free(lvar); snprintf(err, errn, "out of memory"); goto fail; } }
                lab_ids[nbk] = w[i + 1]; bs[nbk] = i; nsucc[nbk] = 0; nbk++; if (ID(w[i + 1])) lab2b[w[i + 1]] = (uint32_t)nbk;
            } else if (nbk && (op == GOpBranch || op == GOpBranchConditional || op == GOpSwitch)) {
                uint32_t *s = succ + (size_t)(nbk - 1) * 8; int n = 0;
                if (op == GOpBranch && len >= 2) s[n++] = w[i + 1];
                else if (op == GOpBranchConditional && len >= 4) { s[n++] = w[i + 2]; s[n++] = w[i + 3]; }
                else if (op == GOpSwitch) { s[n++] = w[i + 2]; for (uint32_t k = 4; k < len && n < 8; k += 2) s[n++] = w[i + k]; if (len > 3 + 2 * 7) n = -1; }   // wide switches: their successors unknown (eq bits cleared there)
                nsucc[nbk - 1] = n;
            } else if (op == OpVariable && len >= 4 && w[i + 3] == GSCFunction && ID(w[i + 2]) && ID(w[i + 1]) && ID(ptr_to[w[i + 1]]) && is32[ptr_to[w[i + 1]]] && nv < 64) {
                vars[nv] = w[i + 2]; lvar[w[i + 2]] = 1 + nv; nv++;
            }
        }
        for (int b = 0; b < nbk; b++) in[b] = b ? ~0ull : 0, out[b] = ~0ull;
        for (int pass = 0, apply = 0; ; pass++) {
            int changed = 0;
            for (int b = 0; b < nbk; b++) {
                uint64_t eq = in[b];
                uint32_t curP = ++E, cur[64]; for (int v = 0; v < nv; v++) cur[v] = ++E;
                size_t be = b + 1 < nbk ? bs[b + 1] : fe;
                for (size_t i = bs[b]; i < be; i += w[i] >> 16) {
                    uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
                    if (op == OpLoad && len >= 4 && ID(w[i + 2]) && ID(w[i + 3])) {
                        uint32_t r = w[i + 2], p = w[i + 3];
                        if (p == P) tagP[r] = curP;
                        else if (lvar[p]) { int v = lvar[p] - 1; vval[r] = ((uint32_t)v << 26) | (cur[v] & 0x3ffffff); addk[r] = 0; if (eq >> v & 1) tagP[r] = curP; }
                        else if (ack[p] && (ack[p] >> 3) == (curP & 0x1fffffff) && w[i + 1] == elemT && apply) mark[i] = (mark[i] & ~7) | (1 + (ack[p] & 7));
                    } else if ((op == OpBitcast || op == GOpCopyObject) && len == 4 && ID(w[i + 2]) && ID(w[i + 3]) && ID(w[i + 1]) && is32[w[i + 1]]) {
                        tagP[w[i + 2]] = tagP[w[i + 3]]; vval[w[i + 2]] = vval[w[i + 3]];
                    } else if (op == GOpIMul && len == 5 && ID(w[i + 2]) && ID(w[i + 3]) && ID(w[i + 4])) {
                        uint32_t a = w[i + 3], c = w[i + 4];
                        mul[w[i + 2]] = (tagP[a] == curP && cval[c] == 9) || (tagP[c] == curP && cval[a] == 9) ? curP : 0;
                    } else if (op == GOpIAdd && len == 5 && ID(w[i + 2]) && ID(w[i + 3]) && ID(w[i + 4])) {
                        uint32_t a = w[i + 3], c = w[i + 4], r = w[i + 2]; addk[r] = 0;
                        if (mul[a] == curP && cval[c] && cval[c] <= GC_WORDS) addk[r] = curP, ack[r] = cval[c] - 1;
                        else if (mul[c] == curP && cval[a] && cval[a] <= GC_WORDS) addk[r] = curP, ack[r] = cval[a] - 1;
                    } else if ((op == OpAccessChain || op == OpInBoundsAccessChain) && len >= 4 && ID(w[i + 2])) {
                        uint32_t r = w[i + 2]; ack[r] = 0;
                        if (len == 6 && w[i + 3] == T && w[i + 4] == c0 && ID(w[i + 5])) {
                            uint32_t ix = w[i + 5]; int k = addk[ix] == curP ? (int)ack[ix] : mul[ix] == curP ? 0 : -1;
                            if (k >= 0) ack[r] = ((curP & 0x1fffffff) << 3) | (uint32_t)k;
                        }
                    } else if (op == GOpStore && len >= 3 && ID(w[i + 1]) && ID(w[i + 2])) {
                        uint32_t p = w[i + 1], x = w[i + 2];
                        if (p == P) {
                            curP = ++E; uint64_t ne = 0;
                            for (int v = 0; v < nv; v++) if ((vval[x] >> 26) == (uint32_t)v && (vval[x] & 0x3ffffff) == (cur[v] & 0x3ffffff) && vval[x]) ne |= 1ull << v;
                            eq = ne; tagP[x] = curP; if (apply) mark[i] |= 8;
                        } else if (lvar[p]) {
                            int v = lvar[p] - 1; cur[v] = ++E;
                            if (tagP[x] == curP) eq |= 1ull << v; else eq &= ~(1ull << v);
                            vval[x] = ((uint32_t)v << 26) | (cur[v] & 0x3ffffff);
                        }
                    } else if (op == GOpFunctionCall || op == GOpCopyMemory || op == GOpCopyMemorySized || (op >= 227 && op <= 242) || op == 318 || op == 319 || op == 5614 || op == 5615 || op == 6035) {
                        curP = ++E; eq = 0; for (int v = 0; v < nv; v++) cur[v] = ++E;
                    }
                }
                if (out[b] != eq) { out[b] = eq; changed = 1; }
            }
            if (apply) break;
            // in[b] = AND of the predecessors' out (a block no edge reaches keeps 0)
            uint64_t *nin = malloc((size_t)nbk * 8); if (!nin) { free(bs); free(succ); free(nsucc); free(in); free(out); free(lab_ids); free(lvar); snprintf(err, errn, "out of memory"); goto fail; }
            for (int b = 0; b < nbk; b++) nin[b] = b ? ~0ull : 0;
            uint8_t *reached = calloc(nbk, 1);
            for (int b = 0; b < nbk; b++) {
                if (nsucc[b] < 0) { for (int t = 0; t < nbk; t++) nin[t] = 0; continue; }   // unknown successors: nothing is known anywhere
                for (int s = 0; s < nsucc[b]; s++) { uint32_t l = succ[(size_t)b * 8 + s]; int t = ID(l) ? (int)lab2b[l] - 1 : -1;
                    if (t >= 0) { nin[t] &= out[b]; if (reached) reached[t] = 1; } }
            }
            for (int b = 1; b < nbk; b++) if (!reached || !reached[b]) nin[b] = 0;
            free(reached);
            for (int b = 0; b < nbk; b++) if (nin[b] != in[b]) { in[b] = nin[b]; changed = 1; }
            free(nin);
            if (!changed || pass > 64) { apply = 1; if (pass > 64) for (int b = 0; b < nbk; b++) in[b] = 0; }
        }
        for (int v = 0; v < nv; v++) lvar[vars[v]] = 0;
        for (int b = 0; b < nbk; b++) if (ID(lab_ids[b])) lab2b[lab_ids[b]] = 0;
        free(bs); free(succ); free(nsucc); free(in); free(out); free(lab_ids);
        f = fe + (w[fe] >> 16);
    }
    free(lvar);
    int nrep = 0; for (size_t i = first_fn; i < nw; i += w[i] >> 16) if (mark[i] & 7) nrep++;
    if (!nrep) goto none;
    // Output: the header, the globals (with the copies added to each entry point's interface from SPIR-V 1.4), the constants and copies before the first function, the body
    // with the marked loads reading their copy and a refill after each store of the index and at each entry point's start
    uint32_t ver = w[1];
    if (!put_n(&o, w, 5)) goto oom;
    for (size_t i = 5; i < first_fn;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (op == OpEntryPoint && ver >= 0x10400) {
            if (!put(&o, ((len + GC_WORDS) << 16) | op) || !put_n(&o, w + i + 1, len - 1) || !put_n(&o, C, GC_WORDS)) goto oom;
        } else if (!put_n(&o, w + i, len)) goto oom;
        i += len;
    }
    uint32_t kd[] = {4u << 16 | GOpConstant, pu, K8, 8};
    if (!put_n(&o, kd, 4)) goto oom;
    for (int k = 1; k < GC_WORDS; k++) { uint32_t c[] = {4u << 16 | GOpConstant, pu, K[k], (uint32_t)k}; if (!put_n(&o, c, 4)) goto oom; }
    for (int k = 0; k < GC_WORDS; k++) { uint32_t v[] = {4u << 16 | OpVariable, pP, C[k], GSCPrivate}; if (!put_n(&o, v, 4)) goto oom; }
#define REFILL(x) do { uint32_t m_ = nb++; uint32_t im[] = {5u << 16 | GOpIMul, pu, m_, (x), K8}; if (!put_n(&o, im, 5)) goto oom; \
        for (int k_ = 0; k_ < GC_WORDS; k_++) { uint32_t ix_ = m_; \
            if (k_) { ix_ = nb++; uint32_t ad[] = {5u << 16 | GOpIAdd, pu, ix_, m_, K[k_]}; if (!put_n(&o, ad, 5)) goto oom; } \
            uint32_t ac_ = nb++, ld_ = nb++; uint32_t a2[] = {6u << 16 | OpAccessChain, ptT, ac_, T, c0, ix_}, l2[] = {4u << 16 | OpLoad, elemT, ld_, ac_}, s2[] = {3u << 16 | GOpStore, C[k_], ld_}; \
            if (!put_n(&o, a2, 6) || !put_n(&o, l2, 4) || !put_n(&o, s2, 3)) goto oom; } } while (0)
    for (size_t i = first_fn; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (mark[i] & 16) { uint32_t x = nb++; uint32_t l[] = {4u << 16 | OpLoad, pu, x, P}; if (!put_n(&o, l, 4)) goto oom; REFILL(x); }
        if (mark[i] & 7) { uint32_t l[] = {4u << 16 | OpLoad, w[i + 1], w[i + 2], C[(mark[i] & 7) - 1]}; if (!put_n(&o, l, 4)) goto oom; (*loads)++; }
        else if (!put_n(&o, w + i, len)) goto oom;
        if ((mark[i] & 8) && op == GOpStore) REFILL(w[i + 2]);
        i += len;
    }
#undef REFILL
#undef ID
#undef PVAR
#undef TVAR
    o.w[3] = nb; free(A); free(mark); *out_nw = o.n; return o.w;
oom: snprintf(err, errn, "out of memory");
fail: free(A); free(mark); free(o.w); return NULL;
none: free(A); free(mark); free(o.w); *loads = 0; err[0] = 0; return NULL;
}

// vka_spv_sink_helpers: the raw global-memory helpers' calls sunk to their first use.
// A Maxwell shader issues its global loads early and keeps their results in registers until the end (the 255 registers of a Maxwell thread hide the latency that way).
// Translated, each load is a call to a raw helper whose body the driver inlines with its branches and its search loop, so the driver's scheduler cannot move the loads or
// what is computed from them across those blocks: Ocarina of Time's field vertex shader b1f06157308e3b22 holds about 250 words live at its peak (61 helper calls, their
// results bit-cast and kept until the shader's last few hundred instructions), past Turnip's 48 registers of 4 words, so it spills (973 private loads, 581 stores, 4 waves a
// core of 16). Sunk, each value is made just before its first use: about 120 words at the peak, from the same instructions.
// What moves, in each block of an entry point: every instruction without side effects (loads only from Input, Uniform, UniformConstant, PushConstant, StorageBuffer or
// physical storage memory, as no instruction of the block writes those), and each call of a raw helper (a function that makes a physical pointer, OpConvertUToPtr, and writes
// only Private and Function variables) together with the loads of the Private variables it writes that follow it before another call writes them. A unit moves to just before
// the first instruction of the block that uses one of its results, or to the block's end; only blocks with such a call (elsewhere nothing pins the driver's own
// scheduling). Stores, the other loads and everything else stay in their order. A block with
// another call, a store to other memory, an atomic, a barrier or a primitive emit is left as it is; OpSetMeshOutputsEXT stays in its place and OpEmitMeshTasksEXT ends
// the block, as a terminator does (a task / mesh module's compute form, vka_shader_memu_words). The helpers' own Private state (the pool index, the entry copies of
// vka_spv_gmem_cache, the post-pass helpers' bounds) is a cache: their results do not depend on the order the calls run in, which the moves change. A module where anything else
// writes that state is left as it is
static int gs_sidefx(uint32_t op) {   // instructions that write memory, synchronize or end or emit invocations
    return (op >= 227 && op <= 242) || op == 318 || op == 319 || op == 5614 || op == 5615 || op == 6035 || op == 99 || op == 224 || op == 225 || op == 252 || op == 4416 ||
           op == 5380 || (op >= 218 && op <= 221) || op == 5294 || op == 5295 || op == 63 || op == 64 || op == 4448 || op == 4449;
}
static int gs_noresult(uint32_t op) {   // body instructions without a result id
    return op == 0 || op == 8 || op == 317 || op == 62 || op == 63 || op == 64 || (op >= 246 && op <= 255) || op == 224 || op == 225 || op == 228 || op == 99 || op == 319 ||
           op == 4416 || op == 5380 || (op >= 218 && op <= 221) || op == 5294 || op == 5295 || op == 56;
}
uint32_t *vka_spv_sink_helpers(const uint32_t *w, size_t nw, size_t *out_nw, int *moved, char *err, size_t errn) {
    *moved = 0; err[0] = 0;
    if (nw < 5 || w[0] != 0x07230203) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    uint32_t bound = w[3];
    enum { R_PSB = 0xffffffffu };
    uint32_t *A = calloc((size_t)bound * 6, 4); vec_t o = {0};
    if (!A) { snprintf(err, errn, "out of memory"); return NULL; }
    uint32_t *var_sc = A, *root = A + bound, *fn_of = A + 2 * (size_t)bound, *unit_of = A + 3 * (size_t)bound, *lw = A + 4 * (size_t)bound, *defined = A + 5 * (size_t)bound;
    // var_sc: 1 + a variable's storage class; root: the variable (or R_PSB) a pointer is into; fn_of: 1 + a function id's index; lw: 1 + the unit of the last helper call
    // writing a Private variable (in the block being sunk); defined: 1 where an id has its definition
    typedef struct { uint32_t id; size_t s, e; int ok, helper, conv; uint32_t W[48]; int nW, wover; uint32_t calls[64]; int ncalls; } fn_t;
    fn_t *F = NULL; int nf = 0, cf = 0;
    uint32_t eps[16]; int nep = 0;
    size_t first_fn = nw;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) { snprintf(err, errn, "bad instruction at word %zu", i); goto fail; }
        if (op == OpEntryPoint && len >= 3 && nep < 16) eps[nep++] = w[i + 2];
        if (op == OpVariable && len >= 4 && w[i + 2] < bound) { var_sc[w[i + 2]] = 1 + w[i + 3]; root[w[i + 2]] = w[i + 2]; }
        if ((op == OpAccessChain || op == OpInBoundsAccessChain || op == 67 || op == 70 || op == GOpCopyObject) && len >= 4 && w[i + 2] < bound && w[i + 3] < bound) root[w[i + 2]] = root[w[i + 3]];
        if (op == 120 /* OpConvertUToPtr */ && len >= 4 && w[i + 2] < bound) root[w[i + 2]] = R_PSB;
        if (op == OpFunction) {
            if (first_fn == nw) first_fn = i;
            if (nf == cf) { cf = cf ? cf * 2 : 16; fn_t *nF = realloc(F, cf * sizeof *F); if (!nF) { snprintf(err, errn, "out of memory"); goto fail; } F = nF; }
            memset(&F[nf], 0, sizeof F[nf]); F[nf].id = w[i + 2]; F[nf].s = i; F[nf].ok = 1; if (w[i + 2] < bound) fn_of[w[i + 2]] = 1 + nf; nf++;
        }
        if (nf && op == GOpFunctionEnd) F[nf - 1].e = i;
        if (nf && F[nf - 1].e == 0) {   // in a function body
            fn_t *f = &F[nf - 1];
            if (op == 120) f->conv = 1;
            if (gs_sidefx(op)) f->ok = 0;
            if (op == GOpStore && len >= 3 && w[i + 1] < bound) {
                uint32_t r = root[w[i + 1]], sc = r && r != R_PSB ? var_sc[r] : 0;
                if (sc == 1 + GSCPrivate) { int k = 0; while (k < f->nW && f->W[k] != r) k++; if (k == f->nW) { if (f->nW < 48) f->W[f->nW++] = r; else f->wover = 1; } }
                else if (sc != 1 + GSCFunction) f->ok = 0;
            }
            if (op == GOpFunctionCall && len >= 4) { if (f->ncalls < 64) f->calls[f->ncalls++] = w[i + 3]; else f->ok = 0; }
        }
        if (i >= first_fn && len >= 3 && !gs_noresult(op) && op != OpFunction && op != GOpLabel && w[i + 2] < bound && !defined[w[i + 2]]) defined[w[i + 2]] = 1;
        i += len;
    }
    if (!nf) goto none;
    // Helpers: make a physical pointer, write only Private / Function variables, call only helpers (to a fixpoint); W takes the callees' writes
    for (int f = 0; f < nf; f++) F[f].helper = F[f].ok && F[f].conv && !F[f].wover;
    for (int changed = 1; changed;) {
        changed = 0;
        for (int f = 0; f < nf; f++) if (F[f].helper)
            for (int c = 0; c < F[f].ncalls; c++) {
                uint32_t cid = F[f].calls[c]; int ci = cid < bound && fn_of[cid] ? (int)fn_of[cid] - 1 : -1;
                if (ci < 0 || !(F[ci].ok && !F[ci].wover)) { F[f].helper = 0; changed = 1; break; }
                for (int k = 0; k < F[ci].nW; k++) { int j = 0; while (j < F[f].nW && F[f].W[j] != F[ci].W[k]) j++; if (j == F[f].nW) { if (F[f].nW < 48) F[f].W[F[f].nW++] = F[ci].W[k]; else { F[f].helper = 0; changed = 1; } } }
            }
    }
    // The helpers' state: no one else writes it (lw marks it here: 1 = helper state)
    int nhelp = 0;
    for (int f = 0; f < nf; f++) if (F[f].helper) { nhelp++; for (int k = 0; k < F[f].nW; k++) lw[F[f].W[k]] = 1; }
    if (!nhelp) goto none;
    for (int f = 0; f < nf; f++) if (!F[f].helper)
        for (size_t i = F[f].s; i < F[f].e; i += w[i] >> 16)
            if ((w[i] & 0xffff) == GOpStore && w[i + 1] < bound && root[w[i + 1]] && root[w[i + 1]] != R_PSB && lw[root[w[i + 1]]]) { snprintf(err, errn, "the helpers' Private %%%u is written elsewhere", root[w[i + 1]]); goto fail; }
    uint8_t *state = calloc(bound, 1); if (!state) { snprintf(err, errn, "out of memory"); goto fail; }
    for (uint32_t id = 0; id < bound; id++) if (lw[id]) state[id] = 1, lw[id] = 0;
    // The blocks of the entry points: each a list of units in the new order; out: (start, end) word spans and their order
    typedef struct { size_t s, e; size_t *ord; int n; } span_t;
    span_t *SP = NULL; int nsp = 0, csp = 0;
    for (int f = 0; f < nf; f++) {
        int is_ep = 0; for (int k = 0; k < nep; k++) if (eps[k] == F[f].id) is_ep = 1;
        if (!is_ep) continue;
        for (size_t b = F[f].s; b < F[f].e;) {
            if ((w[b] & 0xffff) != GOpLabel) { b += w[b] >> 16; continue; }
            size_t i = b + (w[b] >> 16), be = i;
            while (be < F[f].e && (w[be] & 0xffff) != GOpLabel && (w[be] & 0xffff) != GOpFunctionEnd) be += w[be] >> 16;
            while (i < be && ((w[i] & 0xffff) == OpVariable || (w[i] & 0xffff) == 245 /* OpPhi */ || (w[i] & 0xffff) == 8 || (w[i] & 0xffff) == 317)) i += w[i] >> 16;
            size_t ms = i, me = ms; int nin = 0;   // the middle: up to the merge instruction and the terminator
            for (size_t q = ms; q < be; q += w[q] >> 16) { uint32_t op = w[q] & 0xffff; if (op == GOpSelectionMerge || op == GOpLoopMerge || (op >= 249 && op <= 255) || op == 4416 || op == 5294 /* OpEmitMeshTasksEXT, a terminator */) break; me = q + (w[q] >> 16); nin++; }
            b = be;
            if (nin < 3) continue;
            // units
            size_t *ins = malloc(nin * sizeof *ins); int *uo = malloc(nin * sizeof *uo), *ufix = calloc(nin, sizeof *ufix), *ustart = malloc((nin + 1) * sizeof *ustart);
            if (!ins || !uo || !ufix || !ustart) { free(ins); free(uo); free(ufix); free(ustart); free(state); snprintf(err, errn, "out of memory"); goto fail; }
            int k = 0, nu = 0, skip = 0, ncall = 0; uint32_t touched[256]; int ntouch = 0;
            for (size_t q = ms; q < me; q += w[q] >> 16) ins[k++] = q;
            // unit of each instruction: uo[k]; a call group gathers later instructions, so units are lists: chain them by next[]
            int *nxt = malloc(nin * sizeof *nxt), *head = malloc(nin * sizeof *head), *tail_ = malloc(nin * sizeof *tail_);
            if (!nxt || !head || !tail_) { free(ins); free(uo); free(ufix); free(ustart); free(nxt); free(head); free(tail_); free(state); snprintf(err, errn, "out of memory"); goto fail; }
            for (k = 0; k < nin && !skip; k++) {
                size_t q = ins[k]; uint32_t op = w[q] & 0xffff, len = w[q] >> 16; int u = -1, fix = 0;
                nxt[k] = -1;
                // (OpSetMeshOutputsEXT, 5295, writes no memory: it stays in its place among the stores, as they do, and the block is still sunk; a mesh module's entry
                // block holds it with the helper calls, and without this none of a task or mesh module's blocks was, build 445)
                if (gs_sidefx(op) && op != 5295) { skip = 1; break; }
                if (op == GOpFunctionCall) {
                    uint32_t cid = len >= 4 ? w[q + 3] : 0; int ci = cid < bound && fn_of[cid] ? (int)fn_of[cid] - 1 : -1;
                    if (ci < 0 || !F[ci].helper) { skip = 1; break; }
                    u = nu++; head[u] = tail_[u] = k; ufix[u] = 0; ncall++;
                    for (int j = 0; j < F[ci].nW; j++) { uint32_t v = F[ci].W[j]; if (!lw[v] && ntouch < 256) touched[ntouch++] = v; else if (!lw[v]) { skip = 1; break; } lw[v] = 1 + (uint32_t)u; }
                    uo[k] = u; continue;
                }
                uint32_t r = 0;
                if ((op == OpAccessChain || op == OpInBoundsAccessChain) && len >= 4 && w[q + 3] < bound) r = root[w[q + 3]];
                if (op == OpLoad && len >= 4 && w[q + 3] < bound) r = root[w[q + 3]];
                if (r && r != R_PSB && state[r] && lw[r]) { u = (int)lw[r] - 1; nxt[tail_[u]] = k; tail_[u] = k; uo[k] = u; continue; }   // joins the call that wrote it
                if (op == GOpStore) {
                    uint32_t sr = len >= 3 && w[q + 1] < bound ? root[w[q + 1]] : 0, sc = sr && sr != R_PSB ? var_sc[sr] : 0;
                    if (sr && sr != R_PSB && state[sr]) { skip = 1; break; }
                    if (sc != 1 + 3 /* Output */ && sc != 1 + GSCFunction && sc != 1 + GSCPrivate) { skip = 1; break; }
                    fix = 1;
                } else if (op == OpLoad) {
                    uint32_t sc = r && r != R_PSB ? var_sc[r] : 0;
                    int pure = r == R_PSB || sc == 1 + 1 /* Input */ || sc == 1 + GSCUniform || sc == 1 + 0 /* UniformConstant */ || sc == 1 + 9 /* PushConstant */ || sc == 1 + GSCStorageBuffer;
                    fix = !pure;
                } else if (gs_noresult(op) || len < 3) fix = 1;
                u = nu++; head[u] = tail_[u] = k; ufix[u] = fix; uo[k] = u;
            }
            for (int t = 0; t < ntouch; t++) lw[touched[t]] = 0;
            if (!ncall) skip = 1;   // no helper call in the block: the driver schedules it as it is (no inlined branches pin its loads)
            if (skip || nu < 2) { free(ins); free(uo); free(ufix); free(ustart); free(nxt); free(head); free(tail_); continue; }
            // result id → unit (reuse unit_of: 1 + unit), then the order: units by their first instruction
            for (k = 0; k < nin; k++) { size_t q = ins[k]; uint32_t op = w[q] & 0xffff; if ((w[q] >> 16) >= 3 && !gs_noresult(op) && w[q + 2] < bound) unit_of[w[q + 2]] = 1 + (uint32_t)uo[k]; }
            int *seq = malloc(nu * sizeof *seq), *pos = malloc(nu * sizeof *pos), *first_user = malloc(nu * sizeof *first_user);
            int **users = calloc(nu, sizeof *users), *nus = calloc(nu, sizeof *nus), *cus = calloc(nu, sizeof *cus);
            if (!seq || !pos || !first_user || !users || !nus || !cus) { snprintf(err, errn, "out of memory"); free(state); goto fail; }
            for (int u = 0; u < nu; u++) seq[u] = u, pos[u] = u;   // units were numbered in the order of their first instruction
            for (k = 0; k < nin; k++) {   // users: every id word of a later instruction of another unit
                size_t q = ins[k]; uint32_t len = w[q] >> 16, a, bb; gc_idwords(w, q, len, &a, &bb);
                for (uint32_t j = a; j < bb; j++) {
                    uint32_t x = w[q + j]; if (x >= bound || !unit_of[x]) continue;
                    int du = (int)unit_of[x] - 1; if (du == uo[k]) continue;
                    if (nus[du] == cus[du]) { cus[du] = cus[du] ? cus[du] * 2 : 4; int *nu2 = realloc(users[du], cus[du] * sizeof(int)); if (!nu2) { snprintf(err, errn, "out of memory"); free(state); goto fail; } users[du] = nu2; }
                    users[du][nus[du]++] = uo[k];
                }
            }
            int nmoved = 0;
            for (int u = nu - 1; u >= 0; u--) {
                if (ufix[u]) continue;
                int t = nu;   // the position of its first user, or the end
                for (int j = 0; j < nus[u]; j++) if (pos[users[u][j]] < t && pos[users[u][j]] > pos[u]) t = pos[users[u][j]];
                int p = pos[u];
                if (t - 1 <= p) continue;
                memmove(seq + p, seq + p + 1, (size_t)(t - 1 - p) * sizeof *seq);
                seq[t - 1] = u;
                for (int j = p; j < t; j++) pos[seq[j]] = j;
                nmoved++;
            }
            for (k = 0; k < nin; k++) { size_t q = ins[k]; uint32_t op = w[q] & 0xffff; if ((w[q] >> 16) >= 3 && !gs_noresult(op) && w[q + 2] < bound) unit_of[w[q + 2]] = 0; }
            if (nmoved) {
                if (nsp == csp) { csp = csp ? csp * 2 : 8; span_t *n2 = realloc(SP, csp * sizeof *SP); if (!n2) { snprintf(err, errn, "out of memory"); free(state); goto fail; } SP = n2; }
                size_t *ord = malloc(nin * sizeof *ord); int m = 0;
                if (!ord) { snprintf(err, errn, "out of memory"); free(state); goto fail; }
                for (int j = 0; j < nu; j++) for (int x = head[seq[j]]; x >= 0; x = nxt[x]) ord[m++] = ins[x];
                SP[nsp].s = ms; SP[nsp].e = me; SP[nsp].ord = ord; SP[nsp].n = m; nsp++;
                *moved += nmoved;
            }
            for (int u = 0; u < nu; u++) free(users[u]);
            free(users); free(nus); free(cus); free(seq); free(pos); free(first_user);
            free(ins); free(uo); free(ufix); free(ustart); free(nxt); free(head); free(tail_);
        }
    }
    free(state);
    if (!nsp) { free(SP); goto none; }
    // Output: the spans in their new order
    int sp = 0;
    for (size_t i = 0; i < nw;) {
        if (sp < nsp && i == SP[sp].s) {
            for (int j = 0; j < SP[sp].n; j++) if (!put_n(&o, w + SP[sp].ord[j], w[SP[sp].ord[j]] >> 16)) { for (int x = sp; x < nsp; x++) free(SP[x].ord); free(SP); goto oom; }
            i = SP[sp].e; free(SP[sp].ord); sp++; continue;
        }
        uint32_t len = i < 5 ? 5 : w[i] >> 16;
        if (!put_n(&o, w + i, len)) { for (int x = sp; x < nsp; x++) free(SP[x].ord); free(SP); goto oom; }
        i += len;
    }
    free(SP); free(F); free(A); *out_nw = o.n; return o.w;
oom: snprintf(err, errn, "out of memory");
fail: free(F); free(A); free(o.w); return NULL;
none: free(F); free(A); free(o.w); *moved = 0; return NULL;
}

// a later EQUAL pass may compare this depth with a value calculated by a different shader.
// Preserve the guest's separate arithmetic instructions as well as its explicit fused multiply-add. Follow the
// scalar SSA expression feeding a direct FragDepth store. Sampling coordinates and unrelated colour math stay fast.
uint32_t *vka_spv_precise_depth(const uint32_t *w, size_t nw, size_t *out_count) {
    enum { ExtInstImport = 11, FNegate = 127, FAdd = 129, FSub = 131, FMul = 133, FDiv = 136,
           GLSLstd450Fma = 50, NoContraction = 42 };
    if (nw < 5 || w[0] != 0x07230203 || !w[3] || w[3] > 0x3fffff) return NULL;
    uint32_t bound = w[3], glsl = 0, depth = 0;
    size_t insert = 0;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || len > nw - i) return NULL;
        if (op == OpFunction) break;
        if (op == ExtInstImport && len == 6 && !memcmp(w + i + 2, "GLSL.std.450", 13)) glsl = w[i+1];
        if (op == OpDecorate && len == 4 && w[i+2] == DecBuiltIn && w[i+3] == PF_BIFragDepth) {
            insert = i;
            depth = w[i+1];
        }
        i += len;
    }
    if (!depth || depth >= bound) return NULL;
    struct expr { size_t offset; unsigned char first, stride, arithmetic, precise, seen; };
    struct expr *expr = calloc(bound, sizeof *expr);
    uint32_t *queue = malloc((size_t)bound * sizeof *queue), *out = NULL;
    size_t size = 0, additions = 0;
    if (!expr || !queue) goto done;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || len > nw - i) goto done;
        if (op == OpDecorate && len == 3 && w[i+2] == NoContraction && w[i+1] < bound)
            expr[w[i+1]].precise = 1;
        if (op == OpStore && len >= 3 && w[i+1] == depth && w[i+2] < bound && !expr[w[i+2]].seen) {
            expr[w[i+2]].seen = 1;
            queue[size++] = w[i+2];
        }
        unsigned first = 0, stride = 1, arithmetic = 0;
        if ((op == FAdd || op == FSub || op == FMul || op == FDiv) && len == 5) {
            first = 3; arithmetic = 1;
        } else if (op == OpExtInst && len == 8 && glsl && w[i+3] == glsl && w[i+4] == GLSLstd450Fma) {
            first = 5; arithmetic = 1;
        } else if ((op == FNegate || op == OpCopyObject) && len == 4) first = 3;
        else if (op == OpSelect && len == 6) first = 4;
        else if (op == OpPhi && len >= 5) { first = 3; stride = 2; }
        if (first && w[i+2] < bound) {
            struct expr *e = &expr[w[i+2]];
            e->offset = i; e->first = first; e->stride = stride; e->arithmetic = arithmetic;
        }
        i += len;
    }
    for (size_t q = 0; q < size; q++) {
        const struct expr *e = &expr[queue[q]];
        if (!e->first) continue;
        if (e->arithmetic && !e->precise) additions++;
        unsigned len = w[e->offset] >> 16;
        for (unsigned j = e->first; j < len; j += e->stride) {
            uint32_t id = w[e->offset+j];
            if (id >= bound || expr[id].seen) continue;
            expr[id].seen = 1;
            queue[size++] = id;
        }
    }
    if (!additions || nw > SIZE_MAX / sizeof *out - 3 * additions) goto done;
    out = malloc((nw + 3 * additions) * sizeof *out);
    if (!out) goto done;
    memcpy(out, w, insert * sizeof *out);
    size_t pos = insert;
    for (size_t q = 0; q < size; q++) {
        uint32_t id = queue[q];
        if (expr[id].arithmetic && !expr[id].precise) {
            out[pos++] = (3u << 16) | OpDecorate; out[pos++] = id; out[pos++] = NoContraction;
        }
    }
    memcpy(out + pos, w + insert, (nw - insert) * sizeof *out);
    *out_count = nw + 3 * additions;
done:
    free(expr); free(queue);
    return out;
}

// vka_spv_nonuniform: NonUniform on the dynamically indexed texture arrays a game profile asks for (nonuniform_texture_arrays; vka_shader.c lib_words). The translator
// never marks an index NonUniform (its host query for it answers no), so a pixel shader that picks an element of a sampled-image array by a per-pixel value reads it as
// if the index were the same across the subgroup: Adreno takes one element per 64-lane wave, so in an 8x8 pixel tile whose pixels pick different elements all read one
// of them (Fire Emblem Fortune's Weave's deferred lighting: its probe cube arrays, square blocks on the walls). Taken: each access chain into a UniformConstant array of
// sampled images (or of images with Sampled 1), not a buffer or subpass image, outside the texture pool (set pool_set bindings pool_tex and pool_smp: left alone), with
// an index that is not a constant. The index, the chain, each load of it and each OpSampledImage / OpImage / OpCopyObject of such a load are decorated NonUniform (the
// Vulkan rule: the value an image instruction uses must be, when its descriptor is not dynamically uniform). ShaderNonUniform and SampledImageArrayNonUniformIndexing are
// added when a site is decorated, OpExtension "SPV_EXT_descriptor_indexing" below SPIR-V 1.5. Nothing else moves and no id is added (the bound stays). Ids already
// decorated and capabilities already there are kept, so a second run changes nothing. Counted, not changed: dynamic chains into the pool and into other arrays (storage,
// buffer or input attachment images, samplers, buffer blocks). Refused (NULL with the reason in err; the module is then used as it is): a chain of more than one index
// or into an array of such arrays, or a site's chain used by anything but an OpLoad. pool_too (Alpine, 2026-12-24): the pool's textures and samplers are sites too: Fortune's
// Weave's deferred lighting walks each pixel's own list of lights and samples that light's shadow cube by the handle in its record, so lanes of a wave sample different cubes. NULL with err empty: nothing to do. c may be NULL
enum { NU_OpExtension = 10, NU_OpCapability = 17, NU_OpTypeImage = 25, NU_OpTypeSampler = 26, NU_OpTypeSampledImage = 27, NU_OpTypeArray = 28, NU_OpTypeRuntimeArray = 29,
       NU_OpTypePointer = 32, NU_OpFunction = 54, NU_OpVariable = 59, NU_OpLoad = 61, NU_OpAccessChain = 65, NU_OpInBoundsAccessChain = 66, NU_OpDecorate = 71,
       NU_OpCopyObject = 83, NU_OpSampledImage = 86, NU_OpImage = 100, NU_OpLine = 8,
       NU_DecNonUniform = 5300, NU_CapShaderNonUniform = 5301, NU_CapSampledImageArrayNonUniformIndexing = 5307, NU_DimBuffer = 5, NU_DimSubpassData = 6,
       NU_SCUniformConstant = 0, NU_SCUniform = 2, NU_SCStorageBuffer = 12, NU_ARRAY = 0x10 };
static const char NU_EXT[] = "SPV_EXT_descriptor_indexing";
uint32_t *vka_spv_nonuniform(const uint32_t *w, size_t nw, uint32_t pool_set, uint32_t pool_tex, uint32_t pool_smp, int pool_too, size_t *out_nw, vka_nu_count *c, char *err, size_t errn) {
    vka_nu_count z; if (!c) c = &z;
    memset(c, 0, sizeof *c);
    if (err && errn) err[0] = 0;
    if (nw < 5 || w[0] != 0x07230203u || !w[3]) { if (err && errn) snprintf(err, errn, "not a SPIR-V module"); c->refused = 1; return NULL; }
    uint32_t bound = w[3], ver = w[1];
    // per id: flag 1 a constant, 2 already NonUniform; tkind 1 an eligible element type, 2 another image type, 3 a sampler, NU_ARRAY an array (ptee its element);
    // mark 1 a site's chain, 2 a load of one, 4 to be decorated
    uint8_t *flag = calloc(bound, 1), *mark = calloc(bound, 1);
    uint32_t *tkind = calloc(bound, 4), *ptee = calloc(bound, 4), *psc = calloc(bound, 4), *vptr = calloc(bound, 4), *dset = malloc(bound * 4), *dbind = malloc(bound * 4);
    uint32_t *o = NULL;
#define NU_FAIL(...) do { if (err && errn) snprintf(err, errn, __VA_ARGS__); c->refused = 1; goto done; } while (0)
    if (!flag || !mark || !tkind || !ptee || !psc || !vptr || !dset || !dbind) NU_FAIL("out of memory");
    memset(dset, 0xff, bound * 4); memset(dbind, 0xff, bound * 4);
    int cap_nu = 0, cap_si = 0, has_ext = 0, in_fn = 0;
    size_t cap_end = 0, annot_end = 0, pre_end = 0;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) NU_FAIL("bad instruction at word %zu", i);
        if (op == NU_OpFunction) in_fn = 1;
        if (!in_fn) {
            if (op == NU_OpCapability && len >= 2) { cap_end = i + len; if (w[i + 1] == NU_CapShaderNonUniform) cap_nu = 1; if (w[i + 1] == NU_CapSampledImageArrayNonUniformIndexing) cap_si = 1; }
            else if (op == NU_OpExtension && (size_t)(len - 1) * 4 >= sizeof NU_EXT && !memcmp(w + i + 1, NU_EXT, sizeof NU_EXT)) has_ext = 1;
            else if (is_annot(op)) annot_end = i + len;
            if ((op >= 2 && op <= 17 && op != NU_OpLine) || op == 330 || op == 331) pre_end = i + len;   // the preamble and debug instructions (where decorations go in a module that has none)
            if (op == NU_OpDecorate && len >= 3 && w[i + 1] < bound) {
                if (w[i + 2] == NU_DecNonUniform) flag[w[i + 1]] |= 2;
                else if (len >= 4 && w[i + 2] == DecDescriptorSet) dset[w[i + 1]] = w[i + 3];
                else if (len >= 4 && w[i + 2] == DecBinding) dbind[w[i + 1]] = w[i + 3];
            }
            else if (op == NU_OpTypeImage && len >= 9 && w[i + 1] < bound) tkind[w[i + 1]] = w[i + 3] != NU_DimBuffer && w[i + 3] != NU_DimSubpassData && w[i + 7] == 1 ? 1 : 2;
            else if (op == NU_OpTypeSampledImage && len >= 3 && w[i + 1] < bound) tkind[w[i + 1]] = w[i + 2] < bound && tkind[w[i + 2]] == 1 ? 1 : 2;
            else if (op == NU_OpTypeSampler && len >= 2 && w[i + 1] < bound) tkind[w[i + 1]] = 3;
            else if ((op == NU_OpTypeArray || op == NU_OpTypeRuntimeArray) && len >= 3 && w[i + 1] < bound) { tkind[w[i + 1]] = NU_ARRAY; ptee[w[i + 1]] = w[i + 2]; }
            else if (op == NU_OpTypePointer && len >= 4 && w[i + 1] < bound) { psc[w[i + 1]] = w[i + 2] + 1; ptee[w[i + 1]] = w[i + 3]; }
            else if (op >= 41 && op <= 52 && len >= 3 && w[i + 2] < bound) flag[w[i + 2]] |= 1;   // OpConstantTrue .. OpSpecConstantOp
            else if (op == NU_OpVariable && len >= 4 && w[i + 2] < bound) vptr[w[i + 2]] = w[i + 1];
            i += len; continue;
        }
        if ((op == NU_OpAccessChain || op == NU_OpInBoundsAccessChain) && len >= 5 && w[i + 3] < bound && vptr[w[i + 3]] && w[i + 4] < bound && !(flag[w[i + 4]] & 1)) {
            uint32_t v = w[i + 3], pt = vptr[v] < bound ? vptr[v] : 0, sc = pt && psc[pt] ? psc[pt] - 1 : UINT32_MAX, arr = pt ? ptee[pt] : 0;
            uint32_t el = arr && arr < bound && tkind[arr] == NU_ARRAY ? ptee[arr] : 0, ek = 0, depth = 1;
            while (el && el < bound && tkind[el] == NU_ARRAY && depth < 8) el = ptee[el], depth++;   // (an array of arrays: its element type)
            if (el && el < bound) ek = tkind[el];
            if (el && (sc == NU_SCUniformConstant || sc == NU_SCUniform || sc == NU_SCStorageBuffer)) {   // a dynamic index into a descriptor array
                int pool = dset[v] == pool_set && (dbind[v] == pool_tex || dbind[v] == pool_smp); if (pool) c->pool++;
                if (pool && !pool_too) { }
                else if (sc != NU_SCUniformConstant || (ek != 1 && !(pool && ek == 3))) { if (!pool) c->skipped++; }
                else {
                    if (len != 5 || depth != 1) NU_FAIL("a texture array access chain with %u indices", len - 4);
                    c->sites++; mark[w[i + 2]] |= 1 | 4; mark[w[i + 4]] |= 4;
                    i += len; continue;
                }
            }
        }
        // a site's chain may be used only as an OpLoad's pointer; an OpSampledImage / OpImage / OpCopyObject of a load of one is decorated too
        for (uint32_t k = 1; k < len; k++) {
            uint32_t id = w[i + k];
            if (id >= bound || !(mark[id] & 3) || pf_lit(op, k) || (op == NU_OpLine && k >= 2)) continue;
            if (mark[id] & 1) { if (op != NU_OpLoad || k != 3) NU_FAIL("a texture array access chain used by opcode %u, not a load", op); mark[w[i + 2]] |= 2 | 4; }
            else if (((op == NU_OpSampledImage || op == NU_OpImage || op == NU_OpCopyObject) && k == 3) || (op == NU_OpSampledImage && k == 4)) mark[w[i + 2]] |= 4;   // (4: a pool sampler)
        }
        i += len;
    }
    {
        int ndec = 0;
        for (uint32_t id = 1; id < bound; id++) if ((mark[id] & 4) && !(flag[id] & 2)) ndec++;
        int add_nu = c->sites && !cap_nu, add_si = c->sites && !cap_si, add_ext = c->sites && ver < 0x10500 && !has_ext;
        if (!ndec && !add_nu && !add_si && !add_ext) goto done;   // nothing to do: no site, or a module this has been through
        if (!cap_end) NU_FAIL("no OpCapability");
        size_t dec_at = annot_end ? annot_end : pre_end, extw = (sizeof NU_EXT + 3) / 4;
        if (dec_at < cap_end) dec_at = cap_end;
        if (!(o = malloc((nw + 2 * (size_t)(add_nu + add_si) + (add_ext ? 1 + extw : 0) + 3 * (size_t)ndec) * 4))) NU_FAIL("out of memory");
        size_t n = cap_end;
        memcpy(o, w, cap_end * 4);   // the header and capabilities, then the new capabilities and extension
        if (add_nu) { o[n++] = 2u << 16 | NU_OpCapability; o[n++] = NU_CapShaderNonUniform; }
        if (add_si) { o[n++] = 2u << 16 | NU_OpCapability; o[n++] = NU_CapSampledImageArrayNonUniformIndexing; }
        if (add_ext) { o[n++] = (uint32_t)(1 + extw) << 16 | NU_OpExtension; memset(o + n, 0, extw * 4); memcpy(o + n, NU_EXT, sizeof NU_EXT); n += extw; }
        memcpy(o + n, w + cap_end, (dec_at - cap_end) * 4); n += dec_at - cap_end;   // up to the end of the decorations, then the new ones by id
        for (uint32_t id = 1; id < bound; id++) if ((mark[id] & 4) && !(flag[id] & 2)) { o[n++] = 3u << 16 | NU_OpDecorate; o[n++] = id; o[n++] = NU_DecNonUniform; }
        memcpy(o + n, w + dec_at, (nw - dec_at) * 4); n += nw - dec_at;
        c->decorated = ndec; c->caps = add_nu + add_si; c->ext = add_ext;
        *out_nw = n;
    }
done:
#undef NU_FAIL
    free(flag); free(mark); free(tkind); free(ptee); free(psc); free(vptr); free(dset); free(dbind);
    return o;
}

// vka_spv_no_int64: a module that declares 64-bit integers only to make a physical-storage-buffer pointer from two 32-bit words, for a device without shaderInt64. The translator
// writes such a pointer as %u64 = OpBitcast %ulong %uvec2 (the two words), %p = OpConvertUToPtr %ptr %u64, and declares the Int64 capability for that one type. Qualcomm's
// driver on the Adreno 740 (512.676, Vulkan 1.3.128) has no shaderInt64 and refuses every pipeline of such a module (-13): Kirby and the Forgotten Land - Nintendo Switch 2
// Edition's Star-Crossed World draws, 7,739 modules of its library and 61% of its draws skipped. SPIR-V 1.5 lets OpBitcast make the pointer from the 2-component 32-bit vector
// directly, so the pair becomes %p = OpBitcast %ptr %uvec2, and the 64-bit types, their bitcasts and the capability go. The module moves to SPIR-V 1.5 (from 1.4 on an entry
// point lists every global variable it uses, not only its inputs and outputs: every global variable is added to each entry point's interface; and the BufferBlock decoration
// is gone: a Uniform-class storage buffer becomes a Block in the StorageBuffer class, with every pointer into it). Kirby's 7,739 such modules all come out valid (spirv-val,
// Vulkan 1.3). NULL with *changed 0: nothing to
// do (no Int64, or a 64-bit integer used some other way: the module stays as it is); NULL with err set: a module this does not read
uint32_t *vka_spv_no_int64(const uint32_t *w, size_t nw, size_t *out_nw, int *changed, char *err, size_t errn) {
    enum { OpCapability = 17, CapInt64 = 11, OpConvertUToPtr = 120, OpConstant = 43, OpConstantComposite = 44, SCFunction = 7 };
    *changed = 0; if (err && errn) err[0] = 0;
    if (nw < 5 || w[0] != 0x07230203) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    uint32_t bound = w[3];
    uint8_t *k = calloc(bound, 1);   // 1: a 64-bit integer type; 2: a bitcast to one from a 2 x 32-bit vector; 4: a 2 x 32-bit integer vector type; 8: a global variable
    uint32_t *vtype = calloc(bound, 4), *bc_from = calloc(bound, 4);   // the result type of a value (bitcast operands); a bitcast's operand
    if (!k || !vtype || !bc_from) { free(k); free(vtype); free(bc_from); snprintf(err, errn, "out of memory"); return NULL; }
    int int64 = 0, ok = 1;
    uint8_t *istype = calloc(bound, 1);
    if (!istype) { free(k); free(vtype); free(bc_from); snprintf(err, errn, "out of memory"); return NULL; }
    for (size_t i = 5; i < nw && ok;) {   // pass 1: the types, 64-bit integers, the bitcasts to them, the global variables
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) { snprintf(err, errn, "truncated"); ok = 0; break; }
        const uint32_t *a = w + i + 1;
        if (op >= 19 && op <= 39 && len >= 2 && a[0] < bound) istype[a[0]] = 1;   // OpTypeVoid … OpTypeForwardPointer
        if (op == OpCapability && a[0] == CapInt64) int64 = 1;
        else if (op == OpTypeInt && len >= 4 && a[0] < bound) { if (a[1] == 64) k[a[0]] |= 1; }
        else if (op == OpTypeVector && len >= 4 && a[0] < bound && a[1] < bound) {
            if (k[a[1]] & 1) ok = 0;   // a vector of 64-bit integers: another use
            else if (a[2] == 2) { size_t j; for (j = 5; j < nw; j += w[j] >> 16) { if (!(w[j] >> 16)) { j = nw; break; } if ((w[j] & 0xffff) == OpTypeInt && w[j + 1] == a[1] && w[j + 2] == 32) break; } if (j < nw) k[a[0]] |= 4; }
        }
        else if (op >= 19 && op <= 39) { for (uint32_t x = 1; x < len - 1; x++) if (a[x] < bound && (k[a[x]] & 1)) ok = 0; }   // a struct, pointer, array or function type of one: another use
        else if (op == OpVariable && len >= 4 && a[1] < bound && a[2] != SCFunction) k[a[1]] |= 8;
        else if (op == OpBitcast && len == 4 && a[0] < bound && a[1] < bound && a[2] < bound && (k[a[0]] & 1)) { k[a[1]] |= 2; bc_from[a[1]] = a[2]; }
        if (len >= 3 && a[0] < bound && istype[a[0]] && a[1] < bound) vtype[a[1]] = a[0];   // an instruction with a result type
        i += len;
    }
    for (size_t i = 5; i < nw && ok;) {   // pass 2: any other use of a 64-bit type or of such a bitcast's result
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16; const uint32_t *a = w + i + 1;
        int skip = op == OpName || op == OpDecorate || op == OpMemberDecorate || op == OpEntryPoint || (op >= 19 && op <= 39) || op == OpCapability
                   || (op == OpBitcast && len == 4 && a[1] < bound && (k[a[1]] & 2)) || (op == OpConvertUToPtr && len == 4 && a[2] < bound && (k[a[2]] & 2));
        // (the literal words of the common instructions are not ids: a constant's value, memory operands, indices and the like)
        uint32_t ids = len - 1;
        switch (op) {
        case 3: case 6: case 7: case 8: case 10: case 11: case 14: case 16: case 246: case 247: ids = 0; break;   // Source, MemberName, String, Line, Extension, ExtInstImport, MemoryModel, ExecutionMode, merges
        case OpConstant: case 50: ids = 2; break;   // (Spec)Constant: the type and the result
        case 61: ids = ids < 3 ? ids : 3; break;   // Load: type, result, pointer
        case 82: ids = ids < 4 ? ids : 4; break;   // CompositeInsert: type, result, object, composite
        case 62: ids = ids < 2 ? ids : 2; break;   // Store: pointer, object
        case 81: ids = ids < 3 ? ids : 3; break;   // CompositeExtract: type, result, composite
        case 79: ids = ids < 4 ? ids : 4; break;   // VectorShuffle: type, result, the two vectors
        case 251: ids = ids < 1 ? ids : 1; break;   // Switch: the selector (then literals and labels)
        }
        if (!skip) for (uint32_t x = 0; x < ids; x++) if (a[x] < bound && (k[a[x]] & 3) && !(op == 12 && x == 3)) { ok = 0; break; }   // (ExtInst: its 4th word is the instruction number)
        i += len;
    }
    free(istype);    for (uint32_t x = 0; x < bound && ok; x++) if ((k[x] & 2) && !(bc_from[x] < bound && (k[vtype[bc_from[x]]] & 4))) ok = 0;   // a bitcast from something other than 2 x 32-bit
    if (!int64 || !ok) { free(k); free(vtype); free(bc_from); return NULL; }
    // SPIR-V 1.4 drops the BufferBlock decoration that the translator's storage buffers carry (a Uniform-class block): each becomes Block, its variables and every pointer
    // into them StorageBuffer-class (a StorageBuffer pointer type to the same pointee: the module's own, or a new one declared after the Uniform one)
    enum { OpTypeArray = 28, OpTypeRuntimeArray = 29, OpTypePointer = 32, OpFunctionParameter = 55, OpFunctionCall = 57, OpAccessChain = 65, OpInBoundsAccessChain = 66,
           OpPtrAccessChain = 67, OpInBoundsPtrAccessChain = 70, OpCopyObject = 83, OpSelect = 169, OpPhi = 245, DecBufferBlock = 3, DecBlock = 2, SCUniform = 2, SCStorageBuffer = 12 };
    uint8_t *sb = calloc(bound, 1);   // 1: a BufferBlock struct or an array of one; 2: a pointer into a storage buffer; 4: a Uniform pointer type such a pointer has
    uint32_t *pt_sc = calloc(bound, 4), *pt_to = calloc(bound, 4), *sbty = calloc(bound, 4), nbound = bound;   // a pointer type's class and pointee; its StorageBuffer twin
    if (!sb || !pt_sc || !pt_to || !sbty) { free(sb); free(pt_sc); free(pt_to); free(sbty); free(k); free(vtype); free(bc_from); snprintf(err, errn, "out of memory"); return NULL; }
    for (size_t i = 5; i < nw && ok; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16; const uint32_t *a = w + i + 1;
        if (op == OpDecorate && len >= 3 && a[1] == DecBufferBlock && a[0] < bound) sb[a[0]] |= 1;
        else if ((op == OpTypeArray || op == OpTypeRuntimeArray) && len >= 3 && a[0] < bound && a[1] < bound && (sb[a[1]] & 1)) sb[a[0]] |= 1;
        else if (op == OpTypePointer && len == 4 && a[0] < bound) { pt_sc[a[0]] = a[1]; pt_to[a[0]] = a[2]; }
        else if (op == OpVariable && len >= 4 && a[0] < bound && a[1] < bound && a[2] == SCUniform && pt_to[a[0]] < bound && (sb[pt_to[a[0]]] & 1)) { sb[a[1]] |= 2; sb[a[0]] |= 4; }
        else if ((op == OpAccessChain || op == OpInBoundsAccessChain || op == OpPtrAccessChain || op == OpInBoundsPtrAccessChain || op == OpCopyObject) && len >= 4 && a[0] < bound
                 && a[1] < bound && a[2] < bound && (sb[a[2]] & 2)) { if (pt_sc[a[0]] != SCUniform) ok = 0; sb[a[1]] |= 2; sb[a[0]] |= 4; }
        else if (op == OpFunctionParameter && len >= 3 && a[0] < bound && pt_sc[a[0]] == SCUniform) ok = 0;   // (a pointer passed to a function: not rewritten)
        else if ((op == OpPhi || op == OpSelect || op == OpFunctionCall) && len >= 3) { for (uint32_t x = 2; x < len - 1; x++) if (a[x] < bound && (sb[a[x]] & 2)) ok = 0; }
    }
    for (uint32_t t = 0; t < bound && ok; t++) {   // each Uniform pointer type a storage-buffer pointer has: its StorageBuffer twin
        if (!(sb[t] & 4)) continue;
        for (uint32_t u = 0; u < bound && !sbty[t]; u++) if (pt_sc[u] == SCStorageBuffer && pt_to[u] == pt_to[t]) sbty[t] = u;
        if (!sbty[t]) sbty[t] = nbound++;
    }
    if (!ok) { snprintf(err, errn, "a storage-buffer pointer passed to a function, selected or merged"); free(sb); free(pt_sc); free(pt_to); free(sbty); free(k); free(vtype); free(bc_from); return NULL; }
    vec_t o = {0};
    int good = put_n(&o, w, 5);
    if (good && o.w[1] < 0x10500) o.w[1] = 0x10500;
    if (good) o.w[3] = nbound;
    for (size_t i = 5; i < nw && good;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16; const uint32_t *a = w + i + 1;
        if (op == OpDecorate && len >= 3 && a[1] == DecBufferBlock) { good = put_n(&o, w + i, len); if (good) o.w[o.n - len + 2] = DecBlock; i += len; continue; }
        if (op == OpTypePointer && len == 4 && a[0] < bound && (sb[a[0]] & 4) && sbty[a[0]] >= bound) {   // a new StorageBuffer twin after the Uniform type
            good = put_n(&o, w + i, len) && put(&o, 4u << 16 | OpTypePointer) && put(&o, sbty[a[0]]) && put(&o, SCStorageBuffer) && put(&o, a[2]); i += len; continue; }
        if (op == OpVariable && len >= 4 && a[1] < bound && (sb[a[1]] & 2)) { good = put_n(&o, w + i, len); if (good) { o.w[o.n - len + 1] = sbty[a[0]]; o.w[o.n - len + 3] = SCStorageBuffer; } i += len; continue; }
        if ((op == OpAccessChain || op == OpInBoundsAccessChain || op == OpPtrAccessChain || op == OpInBoundsPtrAccessChain || op == OpCopyObject) && len >= 4 && a[1] < bound && (sb[a[1]] & 2)) {
            good = put_n(&o, w + i, len); if (good) o.w[o.n - len + 1] = sbty[a[0]]; i += len; continue; }
        if (op == OpCapability && a[0] == CapInt64) { i += len; continue; }
        if ((op == OpTypeInt && (k[a[0]] & 1)) || (op == OpBitcast && len == 4 && (k[a[1]] & 2))) { i += len; continue; }
        if ((op == OpName || op == OpDecorate) && len >= 2 && a[0] < bound && (k[a[0]] & 3)) { i += len; continue; }
        if (op == OpConvertUToPtr && len == 4 && (k[a[2]] & 2)) { good = put(&o, 4u << 16 | OpBitcast) && put(&o, a[0]) && put(&o, a[1]) && put(&o, bc_from[a[2]]); i += len; continue; }
        if (op == OpEntryPoint && len >= 4) {
            uint32_t s = 2; while (s < len - 1 && (a[s] >> 24)) s++; s++;   // past the name's last word (its last byte is 0)
            size_t at = o.n; good = put_n(&o, w + i, len);
            for (uint32_t g = 0; g < bound && good; g++) {
                if (!(k[g] & 8)) continue;
                int listed = 0; for (uint32_t x = s; x < len - 1; x++) if (a[x] == g) listed = 1;
                if (!listed) good = put(&o, g);
            }
            if (good) o.w[at] = (uint32_t)(o.n - at) << 16 | OpEntryPoint;
            i += len; continue;
        }
        good = put_n(&o, w + i, len); i += len;
    }
    free(k); free(vtype); free(bc_from); free(sb); free(pt_sc); free(pt_to); free(sbty);
    if (!good) { free(o.w); snprintf(err, errn, "out of memory"); return NULL; }
    *changed = 1; *out_nw = o.n; return o.w;
}
int vka_spv_declares_int64(const uint32_t *w, size_t nw) {   // 1 = OpCapability Int64
    if (nw < 5 || w[0] != 0x07230203) return 0;
    for (size_t i = 5; i < nw;) { uint32_t op = w[i] & 0xffff, len = w[i] >> 16; if (!len) return 0; if (op == 17 && len >= 2 && w[i + 1] == 11) return 1; if (op == 54) return 0; i += len; }   // (capabilities come first; stops at the first function)
    return 0;
}

// vka_spv_gmem_direct: the raw lookups' fine hint word given the page map's entry (Alpine, build 447; vka_gmem.h vka_gmem_direct).
// The library's lookups (vk_android_spv.py: cache_raw_loads' cold path, replay_raw_loads' learn, fine_hint_helpers' helpers) read word 7 of entry (fch & 8191),
// fch = (hi << 15) | (lo >> 17), the address's 128 KiB chunk, as two entry indices (bits 0-12, 13-25), and take the first whose entry holds the address (start and end
// checked), else the 2 MiB hint and the 13-step search. Each such load (table[(fch & 8191) * 8 + 7], through casts; the table chain's base the variable the load reads) is
// followed by: the page map's header (table words VKA_GMEM_DIRECT_WORD + 0..2: the first window, the windows, the page shift), the address's page
// ((hi - first) << (32 - shift) | lo >> shift, when hi - first < windows), its 16-bit entry, and a result of (entry | first way << 13) when the entry is not 0, else the
// word as loaded. The lookups' own check still decides, so a page shared by two pools (the map keeps the first) or a stale index takes the old path.
// The host binds the table with the map past it whenever this runs (vka_draw.c gmem_map, DM_VK_GMEM_DIRECT, read once for both)
uint32_t *vka_spv_gmem_direct(const uint32_t *w, size_t nw, size_t *out_nw, int *sites, char *err, size_t errn) {
    enum { OpTypeBool_ = 20, OpISub_ = 130, OpULessThan_ = 176, OpINotEqual_ = 171, OpSelect_ = 169, OpShr_ = 194, OpShl_ = 196, OpOr_ = 197, OpAnd_ = 199, OpParam_ = 55 };
    *sites = 0; err[0] = 0;
    if (nw < 5 || w[0] != 0x07230203) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    uint32_t bound = w[3];
    uint32_t *A = calloc((size_t)bound * 6, 4); vec_t o = {0};
    if (!A) { snprintf(err, errn, "out of memory"); return NULL; }
    uint32_t *is32 = A, *cv = A + bound, *def = A + 2 * (size_t)bound, *vsc = A + 3 * (size_t)bound, *ptr_sc = A + 4 * (size_t)bound, *rty = A + 5 * (size_t)bound;   // cv: 1 + const value (bit 31 kept apart: cvf)
    uint8_t *cvf = calloc(bound, 1); size_t *site = NULL; int ns = 0, cap = 0;
    if (!cvf) { free(A); snprintf(err, errn, "out of memory"); return NULL; }
    uint32_t u32 = 0, bty = 0; size_t first_fn = nw;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) { snprintf(err, errn, "bad instruction at word %zu", i); goto fail; }
        if (op == OpTypeInt && len >= 4 && w[i + 1] < bound && w[i + 2] == 32) { is32[w[i + 1]] = 1 + w[i + 3]; if (!w[i + 3] && !u32) u32 = w[i + 1]; }
        else if (op == OpTypeBool_ && len >= 2 && !bty) bty = w[i + 1];
        else if (op == GOpConstant && len == 4 && w[i + 1] < bound && w[i + 2] < bound && is32[w[i + 1]]) { cv[w[i + 2]] = w[i + 3]; cvf[w[i + 2]] = 1; }
        else if (op == OpTypePointer && len >= 4 && w[i + 1] < bound) ptr_sc[w[i + 1]] = 1 + w[i + 2];
        else if (op == OpVariable && len >= 4 && w[i + 2] < bound && w[i + 1] < bound) vsc[w[i + 2]] = 1 + w[i + 3];
        else if (op == OpFunction && first_fn == nw) first_fn = i;
        if (i >= first_fn && len >= 3 && op != OpFunction && op != GOpLabel && !no_result(op) && w[i + 2] < bound) { def[w[i + 2]] = (uint32_t)i; rty[w[i + 2]] = w[i + 1]; }
        if (i >= first_fn && op == OpParam_ && len >= 3 && w[i + 2] < bound) { def[w[i + 2]] = (uint32_t)i; rty[w[i + 2]] = w[i + 1]; }
        i += len;
    }
    if (first_fn == nw || !u32) goto none;
#define DOP(v) ((v) < bound && def[v] ? (w[def[v]] & 0xffff) : 0)
#define DLEN(v) ((v) < bound && def[v] ? (w[def[v]] >> 16) : 0)
#define DARG(v, k) (w[def[v] + 3 + (k)])
#define ISK(v, k) ((v) < bound && cvf[v] && cv[v] == (uint32_t)(k))
    // through bit-casts and copies
    #define STRIP(v) do { while (((DOP(v) == OpBitcast) || DOP(v) == GOpCopyObject) && DLEN(v) == 4) (v) = DARG(v, 0); } while (0)
    for (size_t i = first_fn; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (op != OpLoad || len < 4 || w[i + 3] >= bound || !is32[w[i + 1]]) continue;
        uint32_t ac = w[i + 3];
        if ((DOP(ac) != OpAccessChain && DOP(ac) != OpInBoundsAccessChain) || DLEN(ac) != 6) continue;
        uint32_t T = DARG(ac, 0), c0 = DARG(ac, 1), ix = DARG(ac, 2);
        if (T >= bound || !vsc[T] || (vsc[T] - 1 != GSCUniform && vsc[T] - 1 != GSCStorageBuffer) || !ISK(c0, 0)) continue;
        STRIP(ix); if (DOP(ix) != GOpIAdd || DLEN(ix) != 5) continue;
        uint32_t x = ISK(DARG(ix, 1), 7) ? DARG(ix, 0) : ISK(DARG(ix, 0), 7) ? DARG(ix, 1) : 0; if (!x) continue;
        STRIP(x); uint32_t y = 0;
        if (DOP(x) == GOpIMul && DLEN(x) == 5) y = ISK(DARG(x, 1), 8) ? DARG(x, 0) : ISK(DARG(x, 0), 8) ? DARG(x, 1) : 0;
        else if (DOP(x) == OpShl_ && DLEN(x) == 5 && ISK(DARG(x, 1), 3)) y = DARG(x, 0);
        if (!y) continue;
        STRIP(y); if (DOP(y) != OpAnd_ || DLEN(y) != 5) continue;
        uint32_t f = ISK(DARG(y, 1), 8191) ? DARG(y, 0) : ISK(DARG(y, 0), 8191) ? DARG(y, 1) : 0; if (!f) continue;
        STRIP(f); if (DOP(f) != OpOr_ || DLEN(f) != 5) continue;
        uint32_t s1 = DARG(f, 0), s2 = DARG(f, 1); STRIP(s1); STRIP(s2);
        if (DOP(s1) != OpShl_) { uint32_t t = s1; s1 = s2; s2 = t; }
        if (DOP(s1) != OpShl_ || DLEN(s1) != 5 || !ISK(DARG(s1, 1), 32 - 17) || DOP(s2) != OpShr_ || DLEN(s2) != 5 || !ISK(DARG(s2, 1), 17)) continue;
        uint32_t H = DARG(s1, 0), L = DARG(s2, 0);
        if (H >= bound || L >= bound || !rty[H] || !rty[L] || !is32[rty[H]] || !is32[rty[L]] || !rty[ix] || !is32[rty[ix]]) continue;
        if (ns == cap) { cap = cap ? 2 * cap : 16; size_t *ps = realloc(site, cap * sizeof *ps); if (!ps) goto oom; site = ps; }
        site[ns++] = i;
    }
    if (!ns) goto none;
    // Output: the header, the globals and the new type / constants before the first function, the body with each site's load followed by the page map's lookup
    uint32_t nb = bound;
    uint32_t B = bty ? bty : nb++;
    enum { NK = 11 }; const uint32_t kv[NK] = {0, 1, 4, 13, 32, 8191, VKA_GMEM_DIRECT_WORD, VKA_GMEM_DIRECT_WORD + 1, VKA_GMEM_DIRECT_WORD + 2, VKA_GMEM_DIRECT_WORD + VKA_GMEM_DIRECT_HEAD, 0xffff};
    uint32_t K[NK]; for (int k = 0; k < NK; k++) K[k] = nb++;
    enum { K0, K1, K4, K13, K32, K8191, KH0, KH1, KH2, KMAP, KFFFF };
    if (!put_n(&o, w, 5)) goto oom;
    for (size_t i = 5; i < first_fn; i += w[i] >> 16) if (!put_n(&o, w + i, w[i] >> 16)) goto oom;
    if (!bty) { uint32_t t[] = {2u << 16 | OpTypeBool_, B}; if (!put_n(&o, t, 2)) goto oom; }
    for (int k = 0; k < NK; k++) { uint32_t c[] = {4u << 16 | GOpConstant, u32, K[k], kv[k]}; if (!put_n(&o, c, 4)) goto oom; }
    int si = 0;
#define EMIT(...) do { uint32_t e_[] = {__VA_ARGS__}; if (!put_n(&o, e_, sizeof e_ / 4)) goto oom; } while (0)
#define TOU(dst, v, ty) do { if ((ty) == u32) (dst) = (v); else { (dst) = nb++; EMIT(4u << 16 | OpBitcast, u32, (dst), (v)); } } while (0)
    for (size_t i = first_fn; i < nw;) {
        uint32_t len = w[i] >> 16;
        if (si < ns && site[si] == i) {
            si++;
            uint32_t rt = w[i + 1], r = w[i + 2], ac = w[i + 3], acty = rty[ac], T = DARG(ac, 0), c0 = DARG(ac, 1), ity = rty[DARG(ac, 2)];
            uint32_t ix = DARG(ac, 2); STRIP(ix);
            uint32_t xx = ISK(DARG(ix, 1), 7) ? DARG(ix, 0) : DARG(ix, 1); STRIP(xx);
            uint32_t yy = DOP(xx) == GOpIMul ? (ISK(DARG(xx, 1), 8) ? DARG(xx, 0) : DARG(xx, 1)) : DARG(xx, 0); STRIP(yy);
            uint32_t ff = ISK(DARG(yy, 1), 8191) ? DARG(yy, 0) : DARG(yy, 1); STRIP(ff);
            uint32_t s1 = DARG(ff, 0), s2 = DARG(ff, 1); STRIP(s1); STRIP(s2); if (DOP(s1) != OpShl_) { uint32_t t = s1; s1 = s2; s2 = t; }
            uint32_t H = DARG(s1, 0), L = DARG(s2, 0), hu, lu;
            TOU(hu, H, rty[H]); TOU(lu, L, rty[L]);
            uint32_t hw[3];
            for (int k = 0; k < 3; k++) {   // the header's words
                uint32_t xi = K[KH0 + k];
                if (ity != u32) { uint32_t c = nb++; EMIT(4u << 16 | OpBitcast, ity, c, xi); xi = c; }
                uint32_t a = nb++, l = nb++; EMIT(6u << 16 | OpAccessChain, acty, a, T, c0, xi); EMIT(4u << 16 | OpLoad, rt, l, a); TOU(hw[k], l, rt);
            }
            uint32_t rel = nb++, inw = nb++, s32 = nb++, a1 = nb++, a2 = nb++, pg = nb++, pg0 = nb++, hp = nb++, wi = nb++;
            EMIT(5u << 16 | OpISub_, u32, rel, hu, hw[0]); EMIT(5u << 16 | OpULessThan_, B, inw, rel, hw[1]);
            EMIT(5u << 16 | OpISub_, u32, s32, K[K32], hw[2]); EMIT(5u << 16 | OpShl_, u32, a1, rel, s32); EMIT(5u << 16 | OpShr_, u32, a2, lu, hw[2]);
            EMIT(5u << 16 | OpOr_, u32, pg, a1, a2); EMIT(6u << 16 | OpSelect_, u32, pg0, inw, pg, K[K0]);
            EMIT(5u << 16 | OpShr_, u32, hp, pg0, K[K1]); EMIT(5u << 16 | GOpIAdd, u32, wi, K[KMAP], hp);
            uint32_t wix = wi; if (ity != u32) { wix = nb++; EMIT(4u << 16 | OpBitcast, ity, wix, wi); }
            uint32_t ma = nb++, ml = nb++, mw; EMIT(6u << 16 | OpAccessChain, acty, ma, T, c0, wix); EMIT(4u << 16 | OpLoad, rt, ml, ma); TOU(mw, ml, rt);
            uint32_t odd = nb++, sb = nb++, me = nb++, e = nb++, e0 = nb++;
            EMIT(5u << 16 | OpAnd_, u32, odd, pg0, K[K1]); EMIT(5u << 16 | OpShl_, u32, sb, odd, K[K4]);
            EMIT(5u << 16 | OpShr_, u32, me, mw, sb); EMIT(5u << 16 | OpAnd_, u32, e, me, K[K8191]); EMIT(6u << 16 | OpSelect_, u32, e0, inw, e, K[K0]);
            // the word itself, under a new id; then the word the lookup reads, under the old one
            uint32_t r2 = nb++; EMIT(4u << 16 | OpLoad, rt, r2, ac);
            uint32_t ou; TOU(ou, r2, rt);
            uint32_t oa = nb++, ob = nb++, nwd = nb++, hz = nb++;
            EMIT(5u << 16 | OpAnd_, u32, oa, ou, K[K8191]); EMIT(5u << 16 | OpShl_, u32, ob, oa, K[K13]); EMIT(5u << 16 | OpOr_, u32, nwd, e0, ob);
            EMIT(5u << 16 | OpINotEqual_, B, hz, e0, K[K0]);
            if (rt == u32) EMIT(6u << 16 | OpSelect_, u32, r, hz, nwd, ou);
            else { uint32_t sl = nb++; EMIT(6u << 16 | OpSelect_, u32, sl, hz, nwd, ou); EMIT(4u << 16 | OpBitcast, rt, r, sl); }
            (*sites)++;
        } else if (!put_n(&o, w + i, len)) goto oom;
        i += len;
    }
#undef EMIT
#undef TOU
#undef STRIP
#undef DOP
#undef DLEN
#undef DARG
#undef ISK
    o.w[3] = nb; free(A); free(cvf); free(site); *out_nw = o.n; return o.w;
oom: snprintf(err, errn, "out of memory");
fail: free(A); free(cvf); free(site); free(o.w); return NULL;
none: free(A); free(cvf); free(site); free(o.w); *sites = 0; err[0] = 0; return NULL;
}

// vka_spv_half_bcast: the translator's shuffles of a lane of the invocation's own 32-lane half, OpGroupNonUniformShuffle(x, (lane & ~31) | k) with a constant k (or
// (lane & ~31) itself, k = 0), as two broadcasts and a select: Broadcast(x, k) for the low half, Broadcast(x, k | 32) for the high one, picked by (lane & ~31) & 32.
// Turnip has no shuffle of an arbitrary lane: ir3 makes each OpGroupNonUniformShuffle a loop of rotates, one pass per distinct (index - lane) in the subgroup, and an
// index of (lane & ~31) | k differs from the lane by 32 values, so each such shuffle took 32 passes of a read, a rotate and a vote. Ocarina of Time's foliage task shaders
// (99280b7b8aae78df, f75708d176bb6591: 32 of them a pass, the translator's max over the half's lanes, 32 shuffles of k = 0..31) spent about 0.98 ms a dispatch in them
// however few workgroups ran (AYN Thor Max, Turnip, build 468's ISA, 2026-12-01). A broadcast of a constant lane is one read of that lane (ir3 read_invocation_cond).
// Right where the subgroup is 32 or 64 lanes (a 32-lane one never selects the high half); not for 128 (the caller's check). x scalar, or a vector in SPIR-V 1.4 and
// later (a select with a scalar condition). Adds OpCapability GroupNonUniformBallot when missing. NULL with err empty: nothing to rewrite
uint32_t *vka_spv_half_bcast(const uint32_t *w, size_t nw, size_t *out_nw, int *sites, char *err, size_t errn) {
    enum { OpCapability_ = 17, OpDecorate_ = 71, OpTypeBool_ = 20, OpTypeFloat_ = 22, OpTypeVector_ = 23, OpINotEqual_ = 171, OpSelect_ = 169, OpOr_ = 197, OpAnd_ = 199,
           OpGNUBroadcast_ = 337, OpGNUShuffle_ = 345, CapBallot = 64, BuiltIn_ = 11, BuiltInSubgroupLocalInvocationId = 41 };
    *sites = 0; err[0] = 0;
    if (nw < 5 || w[0] != 0x07230203) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    uint32_t bound = w[3], ver = w[1];
    uint32_t *A = calloc((size_t)bound * 4, 4); uint8_t *F = calloc(bound, 1); vec_t o = {0}; size_t *site = NULL; uint32_t *sk = NULL; int ns = 0, cap = 0;
    if (!A || !F) { free(A); free(F); snprintf(err, errn, "out of memory"); return NULL; }
    uint32_t *is32 = A, *cv = A + bound, *def = A + 2 * (size_t)bound, *rty = A + 3 * (size_t)bound;   // F: bit 0 a 32-bit constant, 1 the lane id variable, 2 a scalar type, 3 a vector type
    uint32_t u32 = 0, bty = 0; int has_ballot = 0; size_t first_fn = nw;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) { snprintf(err, errn, "bad instruction at word %zu", i); goto fail; }
        if (op == OpCapability_ && len >= 2 && w[i + 1] == CapBallot) has_ballot = 1;
        else if (op == OpDecorate_ && len >= 4 && w[i + 2] == BuiltIn_ && w[i + 3] == BuiltInSubgroupLocalInvocationId && w[i + 1] < bound) F[w[i + 1]] |= 2;
        else if (op == OpTypeInt && len >= 4 && w[i + 1] < bound) { if (w[i + 2] == 32) is32[w[i + 1]] = 1; F[w[i + 1]] |= 4; if (w[i + 2] == 32 && !w[i + 3] && !u32) u32 = w[i + 1]; }
        else if ((op == OpTypeFloat_ || op == OpTypeBool_) && len >= 2 && w[i + 1] < bound) { F[w[i + 1]] |= 4; if (op == OpTypeBool_ && !bty) bty = w[i + 1]; }
        else if (op == OpTypeVector_ && len >= 4 && w[i + 1] < bound) F[w[i + 1]] |= 8;
        else if (op == GOpConstant && len == 4 && w[i + 1] < bound && w[i + 2] < bound && is32[w[i + 1]]) { cv[w[i + 2]] = w[i + 3]; F[w[i + 2]] |= 1; }
        else if (op == OpFunction && first_fn == nw) first_fn = i;
        if (i >= first_fn && len >= 3 && op != OpFunction && op != GOpLabel && !no_result(op) && w[i + 2] < bound) { def[w[i + 2]] = (uint32_t)i; rty[w[i + 2]] = w[i + 1]; }
        i += len;
    }
    if (first_fn == nw || !u32) goto none;
#define DOP(v) ((v) < bound && def[v] ? (w[def[v]] & 0xffff) : 0)
#define DLEN(v) ((v) < bound && def[v] ? (w[def[v]] >> 16) : 0)
#define DARG(v, k) (w[def[v] + 3 + (k)])
#define ISK(v) ((v) < bound && (F[v] & 1))
    #define STRIP(v) do { while ((DOP(v) == OpBitcast || DOP(v) == GOpCopyObject) && DLEN(v) == 4) (v) = DARG(v, 0); } while (0)
    for (size_t i = first_fn; i < nw; i += w[i] >> 16) {
        if ((w[i] & 0xffff) != OpGNUShuffle_ || (w[i] >> 16) != 6) continue;
        uint32_t rt = w[i + 1], id = w[i + 5], k = 0, base = 0;
        if (rt >= bound || !((F[rt] & 4) || ((F[rt] & 8) && ver >= 0x00010400))) continue;
        STRIP(id);
        for (int t = 0; t < 2 && !base; t++) {   // (lane & ~31), or (lane & ~31) | k / + k
            uint32_t v = id;
            if (t == 1) {
                if ((DOP(v) != OpOr_ && DOP(v) != GOpIAdd) || DLEN(v) != 5) break;
                uint32_t a = DARG(v, 0), b = DARG(v, 1);
                if (ISK(b) && cv[b] < 32) { k = cv[b]; v = a; } else if (ISK(a) && cv[a] < 32) { k = cv[a]; v = b; } else break;
                STRIP(v);
            }
            if (DOP(v) != OpAnd_ || DLEN(v) != 5) continue;
            uint32_t a = DARG(v, 0), b = DARG(v, 1), l = ISK(b) && cv[b] == 0xffffffe0u ? a : ISK(a) && cv[a] == 0xffffffe0u ? b : 0;
            if (!l) continue;
            STRIP(l);
            if (DOP(l) == OpLoad && DLEN(l) >= 4 && DARG(l, 0) < bound && (F[DARG(l, 0)] & 2)) base = v;
        }
        if (!base || !rty[base] || !is32[rty[base]]) continue;
        if (ns == cap) { cap = cap ? 2 * cap : 32; size_t *p = realloc(site, cap * sizeof *p); uint32_t *q = realloc(sk, cap * sizeof *q); if (p) site = p; if (q) sk = q; if (!p || !q) goto oom; }
        site[ns] = i; sk[ns++] = k;   // (the base found again below)
    }
    if (!ns) goto none;
    uint32_t nb = bound, B = bty ? bty : nb++, K[64];
    for (int k = 0; k < 64; k++) K[k] = nb++;
    if (!put_n(&o, w, 5)) goto oom;
    if (!has_ballot) { uint32_t c[] = {2u << 16 | OpCapability_, CapBallot}; if (!put_n(&o, c, 2)) goto oom; }
    for (size_t i = 5; i < first_fn; i += w[i] >> 16) if (!put_n(&o, w + i, w[i] >> 16)) goto oom;
    if (!bty) { uint32_t t[] = {2u << 16 | OpTypeBool_, B}; if (!put_n(&o, t, 2)) goto oom; }
    for (int k = 0; k < 64; k++) { uint32_t c[] = {4u << 16 | GOpConstant, u32, K[k], (uint32_t)k}; if (!put_n(&o, c, 4)) goto oom; }
#define EMIT(...) do { uint32_t e_[] = {__VA_ARGS__}; if (!put_n(&o, e_, sizeof e_ / 4)) goto oom; } while (0)
    int si = 0;
    for (size_t i = first_fn; i < nw;) {
        uint32_t len = w[i] >> 16;
        if (si < ns && site[si] == i) {
            uint32_t rt = w[i + 1], r = w[i + 2], scope = w[i + 3], val = w[i + 4], id = w[i + 5], k = sk[si++];
            STRIP(id);
            uint32_t base = id;
            if (DOP(base) != OpAnd_) { uint32_t a = DARG(base, 0), b = DARG(base, 1); base = ISK(b) && cv[b] == k ? a : b; STRIP(base); }
            uint32_t bu = base; if (rty[base] != u32) { bu = nb++; EMIT(4u << 16 | OpBitcast, u32, bu, base); }
            uint32_t ba = nb++, hi = nb++, b0 = nb++, b1 = nb++;
            EMIT(5u << 16 | OpAnd_, u32, ba, bu, K[32]); EMIT(5u << 16 | OpINotEqual_, B, hi, ba, K[0]);
            EMIT(6u << 16 | OpGNUBroadcast_, rt, b0, scope, val, K[k]); EMIT(6u << 16 | OpGNUBroadcast_, rt, b1, scope, val, K[k | 32]);
            EMIT(6u << 16 | OpSelect_, rt, r, hi, b1, b0);
            (*sites)++;
        } else if (!put_n(&o, w + i, len)) goto oom;
        i += len;
    }
#undef EMIT
#undef STRIP
#undef DOP
#undef DLEN
#undef DARG
#undef ISK
    o.w[3] = nb; free(A); free(F); free(site); free(sk); *out_nw = o.n; return o.w;
oom: snprintf(err, errn, "out of memory");
fail: free(A); free(F); free(site); free(sk); free(o.w); return NULL;
none: free(A); free(F); free(site); free(sk); free(o.w); *sites = 0; err[0] = 0; return NULL;
}

// vka_spv_rawload: the 16-byte raw global memory loads of a shader read through the pool table entry kept last (docs/reference/shaders.md, Raw global memory loads one
// block each on Turnip). The translator reads guest memory at an address the shader loaded from memory through a helper H(lo, hi): it finds the pool that holds the 64-bit
// address in the pool table (a uniform or storage buffer of 8-word entries: start, end and delta as lo / hi pairs, a 2 MiB chunk hint, a spare word; entry 0's words 6
// and 7 the sink's address), adds that entry's delta and loads through a physical pointer. vk_android_spv.py cache_raw_loads rewrites the helpers of one word at build
// time; those of 16 bytes (a uvec4 load: words 1..3 stored to a Private array, word 0 returned) were left, and Mesa Turnip inlines each of their calls (61 in Ocarina of
// Time's vertex shader b1f06157308e3b22) with its branches and its 13-step search loop, and its register allocator spills around every block.
// Mode 1 adds G(lo, hi), which every call of H now calls: six Private words K0..K5 hold the start, end and delta of the entry H chose last (at first an empty entry:
// start ~0, end 0); when the address lies in it G loads through its delta at once (no table read, one likely-taken branch), else it calls H and copies the entry H chose
// (H's index variable L: table words 8L .. 8L+5) into K. Why this gives H's words exactly: H's own first decision is "the entry chosen last holds the address" (start <= a <
// end on entry L), and then it stores L unchanged, loads through that entry's delta and writes the same Private words. K0..K5 are exactly that entry's six words, refreshed
// after every call of H, which is the only place L changes (a module where anything else touches L, or writes the table, is refused), and H is now called only from G's
// cold path. Keep the original module if there is no matching helper or the rewrite cannot preserve its semantics.
enum { RL_SCFunction = 7, RL_CompositeExtract = 81, RL_IMul = 132, RL_LogicalOr = 166, RL_LogicalAnd = 167, RL_UGreaterThan = 172, RL_UGreaterThanEqual = 174,
       RL_ULessThan = 176, RL_BitwiseAnd = 199, RL_EmitVertex = 218, RL_EndStreamPrimitive = 221, RL_ControlBarrier = 224, RL_MemoryBarrier = 225, RL_AtomicLoad = 227,
       RL_AtomicXor = 242, RL_MAXST = 4, RL_MAXMEM = 4, RL_MAXPRIV = 32, RL_MAXEXT = 16, RL_MAXCAST = 8 };
enum { RLC_ONES = 9, RLC_N };   // the uint constants G uses: 0..8 at their value, then 0xffffffff
#define RLI(n, op) ((uint32_t)(n) << 16 | (uint32_t)(op))
#define RE(...) do { uint32_t x_[] = {__VA_ARGS__}; if (!put_n(o, x_, sizeof x_ / 4)) return 0; } while (0)
typedef struct { const uint32_t *w; size_t nw, first_fn; uint32_t bound, *at; } rl_mod;   // at[id]: the word where id is defined (0: nowhere)
typedef struct {   // the wide helper's facts: its function, types, physical pointer type and load, table, index variable, Private words and returned component
    uint32_t fn, ftype, ret, pt[2], pptr, vty, mem[RL_MAXMEM], nmem, tb, tp, c0, l, lptr, a, nst, st_t[RL_MAXST], st_j[RL_MAXST], st_k[RL_MAXST], r;
} rl_helper;
typedef struct { uint32_t t_bool, u32, v2, u64, c[RLC_N], k[6]; } rl_ids;
static uint32_t rl_w(const rl_mod *m, uint32_t id, uint32_t k) {   // word k of the instruction that defines id; 0 when there is none, or it is shorter
    if (id >= m->bound || !m->at[id]) return 0;
    const uint32_t *in = m->w + m->at[id]; return k < (in[0] >> 16) ? in[k] : 0;
}
static uint32_t rl_op(const rl_mod *m, uint32_t id) { return rl_w(m, id, 0) & 0xffff; }
static int rl_i32(const rl_mod *m, uint32_t t) { return rl_op(m, t) == OpTypeInt && rl_w(m, t, 2) == 32; }
static int rl_u32(const rl_mod *m, uint32_t t) { return rl_i32(m, t) && rl_w(m, t, 3) == 0; }
static int rl_v4u(const rl_mod *m, uint32_t t) { return rl_op(m, t) == OpTypeVector && rl_w(m, t, 3) == 4 && rl_u32(m, rl_w(m, t, 2)); }
static uint32_t rl_gvar(const rl_mod *m, uint32_t v) { return rl_op(m, v) == OpVariable && m->at[v] < m->first_fn ? rl_w(m, v, 3) : ~0u; }   // a module-level variable's storage class
static uint32_t rl_pointee(const rl_mod *m, uint32_t pt, uint32_t sc) { return rl_op(m, pt) == OpTypePointer && rl_w(m, pt, 2) == sc ? rl_w(m, pt, 3) : 0; }
static int rl_uses(const uint32_t *in, uint32_t id) {   // how many of a function body instruction's id operands are id
    uint32_t op = in[0] & 0xffff, len = in[0] >> 16, n = 0;
    for (uint32_t k = op == OpVariable ? 4 : no_result(op) ? 1 : 3; k < len; k++) n += in[k] == id && !pf_lit(op, k);
    return (int)n;
}
static uint32_t rl_params(const rl_mod *m, size_t a, size_t e, uint32_t pt[2], size_t *body) {   // a function's parameter count, the first two's types, where its body starts
    const uint32_t *w = m->w; size_t b = a + (w[a] >> 16); uint32_t np = 0;
    for (; b < e && (w[b] & 0xffff) == OpFunctionParameter; b += w[b] >> 16) { if (np < 2) pt[np] = (w[b] >> 16) >= 3 ? w[b + 1] : 0; np++; }
    *body = b; return np;
}
#define RFAIL(...) do { int k_ = snprintf(err, errn, "wide raw load helper %u: ", h->fn); if (k_ > 0 && (size_t)k_ < errn) snprintf(err + k_, errn - (size_t)k_, __VA_ARGS__); return -1; } while (0)
// The function [a, e) as the wide helper: 0 not one (no physical uvec4 pointer, or not int (int, int)), 1 it is (h filled), -1 it looks like one and is refused (err)
static int rl_analyse(const rl_mod *m, size_t a, size_t e, rl_helper *h, char *err, size_t errn) {
    const uint32_t *w = m->w; int cand = 0, ncu = 0, nuse = 0, nch = 0, nret = 0; size_t body, cu = 0, ld = 0;
    for (size_t i = a; i < e; i += w[i] >> 16)
        if ((w[i] & 0xffff) == OpConvertUToPtr && (w[i] >> 16) >= 4 && rl_v4u(m, rl_pointee(m, w[i + 1], SCPhysicalStorageBuffer))) cand = 1;
    if (!cand || (w[a] >> 16) < 5) return 0;
    memset(h, 0, sizeof *h); h->fn = w[a + 2]; h->ret = w[a + 1]; h->ftype = w[a + 4];
    // 1: int H(int lo, int hi), 32-bit, either signedness
    if (rl_params(m, a, e, h->pt, &body) != 2 || !rl_i32(m, h->ret) || !rl_i32(m, h->pt[0]) || !rl_i32(m, h->pt[1])) return 0;
    // 2: one physical pointer, to a uvec4, read by one load (its memory operands kept for G's loads)
    for (size_t i = a; i < e; i += w[i] >> 16) if ((w[i] & 0xffff) == OpConvertUToPtr) { ncu++; cu = i; }
    if (ncu != 1 || (w[cu] >> 16) < 4) RFAIL("%d physical pointers", ncu);
    h->pptr = w[cu + 1]; uint32_t ptr = w[cu + 2];
    for (size_t i = body; i < e; i += w[i] >> 16) { int u = rl_uses(w + i, ptr); if (u) { nuse += u; ld = i; } }
    if (nuse != 1 || (w[ld] & 0xffff) != OpLoad || (w[ld] >> 16) < 4 || w[ld + 3] != ptr) RFAIL("its physical pointer is not read by one load");
    h->vty = w[ld + 1]; uint32_t v = w[ld + 2]; h->nmem = (w[ld] >> 16) - 4;
    if (h->nmem > RL_MAXMEM) RFAIL("%u words of memory operands", h->nmem);
    memcpy(h->mem, w + ld + 4, h->nmem * 4);
    // 3: nothing called, nothing written but Private / Function variables (directly or through one access chain), no barrier, emit or end of the invocation
    for (size_t i = body; i < e; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (op == OpFunctionCall || op == OpCopyMemory || op == OpCopyMemorySized || op == OpImageWrite || (op >= RL_AtomicLoad && op <= RL_AtomicXor) || op == RL_ControlBarrier
            || op == RL_MemoryBarrier || op == OpKill || (op >= RL_EmitVertex && op <= RL_EndStreamPrimitive)) RFAIL("opcode %u", op);
        if (op != OpStore) continue;
        uint32_t p = len >= 3 ? w[i + 1] : 0;
        if (rl_op(m, p) == OpAccessChain || rl_op(m, p) == OpInBoundsAccessChain) p = rl_w(m, p, 3);
        uint32_t sc = rl_op(m, p) == OpVariable ? rl_w(m, p, 3) : ~0u;
        if (sc != SCPrivate && sc != RL_SCFunction) RFAIL("a store to storage class %d", (int)sc);
    }
    // 4: the pool table read as [Tb, 0, word] with one uint pointer type, Tb the only Uniform / StorageBuffer variable it reads
    for (size_t i = body; i < e; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if ((op != OpAccessChain && op != OpInBoundsAccessChain) || len < 4) continue;
        uint32_t sc = rl_gvar(m, w[i + 3]);
        if (sc != SCUniform && sc != SCStorageBuffer) continue;
        if (!h->tb) { h->tb = w[i + 3]; h->tp = w[i + 1]; h->c0 = len >= 5 ? w[i + 4] : 0; }
        if (op != OpAccessChain || len != 6 || w[i + 3] != h->tb || w[i + 1] != h->tp || rl_op(m, w[i + 4]) != OpConstant || rl_w(m, w[i + 4], 3) != 0)
            RFAIL("a buffer read that is not [table, 0, word] of one table");
        nch++;
    }
    if (nch < 6 || !rl_u32(m, rl_pointee(m, h->tp, rl_gvar(m, h->tb)))) RFAIL("%d table reads, or not of a uint", nch);
    // 5: the index of the entry chosen last: the one module-level Private uint H both loads and stores, stored once
    uint32_t pv[RL_MAXPRIV], pl[RL_MAXPRIV], ps[RL_MAXPRIV], npv = 0;
    for (size_t i = body; i < e; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16, x = op == OpLoad && len >= 4 ? w[i + 3] : op == OpStore && len >= 3 ? w[i + 1] : 0, k = 0;
        if (!x || rl_gvar(m, x) != SCPrivate || !rl_u32(m, rl_pointee(m, rl_w(m, x, 1), SCPrivate))) continue;
        while (k < npv && pv[k] != x) k++;
        if (k == npv) { if (npv == RL_MAXPRIV) RFAIL("too many Private words"); pv[k] = x; pl[k] = ps[k] = 0; npv++; }
        if (op == OpLoad) pl[k]++; else ps[k]++;
    }
    for (uint32_t k = 0; k < npv; k++) if (pl[k] && ps[k]) {
        if (h->l) RFAIL("two Private words both loaded and stored");
        if (ps[k] != 1) RFAIL("its index stored %u times", ps[k]);
        h->l = pv[k]; h->lptr = rl_w(m, pv[k], 1);
    }
    if (!h->l) RFAIL("no index of the entry chosen last");
    // 6: the load's block: words of the load stored to a Private array A at constant indexes, one returned (through bit-casts)
    size_t bs = body, be = 0; uint32_t ex[RL_MAXEXT], ek[RL_MAXEXT], nex = 0;
    for (size_t i = body; i < e && i <= ld; i += w[i] >> 16) if ((w[i] & 0xffff) == OpLabel) bs = i;
    for (size_t i = bs; i < e && !be; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (op == RL_CompositeExtract && len == 5 && w[i + 3] == v) {
            if (nex == RL_MAXEXT || w[i + 4] > 3) RFAIL("a word of its load not understood");
            ex[nex] = w[i + 2]; ek[nex++] = w[i + 4];
        } else if (op == OpStore) {
            uint32_t p = w[i + 1], val = len >= 3 ? w[i + 2] : 0, k = 0, base = rl_w(m, p, 3);
            while (k < nex && ex[k] != val) k++;
            if (k == nex || rl_op(m, p) != OpAccessChain || rl_w(m, p, 0) >> 16 != 5 || rl_gvar(m, base) != SCPrivate || rl_op(m, rl_w(m, p, 4)) != OpConstant
                || (h->a && base != h->a) || h->nst == RL_MAXST) RFAIL("a store in its load's block that is not a word of the load into one Private array");
            h->a = base; h->st_t[h->nst] = rl_w(m, p, 1); h->st_j[h->nst] = rl_w(m, p, 4); h->st_k[h->nst++] = ek[k];
        } else if (op == OpReturnValue && len >= 2) {
            uint32_t x = w[i + 1], k = 0;
            for (int c = 0; c < RL_MAXCAST && (rl_op(m, x) == OpBitcast || rl_op(m, x) == OpCopyObject); c++) x = rl_w(m, x, 3);
            while (k < nex && ex[k] != x) k++;
            if (k == nex) RFAIL("its load's block returns another value than a word of the load");
            h->r = ek[k]; nret++;
        }
        if (is_term(op)) be = i;
    }
    if (nret != 1) RFAIL("%d returns in its load's block", nret);
    return 1;
}
#undef RFAIL
// Emitters for G: each returns 0 when out of memory (ids from *nb)
static uint32_t rl_as_u32(vec_t *o, uint32_t *nb, const rl_ids *t, uint32_t ty, uint32_t p) {   // p, a 32-bit int of type ty, as the uint type
    if (ty == t->u32) return p;
    uint32_t r = (*nb)++; RE(RLI(4, OpBitcast), t->u32, r, p); return r;
}
static int rl_add(vec_t *o, uint32_t *nb, const rl_ids *t, uint32_t lo, uint32_t hi, uint32_t dlo, uint32_t dhi, uint32_t *al, uint32_t *ah) {   // (ah:al) = (hi:lo) + (dhi:dlo), dhi 0: none
    uint32_t c = (*nb)++, cy = (*nb)++, s = dhi ? (*nb)++ : hi; *al = (*nb)++; *ah = (*nb)++;
    RE(RLI(5, OpIAdd), t->u32, *al, lo, dlo, RLI(5, RL_ULessThan), t->t_bool, c, *al, lo, RLI(6, OpSelect), t->u32, cy, c, t->c[1], t->c[0]);
    if (dhi) RE(RLI(5, OpIAdd), t->u32, s, hi, dhi);
    RE(RLI(5, OpIAdd), t->u32, *ah, s, cy);
    return 1;
}
static uint32_t rl_load(vec_t *o, uint32_t *nb, const rl_helper *h, const rl_ids *t, uint32_t al, uint32_t ah) {   // the uvec4 at (ah:al), loaded as H loads it
    uint32_t cc = (*nb)++, a64 = (*nb)++, p = (*nb)++, v = (*nb)++;
    RE(RLI(5, OpCompositeConstruct), t->v2, cc, al, ah, RLI(4, OpBitcast), t->u64, a64, cc, RLI(4, OpConvertUToPtr), h->pptr, p, a64, RLI(4 + h->nmem, OpLoad), h->vty, v, p);
    return put_n(o, h->mem, h->nmem) ? v : 0;
}
static uint32_t rl_words(vec_t *o, uint32_t *nb, const rl_helper *h, const rl_ids *t, uint32_t v) {   // H's Private words from v; the value H returns
    for (uint32_t s = 0; s < h->nst; s++) {
        uint32_t x = (*nb)++, p = (*nb)++;
        RE(RLI(5, RL_CompositeExtract), t->u32, x, v, h->st_k[s], RLI(5, OpAccessChain), h->st_t[s], p, h->a, h->st_j[s], RLI(3, OpStore), p, x);
    }
    uint32_t x = (*nb)++; RE(RLI(5, RL_CompositeExtract), t->u32, x, v, h->r);
    if (h->ret == t->u32) return x;
    uint32_t r = (*nb)++; RE(RLI(4, OpBitcast), h->ret, r, x); return r;
}
static int rl_begin(vec_t *o, uint32_t ret, uint32_t id, uint32_t ft, const uint32_t pt[2], uint32_t plo, uint32_t phi, uint32_t lbl) {
    RE(RLI(5, OpFunction), ret, id, 0, ft, RLI(3, OpFunctionParameter), pt[0], plo, RLI(3, OpFunctionParameter), pt[1], phi, RLI(2, OpLabel), lbl); return 1;
}
static int rl_emit_g1(vec_t *o, uint32_t *nb, const rl_helper *h, const rl_ids *t, uint32_t g) {   // mode 1: the kept entry, else H and the entry it chose
    uint32_t plo = (*nb)++, phi = (*nb)++, l0 = (*nb)++, lf = (*nb)++, lc = (*nb)++, lm = (*nb)++, k[6], b[11], al, ah;
    if (!rl_begin(o, h->ret, g, h->ftype, h->pt, plo, phi, l0)) return 0;
    uint32_t lo = rl_as_u32(o, nb, t, h->pt[0], plo), hi = lo ? rl_as_u32(o, nb, t, h->pt[1], phi) : 0;
    if (!hi) return 0;
    for (int n = 0; n < 6; n++) { k[n] = (*nb)++; RE(RLI(4, OpLoad), t->u32, k[n], t->k[n]); }
    for (int n = 0; n < 11; n++) b[n] = (*nb)++;
    // start <= a: hi > k1 || (hi == k1 && lo >= k0); a < end: hi < k3 || (hi == k3 && lo < k2)
    RE(RLI(5, RL_UGreaterThan), t->t_bool, b[0], hi, k[1], RLI(5, OpIEqual), t->t_bool, b[1], hi, k[1], RLI(5, RL_UGreaterThanEqual), t->t_bool, b[2], lo, k[0],
       RLI(5, RL_LogicalAnd), t->t_bool, b[3], b[1], b[2], RLI(5, RL_LogicalOr), t->t_bool, b[4], b[0], b[3],
       RLI(5, RL_ULessThan), t->t_bool, b[5], hi, k[3], RLI(5, OpIEqual), t->t_bool, b[6], hi, k[3], RLI(5, RL_ULessThan), t->t_bool, b[7], lo, k[2],
       RLI(5, RL_LogicalAnd), t->t_bool, b[8], b[6], b[7], RLI(5, RL_LogicalOr), t->t_bool, b[9], b[5], b[8], RLI(5, RL_LogicalAnd), t->t_bool, b[10], b[4], b[9],
       RLI(3, OpSelectionMerge), lm, 0, RLI(4, OpBranchConditional), b[10], lf, lc, RLI(2, OpLabel), lf);
    if (!rl_add(o, nb, t, lo, hi, k[4], k[5], &al, &ah)) return 0;
    uint32_t v = rl_load(o, nb, h, t, al, ah), r0 = v ? rl_words(o, nb, h, t, v) : 0;
    if (!r0) return 0;
    uint32_t r1 = (*nb)++, i = (*nb)++, i8 = (*nb)++, r = (*nb)++;
    RE(RLI(2, OpBranch), lm, RLI(2, OpLabel), lc, RLI(6, OpFunctionCall), h->ret, r1, h->fn, plo, phi, RLI(4, OpLoad), t->u32, i, h->l, RLI(5, RL_IMul), t->u32, i8, i, t->c[8]);
    for (uint32_t n = 0; n < 6; n++) {   // the entry H chose: table words 8L + n
        uint32_t x = (*nb)++, p = (*nb)++, y = (*nb)++;
        RE(RLI(5, OpIAdd), t->u32, x, i8, t->c[n], RLI(6, OpAccessChain), h->tp, p, h->tb, h->c0, x, RLI(4, OpLoad), t->u32, y, p, RLI(3, OpStore), t->k[n], y);
    }
    RE(RLI(2, OpBranch), lm, RLI(2, OpLabel), lm, RLI(7, OpPhi), h->ret, r, r0, lf, r1, lc, RLI(2, OpReturnValue), r, RLI(1, OpFunctionEnd));
    return 1;
}
uint32_t *vka_spv_rawload(const uint32_t *w, size_t nw, size_t *out_nw, int *calls, char *err, size_t errn) {
#undef FAIL
#define FAIL(...) do { snprintf(err, errn, __VA_ARGS__); goto fail; } while (0)
#define E(...) do { uint32_t x_[] = {__VA_ARGS__}; if (!put_n(&o, x_, sizeof x_ / 4)) FAIL("out of memory"); } while (0)
    rl_mod m = {w, nw, nw, 0, NULL}; vec_t o = {0}; size_t *fa = NULL, *fe = NULL; rl_helper h = {0}; rl_ids t = {0}; int nh = 0, any = 0;
    *calls = 0; if (errn) err[0] = 0;
    if (nw < 5 || w[0] != 0x07230203 || nw > UINT32_MAX) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    for (size_t i = 5; i < nw;) {   // the common case first: no physical pointer, so no raw load
        uint32_t len = w[i] >> 16;
        if (!len || i + len > nw) { snprintf(err, errn, "bad instruction at word %zu", i); return NULL; }
        any |= (w[i] & 0xffff) == OpConvertUToPtr; i += len;
    }
    if (!any) return NULL;
    m.bound = w[3];
    if (!(m.at = calloc(m.bound ? m.bound : 1, 4))) FAIL("out of memory");
    // Pass 1: definitions, the types G needs, the entry point, the functions
    uint32_t entry = 0; size_t ep_at = 0, nfn = 0, nf = 0;
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16, r = 0;
        if (op == OpFunction) { if (m.first_fn == nw) m.first_fn = i; nfn++; }
        if (i < m.first_fn) {
            if (op >= OpTypeVoid && op <= OpTypeForwardPointer && len >= 2) r = w[i + 1];
            else if ((op == OpConstant || op == OpConstantNull || op == OpVariable || op == OpConstantTrue || op == OpConstantFalse || op == OpConstantComposite) && len >= 3) r = w[i + 2];
            if (op == OpTypeBool && len >= 2) t.t_bool = w[i + 1];
            else if (op == OpTypeInt && len >= 4 && !w[i + 3] && w[i + 2] == 32) t.u32 = w[i + 1];
            else if (op == OpTypeInt && len >= 4 && !w[i + 3] && w[i + 2] == 64) t.u64 = w[i + 1];
            else if (op == OpTypeVector && len >= 4 && t.u32 && w[i + 2] == t.u32 && w[i + 3] == 2) t.v2 = w[i + 1];
            else if (op == OpEntryPoint && len >= 3) {
                if (ep_at) goto none;
                ep_at = i;
                entry = w[i + 2];
            }
        } else if (op == OpLabel && len >= 2) r = w[i + 1];
        else if (!no_result(op) && len >= 3) r = w[i + 2];
        if (r && r < m.bound) m.at[r] = (uint32_t)i;
    }
    if (!nfn || !ep_at) goto none;
    if (!(fa = malloc(nfn * sizeof *fa)) || !(fe = malloc(nfn * sizeof *fe))) FAIL("out of memory");
    for (size_t i = m.first_fn, open = 0; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff;
        if (op == OpFunction) { if (open || (w[i] >> 16) < 5 || nf == nfn) FAIL("bad function at word %zu", i); fa[nf] = i; open = 1; }
        else if (op == OpFunctionEnd) { if (!open) FAIL("bad function end at word %zu", i); fe[nf++] = i; open = 0; }
        else if (!open) FAIL("an instruction outside a function at word %zu", i);
    }
    if (nf != nfn) FAIL("a function without its end");
    for (size_t f = 0; f < nf; f++) {
        if (w[fa[f] + 2] == entry) continue;
        rl_helper x; int r = rl_analyse(&m, fa[f], fe[f], &x, err, errn);
        if (r < 0) goto fail;
        if (r && nh++) FAIL("more than one wide raw load helper (%u and %u)", h.fn, x.fn);
        if (r) h = x;
    }
    if (!nh) goto none;
    // Nothing else may change the kept entry's truth: L touched or the table written outside H would make K stale
    int nc = 0;
    for (size_t f = 0; f < nf; f++) {
        if (w[fa[f] + 2] == h.fn) continue;
        for (size_t i = fa[f] + (w[fa[f]] >> 16); i < fe[f]; i += w[i] >> 16) {
            uint32_t op = w[i] & 0xffff, len = w[i] >> 16, p = 0;
            if (rl_uses(w + i, h.l)) FAIL("wide raw load helper %u: its index of the entry chosen last is used outside it", h.fn);
            if (op == OpFunctionCall && len >= 4 && w[i + 3] == h.fn) nc++;
            if ((op == OpStore || op == OpCopyMemory || op == OpCopyMemorySized || op == OpAtomicStore) && len >= 2) p = w[i + 1];
            else if (op > RL_AtomicLoad && op <= RL_AtomicXor && len >= 4) p = w[i + 3];
            for (int c = 0; c < RL_MAXCAST && (rl_op(&m, p) == OpAccessChain || rl_op(&m, p) == OpInBoundsAccessChain || rl_op(&m, p) == OpPtrAccessChain || rl_op(&m, p) == OpCopyObject); c++)
                p = rl_w(&m, p, 3);
            if (p && p == h.tb) FAIL("wide raw load helper %u: the shader writes its pool table", h.fn);
        }
    }
    if (!nc) goto none;
    if (!t.u32) FAIL("no 32-bit unsigned type");
    // New ids: the missing types, the constants, K0..K5 and G.
    uint32_t nb = m.bound, mk_bool = t.t_bool ? 0 : nb++, mk_v2 = t.v2 ? 0 : nb++, mk_u64 = t.u64 ? 0 : nb++, g;
    if (mk_bool) t.t_bool = mk_bool;
    if (mk_v2) t.v2 = mk_v2;
    if (mk_u64) t.u64 = mk_u64;
    for (int k = 0; k < RLC_N; k++) t.c[k] = nb++;
    for (int k = 0; k < 6; k++) t.k[k] = nb++;
    g = nb++;
    // Pass 2: copy; the declarations before the first function; K0..K5 in the 1.4 interface; the calls retargeted; then G
    if (!put_n(&o, w, 5)) FAIL("out of memory");
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (i == m.first_fn) {
            static const uint32_t cv[RLC_N] = {0, 1, 2, 3, 4, 5, 6, 7, 8, 0xffffffff};
            if (mk_bool) E(RLI(2, OpTypeBool), mk_bool);
            if (mk_v2) E(RLI(4, OpTypeVector), mk_v2, t.u32, 2);
            if (mk_u64) E(RLI(4, OpTypeInt), mk_u64, 64, 0);
            for (int k = 0; k < RLC_N; k++) E(RLI(4, OpConstant), t.u32, t.c[k], cv[k]);
            for (int k = 0; k < 6; k++) E(RLI(5, OpVariable), h.lptr, t.k[k], SCPrivate, t.c[k < 2 ? RLC_ONES : 0]);   // an empty entry: start ~0, end 0
        }
        if (i == ep_at && w[1] >= 0x10400) {   // SPIR-V 1.4: the entry point lists every global variable it uses
            if (!put(&o, RLI(len + 6, OpEntryPoint)) || !put_n(&o, w + i + 1, len - 1) || !put_n(&o, t.k, 6)) FAIL("out of memory");
        } else if (op == OpFunctionCall && len >= 4 && w[i + 3] == h.fn) {
            if (!put_n(&o, w + i, len)) FAIL("out of memory");
            o.w[o.n - len + 3] = g; (*calls)++;
        } else if (!put_n(&o, w + i, len)) FAIL("out of memory");
        i += len;
    }
    if (!rl_emit_g1(&o, &nb, &h, &t, g)) FAIL("out of memory");
    o.w[3] = nb;
    free(m.at); free(fa); free(fe);
    *out_nw = o.n; return o.w;
none:
    free(m.at); free(fa); free(fe);
    return NULL;
fail:
    free(m.at); free(fa); free(fe); free(o.w); *calls = 0;
    return NULL;
#undef E
#undef FAIL
}

// vka_spv_gmem_one: the raw global-memory lookups of a module read the one entry there is (DM_VK_GMEM_ONE, vka_shader.c). With the flat window as one buffer over the whole
// guest block (vka_mem.c vka_flat_mode 1) the pool table has one entry, entry 1: its words 8..13 are the block's start, end and delta. The translator's lookups still asked
// two hints, checked up to four entries and carried the 13-step search, once at every call: Ocarina of Time's plant mesh shaders held 80 to 158 copies of it, 24,000 to 50,000
// instructions, two waves a core, and spilled (2026-12-26). Here each lookup function gets a body with one range check, no branch and no search: an address in the block
// is read at address + delta, any other reads the sink and gives 0, as the search ended for both. Three kinds, each told by its shape, anything else left as it came:
//   W  int (int, int), one uvec4 load, words of it to a Private array (rl_analyse)                    H  int (int, int), one 32-bit load, its value or 0 returned
//   A  uvec4 (int, int): vk_android_spv.py _cached_load_fn, a run of n words, the rest 0
// The eight words are read once, at the start of the entry point, into Private words (read at each call: 4 % more instructions, twice the spills).
// Runs before vka_spv_gmem_cache (whose copies would hide W's shape). NULL: nothing to do, or err. *nfn: functions given the new body
typedef struct { int kind, n; size_t a, e; uint32_t fn, ret, ftype, pt[2], tb, tp, c0, pptr, word, mem[RL_MAXMEM], nmem; rl_helper h; } one_fn;
static uint32_t one_strip(const rl_mod *m, uint32_t x) { for (int c = 0; c < RL_MAXCAST && (rl_op(m, x) == OpBitcast || rl_op(m, x) == OpCopyObject); c++) x = rl_w(m, x, 3); return x; }
static int one_zero(const rl_mod *m, uint32_t x) { x = one_strip(m, x); return rl_op(m, x) == OpConstantNull || (rl_op(m, x) == OpConstant && rl_w(m, x, 3) == 0); }
static int one_look(const rl_mod *m, size_t a, size_t e, one_fn *o) {   // 1: one of the three kinds (o filled); 0: not
    const uint32_t *w = m->w; size_t body; char er[8]; memset(o, 0, sizeof *o);
    if ((w[a] >> 16) < 5) return 0;
    o->a = a; o->e = e; o->fn = w[a + 2]; o->ret = w[a + 1]; o->ftype = w[a + 4];
    if (rl_params(m, a, e, o->pt, &body) != 2 || !rl_i32(m, o->pt[0]) || !rl_i32(m, o->pt[1])) return 0;
    int nconv = 0, nret = 0, nloop = 0; uint32_t rv[4] = {0}, bound = 0, cc = 0, ptr[8]; size_t ld[8]; int nld = 0;
    for (size_t i = body; i < e; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (op == OpFunctionCall || op == OpCopyMemory || op == OpCopyMemorySized || op == OpImageWrite || (op >= RL_AtomicLoad && op <= RL_AtomicXor) || op == RL_ControlBarrier || op == RL_MemoryBarrier
            || op == OpKill || (op >= RL_EmitVertex && op <= RL_EndStreamPrimitive)) return 0;
        if (op == OpStore) {
            uint32_t p = w[i + 1]; if (rl_op(m, p) == OpAccessChain || rl_op(m, p) == OpInBoundsAccessChain) p = rl_w(m, p, 3);
            uint32_t sc = rl_op(m, p) == OpVariable ? rl_w(m, p, 3) : ~0u; if (sc != SCPrivate && sc != RL_SCFunction) return 0;
        } else if (op == OpConvertUToPtr) { if (nconv == 8 || len < 4) return 0; ptr[nconv++] = w[i + 2]; if (!o->pptr) o->pptr = w[i + 1]; else if (o->pptr != w[i + 1]) return 0; }
        else if (op == OpLoad && len >= 4) { for (int k = 0; k < nconv; k++) if (w[i + 3] == ptr[k]) { if (nld == 8) return 0; ld[nld++] = i; } }
        else if (op == OpReturnValue) { if (nret == 4) return 0; rv[nret++] = w[i + 1]; }
        else if (op == 246 /* OpLoopMerge */) nloop++;
        else if (op == RL_ULessThan && len == 5 && rl_op(m, w[i + 4]) == OpConstant) bound = rl_w(m, w[i + 4], 3);
        else if (op == OpCompositeConstruct && len == 7 && w[i + 1] == o->ret && !cc) cc = w[i + 2];
        else if ((op == OpAccessChain || op == OpInBoundsAccessChain) && len >= 4) {
            uint32_t sc = rl_gvar(m, w[i + 3]); if (sc != SCUniform && sc != SCStorageBuffer) continue;
            if (len != 6 || rl_op(m, w[i + 4]) != OpConstant || rl_w(m, w[i + 4], 3)) return 0;
            if (!o->tb) { o->tb = w[i + 3]; o->tp = w[i + 1]; o->c0 = w[i + 4]; } else if (o->tb != w[i + 3] || o->tp != w[i + 1]) return 0;
        }
    }
    if (!nconv || nld != nconv || !nloop || !o->tb || !rl_u32(m, rl_pointee(m, o->tp, rl_gvar(m, o->tb)))) return 0;
    o->word = w[ld[0] + 1]; o->nmem = (w[ld[0]] >> 16) - 4; if (o->nmem > RL_MAXMEM) return 0;
    memcpy(o->mem, w + ld[0] + 4, o->nmem * 4);
    for (int k = 1; k < nld; k++) if (w[ld[k] + 1] != o->word || (w[ld[k]] >> 16) - 4 != o->nmem || memcmp(o->mem, w + ld[k] + 4, o->nmem * 4)) return 0;
    if (rl_i32(m, o->ret) && nconv == 1 && rl_v4u(m, o->word)) { o->kind = 'W'; return rl_analyse(m, a, e, &o->h, er, sizeof er) == 1; }
    if (rl_i32(m, o->ret) && nconv == 1 && rl_i32(m, o->word) && nloop == 1 && nret == 2) {
        uint32_t v = w[ld[0] + 2]; int g = one_strip(m, rv[0]) == v ? 0 : one_strip(m, rv[1]) == v ? 1 : -1;
        o->kind = 'H'; o->n = 1; return g >= 0 && one_zero(m, rv[!g]);
    }
    if (rl_v4u(m, o->ret) && rl_i32(m, o->word) && nloop == 2 && nret == 1 && nconv >= 2 && nconv <= 5) {
        o->kind = 'A'; o->n = nconv - 1; if (bound != (uint32_t)o->n || !cc) return 0;
        for (int k = 0; k < 4; k++) { uint32_t x = rl_w(m, cc, 3 + (uint32_t)k); if (k < o->n ? one_strip(m, x) != w[ld[k] + 2] : !one_zero(m, x)) return 0; }   // the kept entry's path: word k of the run is load k
        return 1;
    }
    return 0;
}
enum { ONE_C = 16, OpLogicalAnd_ = 167, OpLogicalOr_ = 166 };   // uint constants 0..15
static uint32_t one_in(vec_t *o, uint32_t *nb, const rl_ids *t, uint32_t lo, uint32_t hi, const uint32_t *T) {   // start <= (hi:lo) < end
    uint32_t b[9]; for (int n = 0; n < 9; n++) b[n] = (*nb)++;
    RE(RLI(5, RL_ULessThan), t->t_bool, b[0], T[1], hi, RLI(5, OpIEqual), t->t_bool, b[1], T[1], hi, RLI(5, RL_UGreaterThanEqual), t->t_bool, b[2], lo, T[0],
       RLI(5, OpLogicalAnd_), t->t_bool, b[3], b[1], b[2], RLI(5, OpLogicalOr_), t->t_bool, b[4], b[0], b[3],
       RLI(5, RL_ULessThan), t->t_bool, b[5], hi, T[3], RLI(5, OpIEqual), t->t_bool, b[6], hi, T[3], RLI(5, RL_ULessThan), t->t_bool, b[7], lo, T[2]);
    uint32_t x = (*nb)++, y = (*nb)++; (void)b[8];
    RE(RLI(5, OpLogicalAnd_), t->t_bool, x, b[6], b[7], RLI(5, OpLogicalOr_), t->t_bool, y, b[5], x, RLI(5, OpLogicalAnd_), t->t_bool, b[8], b[4], y);
    return b[8];
}
static int one_emit(vec_t *o, uint32_t *nb, const one_fn *f, const rl_ids *t, const uint32_t *C, const uint32_t *K) {
    uint32_t plo = (*nb)++, phi = (*nb)++, l0 = (*nb)++, T[8];
    if (!rl_begin(o, f->ret, f->fn, f->ftype, f->pt, plo, phi, l0)) return 0;
    uint32_t lo = rl_as_u32(o, nb, t, f->pt[0], plo), hi = lo ? rl_as_u32(o, nb, t, f->pt[1], phi) : 0; if (!hi) return 0;
    for (uint32_t n = 0; n < 8; n++) { T[n] = (*nb)++; RE(RLI(4, OpLoad), t->u32, T[n], K[n]); }   // start, end, delta (entry 1's words 0..5); the sink (entry 0's words 6 and 7)
    if (f->kind == 'W') {
        uint32_t in = one_in(o, nb, t, lo, hi, T), al, ah, sl = (*nb)++, sh = (*nb)++; if (!in || !rl_add(o, nb, t, lo, hi, T[4], T[5], &al, &ah)) return 0;
        RE(RLI(6, OpSelect), t->u32, sl, in, al, T[6], RLI(6, OpSelect), t->u32, sh, in, ah, T[7]);
        uint32_t v = rl_load(o, nb, &f->h, t, sl, sh); if (!v) return 0;
        for (uint32_t s = 0; s < f->h.nst; s++) {
            uint32_t x = (*nb)++, z = (*nb)++, p = (*nb)++;
            RE(RLI(5, RL_CompositeExtract), t->u32, x, v, f->h.st_k[s], RLI(6, OpSelect), t->u32, z, in, x, C[0], RLI(5, OpAccessChain), f->h.st_t[s], p, f->h.a, f->h.st_j[s], RLI(3, OpStore), p, z);
        }
        uint32_t x = (*nb)++, z = (*nb)++; RE(RLI(5, RL_CompositeExtract), t->u32, x, v, f->h.r, RLI(6, OpSelect), t->u32, z, in, x, C[0]);
        if (f->ret != t->u32) { uint32_t r = (*nb)++; RE(RLI(4, OpBitcast), f->ret, r, z); z = r; }
        RE(RLI(2, OpReturnValue), z, RLI(1, OpFunctionEnd)); return 1;
    }
    uint32_t v[4] = {C[0], C[0], C[0], C[0]};
    for (int k = 0; k < f->n; k++) {
        uint32_t bl = lo, bh = hi, al, ah, sl, sh; if (k && !rl_add(o, nb, t, lo, hi, C[4 * k], 0, &bl, &bh)) return 0;
        uint32_t in = one_in(o, nb, t, bl, bh, T); if (!in || !rl_add(o, nb, t, bl, bh, T[4], T[5], &al, &ah)) return 0;
        sl = (*nb)++; sh = (*nb)++; uint32_t cc = (*nb)++, a64 = (*nb)++, p = (*nb)++, x = (*nb)++;
        RE(RLI(6, OpSelect), t->u32, sl, in, al, T[6], RLI(6, OpSelect), t->u32, sh, in, ah, T[7], RLI(5, OpCompositeConstruct), t->v2, cc, sl, sh, RLI(4, OpBitcast), t->u64, a64, cc,
           RLI(4, OpConvertUToPtr), f->pptr, p, a64, RLI(4 + f->nmem, OpLoad), f->word, x, p);
        if (!put_n(o, f->mem, f->nmem)) return 0;
        if (f->word != t->u32) { uint32_t y = (*nb)++; RE(RLI(4, OpBitcast), t->u32, y, x); x = y; }
        v[k] = (*nb)++; RE(RLI(6, OpSelect), t->u32, v[k], in, x, C[0]);
    }
    uint32_t r = v[0];
    if (f->kind == 'A') { r = (*nb)++; RE(RLI(7, OpCompositeConstruct), f->ret, r, v[0], v[1], v[2], v[3]); }
    else if (f->ret != t->u32) { r = (*nb)++; RE(RLI(4, OpBitcast), f->ret, r, v[0]); }
    RE(RLI(2, OpReturnValue), r, RLI(1, OpFunctionEnd)); return 1;
}
uint32_t *vka_spv_gmem_one(const uint32_t *w, size_t nw, size_t *out_nw, int *nfn, char *err, size_t errn) {
    rl_mod m = {w, nw, nw, 0, NULL}; vec_t o = {0}; one_fn *F = NULL; int nf = 0, cap = 0, any = 0; rl_ids t = {0}; uint32_t *gone = NULL, entry = 0;
    *nfn = 0; if (errn) err[0] = 0;
    if (nw < 5 || w[0] != 0x07230203 || nw > UINT32_MAX) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    for (size_t i = 5; i < nw;) { uint32_t len = w[i] >> 16; if (!len || i + len > nw) { snprintf(err, errn, "bad instruction at word %zu", i); return NULL; } any |= (w[i] & 0xffff) == OpConvertUToPtr; i += len; }
    if (!any) return NULL;
    m.bound = w[3]; if (!(m.at = calloc(m.bound ? m.bound : 1, 4))) goto oom;
    for (size_t i = 5; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16, r = 0; if (op == OpFunction && m.first_fn == nw) m.first_fn = i;
        if (i < m.first_fn) {
            if (op >= OpTypeVoid && op <= OpTypeForwardPointer && len >= 2) r = w[i + 1];
            else if ((op == OpConstant || op == OpConstantNull || op == OpVariable || op == OpConstantTrue || op == OpConstantFalse || op == OpConstantComposite) && len >= 3) r = w[i + 2];
            if (op == OpEntryPoint && len >= 3) { if (entry) goto none; entry = w[i + 2]; }
            if (op == OpTypeBool && len >= 2) t.t_bool = w[i + 1];
            else if (op == OpTypeInt && len >= 4 && !w[i + 3] && w[i + 2] == 32) t.u32 = w[i + 1];
            else if (op == OpTypeInt && len >= 4 && !w[i + 3] && w[i + 2] == 64) t.u64 = w[i + 1];
            else if (op == OpTypeVector && len >= 4 && t.u32 && w[i + 2] == t.u32 && w[i + 3] == 2) t.v2 = w[i + 1];
        } else if (op == OpLabel && len >= 2) r = w[i + 1];
        else if (!no_result(op) && len >= 3) r = w[i + 2];
        if (r && r < m.bound) m.at[r] = (uint32_t)i;
    }
    if (!t.u32 || !t.u64 || !t.v2 || !t.t_bool || !entry) goto none;   // (a module with a lookup has them all)
    for (size_t i = m.first_fn, a = 0; i < nw; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff; if (op == OpFunction) a = i;
        if (op != OpFunctionEnd || !a) continue;
        if (nf == cap) { cap = cap ? cap * 2 : 8; one_fn *g = realloc(F, (size_t)cap * sizeof *F); if (!g) goto oom; F = g; }
        if (one_look(&m, a, i, &F[nf])) { if (nf && F[nf].tb != F[0].tb) { snprintf(err, errn, "two pool tables"); goto none; } nf++; }
        a = 0;
    }
    if (!nf) goto none;
    if (!(gone = calloc(m.bound ? m.bound : 1, 4))) goto oom;   // ids of the bodies left out: their names and decorations go too
    for (int k = 0; k < nf; k++) for (size_t i = F[k].a + (w[F[k].a] >> 16); i < F[k].e; i += w[i] >> 16) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16, r = op == OpLabel ? w[i + 1] : !no_result(op) && len >= 3 ? w[i + 2] : 0; if (r && r < m.bound) gone[r] = 1; }
    uint32_t nb = m.bound, C[ONE_C], K[8], kp = nb++; for (int k = 0; k < ONE_C; k++) C[k] = nb++;
    for (int k = 0; k < 8; k++) K[k] = nb++;
    t.c[0] = C[0]; t.c[1] = C[1];   // (rl_add's 0 and 1)
    if (!put_n(&o, w, 5)) goto oom;
    int at = 0, seen = 0;   // seen: 1 in the entry point before its first instruction, 2 past it
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (op == OpEntryPoint && w[1] >= 0x10400) {   // SPIR-V 1.4: the entry point lists every global variable it uses
            if (!put(&o, RLI(len + 8, OpEntryPoint)) || !put_n(&o, w + i + 1, len - 1) || !put_n(&o, K, 8)) goto oom;
            i += len; continue;
        }
        if (i == m.first_fn) {
            for (uint32_t k = 0; k < ONE_C; k++) { uint32_t x[4] = {RLI(4, OpConstant), t.u32, C[k], k}; if (!put_n(&o, x, 4)) goto oom; }
            uint32_t p[4] = {RLI(4, OpTypePointer), kp, SCPrivate, t.u32}; if (!put_n(&o, p, 4)) goto oom;
            for (int k = 0; k < 8; k++) { uint32_t x[4] = {RLI(4, OpVariable), kp, K[k], SCPrivate}; if (!put_n(&o, x, 4)) goto oom; }
        }
        if (op == OpFunction && w[i + 2] == entry) seen = 1;
        if (seen == 1 && op != OpFunction && op != OpLabel && op != OpVariable) {
            for (uint32_t k = 0; k < 8; k++) {
                uint32_t p = nb++, v = nb++, x[] = {RLI(6, OpAccessChain), F[0].tp, p, F[0].tb, F[0].c0, C[k < 6 ? 8 + k : k], RLI(4, OpLoad), t.u32, v, p, RLI(3, OpStore), K[k], v};
                if (!put_n(&o, x, sizeof x / 4)) goto oom;
            }
            seen = 2;
        }
        if (at < nf && i == F[at].a) { if (!one_emit(&o, &nb, &F[at], &t, C, K)) goto oom; i = F[at].e + 1; at++; continue; }
        if (i < m.first_fn && (op == 5 /* OpName */ || op == OpDecorate) && len >= 2 && w[i + 1] < m.bound && gone[w[i + 1]]) { i += len; continue; }
        if (!put_n(&o, w + i, len)) goto oom;
        i += len;
    }
    o.w[3] = nb; *nfn = nf; *out_nw = o.n; free(m.at); free(F); free(gone); return o.w;
oom: snprintf(err, errn, "out of memory");
none: free(m.at); free(F); free(gone); free(o.w); return NULL;
}
#undef RE
#undef RLI

// vka_spv_fout_clamp (build 682): a pixel shader's float colour outputs stored no higher than maxv: each OpStore into an Output variable that has a Location (whole, or
// one component through a one-index access chain) stores select(v > maxv, maxv, v) instead of v (a NaN compares false and is kept: DM_VK_FS_NAN_ZERO handles those); the
// bool types and the maxv constants the module lacks are added before its first function. For a shader whose finite output on rare pixels reaches values its later passes
// spread over the picture (Ocarina of Time's model material fdadf10620fbd8ee: one texel above 1000 about one frame in 60, blurred by the bloom over the whole screen).
// *sites: stores rewritten. NULL with err empty: no such store
uint32_t *vka_spv_fout_clamp(const uint32_t *w, size_t nw, float maxv, size_t *out_nw, int *sites, char *err, size_t errn) {
#define FAIL(...) do { snprintf(err, errn, __VA_ARGS__); goto fail; } while (0)
    enum { OpTypeBool = 20, OpConstant = 43, OpConstantComposite = 44, OpSelect = 169, OpFOrdGreaterThan = 186 };
    uint32_t *loc = NULL, *ty = NULL, *ptee = NULL, *outv = NULL; vec_t o = {0};
    *sites = 0; err[0] = 0;
    if (nw < 5 || w[0] != 0x07230203) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    uint32_t bound = w[3];
    if (!(loc = calloc(bound, 4)) || !(ty = calloc(bound, 4)) || !(ptee = calloc(bound, 4)) || !(outv = calloc(bound, 4))) FAIL("out of memory");
    for (uint32_t i = 0; i < bound; i++) loc[i] = ~0u;
    uint32_t t_f32 = 0, fvec[5] = {0}, t_bool = 0, bvec[5] = {0};
    size_t first_fn = nw;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) FAIL("bad instruction at word %zu", i);
        if (op == OpDecorate && len >= 4 && w[i + 2] == DecLocation && w[i + 1] < bound) loc[w[i + 1]] = w[i + 3];
        else if (op == OpTypeFloat && len >= 3 && w[i + 2] == 32 && w[i + 1] < bound) { t_f32 = w[i + 1]; ty[t_f32] = 1; fvec[1] = t_f32; }
        else if (op == OpTypeBool && len >= 2 && w[i + 1] < bound) { t_bool = w[i + 1]; bvec[1] = t_bool; }
        else if (op == OpTypeVector && len >= 4 && w[i + 3] >= 2 && w[i + 3] <= 4 && w[i + 1] < bound) {
            if (t_f32 && w[i + 2] == t_f32) { ty[w[i + 1]] = w[i + 3]; if (!fvec[w[i + 3]]) fvec[w[i + 3]] = w[i + 1]; }
            if (t_bool && w[i + 2] == t_bool && !bvec[w[i + 3]]) bvec[w[i + 3]] = w[i + 1];
        }
        else if (op == OpTypePointer && len >= 4 && w[i + 2] == SCOutput && w[i + 1] < bound) ptee[w[i + 1]] = w[i + 3];
        else if (op == OpVariable && len >= 4 && w[i + 3] == SCOutput && w[i + 1] < bound && w[i + 2] < bound && first_fn == nw) {
            uint32_t pt = ptee[w[i + 1]], n = pt < bound ? ty[pt] : 0;
            if (n && loc[w[i + 2]] != ~0u) outv[w[i + 2]] = n;
        }
        else if (op == OpFunction && first_fn == nw) first_fn = i;
        i += len;
    }
    if (!t_f32) goto none;
    uint32_t nb = bound, mk_bool = 0, mk_bvec[5] = {0}, cmax[5] = {0}, maxbits;
    memcpy(&maxbits, &maxv, 4);
    if (!t_bool) { t_bool = bvec[1] = mk_bool = nb++; }
    for (int n = 2; n <= 4; n++) if (fvec[n] && !bvec[n]) bvec[n] = mk_bvec[n] = nb++;
    for (int n = 1; n <= 4; n++) if (fvec[n]) cmax[n] = nb++;
    if (!put_n(&o, w, 5)) FAIL("out of memory");
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16; const uint32_t *in = w + i;
        if (i == first_fn) {
            if (mk_bool) { uint32_t x[2] = {2u << 16 | OpTypeBool, mk_bool}; if (!put_n(&o, x, 2)) FAIL("out of memory"); }
            for (int n = 2; n <= 4; n++) if (mk_bvec[n]) { uint32_t x[4] = {4u << 16 | OpTypeVector, mk_bvec[n], t_bool, (uint32_t)n}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
            { uint32_t x[4] = {4u << 16 | OpConstant, t_f32, cmax[1], maxbits}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
            for (int n = 2; n <= 4; n++) if (cmax[n]) {
                uint32_t x[7] = {(3u + (uint32_t)n) << 16 | OpConstantComposite, fvec[n], cmax[n], cmax[1], cmax[1], cmax[1], cmax[1]};
                if (!put_n(&o, x, 3 + (size_t)n)) FAIL("out of memory");
            }
        }
        if (i >= first_fn && (op == OpAccessChain || op == OpInBoundsAccessChain) && len == 5 && w[i + 3] < bound && outv[w[i + 3]] > 1 && w[i + 2] < bound)
            outv[w[i + 2]] = 1;   // one component of a vector output
        if (i >= first_fn && op == OpStore && len >= 3 && w[i + 1] < bound && outv[w[i + 1]]) {
            uint32_t n = outv[w[i + 1]], ft = fvec[n], bt = bvec[n], v = w[i + 2];
            if (!ft || !bt || !cmax[n]) FAIL("no %u-component float type for an output store", n);
            uint32_t a = nb++, s = nb++;
            uint32_t x[] = {5u << 16 | OpFOrdGreaterThan, bt, a, v, cmax[n], 6u << 16 | OpSelect, ft, s, a, cmax[n], v};
            if (!put_n(&o, x, sizeof x / 4) || !put_n(&o, in, len)) FAIL("out of memory");
            o.w[o.n - len + 2] = s;
            (*sites)++;
            i += len; continue;
        }
        if (!put_n(&o, in, len)) FAIL("out of memory");
        i += len;
    }
    if (!*sites) goto none;
    o.w[3] = nb;
    free(loc); free(ty); free(ptee); free(outv);
    *out_nw = o.n; return o.w;
none:
    free(loc); free(ty); free(ptee); free(outv); free(o.w); err[0] = 0;
    return NULL;
fail:
    free(loc); free(ty); free(ptee); free(outv); free(o.w);
    return NULL;
#undef FAIL
}

// vka_spv_fout_finite (build 531): a pixel shader's float colour outputs stored as 0 where a component is NaN or infinite. Each OpStore into an Output variable that has a
// Location (whole, or one component through a one-index access chain) stores select(isnan(v) || isinf(v), 0, v) instead of v; the bool types and the zero constants the
// module lacks are added before its first function. Adreno keeps a NaN written to a float target, and later passes (bloom, glare, tone map) spread it over the picture:
// Ocarina of Time's ground mist divides by a summed optical depth that is 0 where the mist's density is 0 (a white cloud, as fixed in upstream Banana Native #662 and in
// Asterwake; this is our own rewrite). *sites: stores rewritten. NULL with err empty: no such store
uint32_t *vka_spv_fout_finite(const uint32_t *w, size_t nw, size_t *out_nw, int *sites, char *err, size_t errn) {
#define FAIL(...) do { snprintf(err, errn, __VA_ARGS__); goto fail; } while (0)
    enum { OpTypeBool = 20, OpConstantNull = 46, OpIsNan = 156, OpIsInf = 157, OpLogicalOr = 166, OpSelect = 169 };
    uint32_t *loc = NULL, *ty = NULL, *ptee = NULL, *outv = NULL; vec_t o = {0};   // ty[id]: components of a 32-bit float type (1..4); outv[id]: components of an Output float pointer we rewrite stores to
    *sites = 0; err[0] = 0;
    if (nw < 5 || w[0] != 0x07230203) { snprintf(err, errn, "not SPIR-V"); return NULL; }
    uint32_t bound = w[3];
    if (!(loc = calloc(bound, 4)) || !(ty = calloc(bound, 4)) || !(ptee = calloc(bound, 4)) || !(outv = calloc(bound, 4))) FAIL("out of memory");
    for (uint32_t i = 0; i < bound; i++) loc[i] = ~0u;
    uint32_t t_f32 = 0, fvec[5] = {0}, t_bool = 0, bvec[5] = {0};
    size_t first_fn = nw;
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16;
        if (!len || i + len > nw) FAIL("bad instruction at word %zu", i);
        if (op == OpDecorate && len >= 4 && w[i + 2] == DecLocation && w[i + 1] < bound) loc[w[i + 1]] = w[i + 3];
        else if (op == OpTypeFloat && len >= 3 && w[i + 2] == 32 && w[i + 1] < bound) { t_f32 = w[i + 1]; ty[t_f32] = 1; fvec[1] = t_f32; }
        else if (op == OpTypeBool && len >= 2 && w[i + 1] < bound) { t_bool = w[i + 1]; bvec[1] = t_bool; }
        else if (op == OpTypeVector && len >= 4 && w[i + 3] >= 2 && w[i + 3] <= 4 && w[i + 1] < bound) {
            if (t_f32 && w[i + 2] == t_f32) { ty[w[i + 1]] = w[i + 3]; if (!fvec[w[i + 3]]) fvec[w[i + 3]] = w[i + 1]; }
            if (t_bool && w[i + 2] == t_bool && !bvec[w[i + 3]]) bvec[w[i + 3]] = w[i + 1];
        }
        else if (op == OpTypePointer && len >= 4 && w[i + 2] == SCOutput && w[i + 1] < bound) ptee[w[i + 1]] = w[i + 3];
        else if (op == OpVariable && len >= 4 && w[i + 3] == SCOutput && w[i + 1] < bound && w[i + 2] < bound && first_fn == nw) {
            uint32_t pt = ptee[w[i + 1]], n = pt < bound ? ty[pt] : 0;
            if (n && loc[w[i + 2]] != ~0u) outv[w[i + 2]] = n;   // (a colour output: a float or float vector with a Location)
        }
        else if (op == OpFunction && first_fn == nw) first_fn = i;
        i += len;
    }
    if (!t_f32) goto none;
    // Which component counts are stored: found while copying; the types are added up front for all four (unused ones cost nothing)
    uint32_t nb = bound, mk_bool = 0, mk_bvec[5] = {0}, zero[5] = {0};
    if (!t_bool) { t_bool = bvec[1] = mk_bool = nb++; }
    for (int n = 2; n <= 4; n++) if (fvec[n] && !bvec[n]) bvec[n] = mk_bvec[n] = nb++;
    for (int n = 1; n <= 4; n++) if (fvec[n]) zero[n] = nb++;
    if (!put_n(&o, w, 5)) FAIL("out of memory");
    for (size_t i = 5; i < nw;) {
        uint32_t op = w[i] & 0xffff, len = w[i] >> 16; const uint32_t *in = w + i;
        if (i == first_fn) {
            if (mk_bool) { uint32_t x[2] = {2u << 16 | OpTypeBool, mk_bool}; if (!put_n(&o, x, 2)) FAIL("out of memory"); }
            for (int n = 2; n <= 4; n++) if (mk_bvec[n]) { uint32_t x[4] = {4u << 16 | OpTypeVector, mk_bvec[n], t_bool, (uint32_t)n}; if (!put_n(&o, x, 4)) FAIL("out of memory"); }
            for (int n = 1; n <= 4; n++) if (zero[n]) { uint32_t x[3] = {3u << 16 | OpConstantNull, fvec[n], zero[n]}; if (!put_n(&o, x, 3)) FAIL("out of memory"); }
        }
        if (i >= first_fn && (op == OpAccessChain || op == OpInBoundsAccessChain) && len == 5 && w[i + 3] < bound && outv[w[i + 3]] > 1 && w[i + 2] < bound)
            outv[w[i + 2]] = 1;   // one component of a vector output
        if (i >= first_fn && op == OpStore && len >= 3 && w[i + 1] < bound && outv[w[i + 1]]) {
            uint32_t n = outv[w[i + 1]], ft = fvec[n], bt = bvec[n], v = w[i + 2];
            if (!ft || !bt || !zero[n]) FAIL("no %u-component float type for an output store", n);
            uint32_t a = nb++, b = nb++, c = nb++, s = nb++;
            uint32_t x[] = {4u << 16 | OpIsNan, bt, a, v, 4u << 16 | OpIsInf, bt, b, v, 5u << 16 | OpLogicalOr, bt, c, a, b, 6u << 16 | OpSelect, ft, s, c, zero[n], v};
            if (!put_n(&o, x, sizeof x / 4) || !put_n(&o, in, len)) FAIL("out of memory");
            o.w[o.n - len + 2] = s;
            (*sites)++;
            i += len; continue;
        }
        if (!put_n(&o, in, len)) FAIL("out of memory");
        i += len;
    }
    if (!*sites) goto none;
    o.w[3] = nb;
    free(loc); free(ty); free(ptee); free(outv);
    *out_nw = o.n; return o.w;
none:
    free(loc); free(ty); free(ptee); free(outv); free(o.w); err[0] = 0;
    return NULL;
fail:
    free(loc); free(ty); free(ptee); free(outv); free(o.w);
    return NULL;
#undef FAIL
}

// See vka_spvpatch.h. The translator writes each part of a size query as a query of its own, so the z is a query nothing reads and, right after it, a copy of the constant 1
uint32_t *vka_spv_size_z(const uint32_t *w, size_t nw, size_t *out_nw, int *sites) {
    enum { CONSTANT = 43, TYPE_VECTOR = 23, TYPE_IMAGE = 25, COPY_OBJECT = 83, EXTRACT = 81, IMAGE = 100, SIZE_LOD = 103, SIZE = 104, LOAD = 61 };
    *sites = 0; *out_nw = 0; if (nw < 6 || !w[3] || w[3] > 1u << 22) return NULL;
    uint32_t bound = w[3], *one = calloc(bound, 4), *vec = calloc(bound, 4), *im3 = calloc(bound, 4), *out = NULL; size_t n = 0; int k = 0;   // one[id]: the type of a constant 1; vec[id]: the part type of a 3-vector; im3[id]: a 3D image type, or a value of one
    if (!one || !vec || !im3) goto end;
    for (int pass = 0; pass < 2; pass++) {   // 0: how many; 1: written
        uint32_t q = 0, qt = 0; if (pass) { if (!k || !(out = malloc((nw + (size_t)k) * 4))) goto end; memcpy(out, w, 20); n = 5; }
        for (size_t i = 5; i < nw;) {
            uint32_t op = w[i] & 0xffff, len = w[i] >> 16; if (!len || i + len > nw) { free(out); out = NULL; goto end; }
            const uint32_t *x = w + i; int hit = 0;
            if (op == CONSTANT && len == 4 && x[2] < bound && x[3] == 1) one[x[2]] = x[1];
            else if (op == TYPE_VECTOR && len == 4 && x[1] < bound && x[3] == 3) vec[x[1]] = x[2];
            else if (op == TYPE_IMAGE && len >= 9 && x[1] < bound && x[3] == 2 && !x[5]) im3[x[1]] = 1;   // (3D, not an array)
            else if ((op == IMAGE || op == LOAD) && len >= 4 && x[1] < bound && x[2] < bound && im3[x[1]]) im3[x[2]] = 1;
            else if (op == COPY_OBJECT && len == 4 && q && x[3] < bound && one[x[3]] == x[1] && vec[qt] == x[1]) hit = 1;
            if (pass) { if (hit) { uint32_t e[5] = {5u << 16 | EXTRACT, x[1], x[2], q, 2}; memcpy(out + n, e, 20); n += 5; } else { memcpy(out + n, x, len * 4ul); n += len; } }
            else if (hit) k++;
            q = 0; if ((op == SIZE_LOD || op == SIZE) && len >= 4 && x[1] < bound && x[3] < bound && vec[x[1]] && im3[x[3]]) { q = x[2]; qt = x[1]; }
            i += len;
        }
    }
    *out_nw = n; *sites = k;
end:
    free(one); free(vec); free(im3); return out;
}

// vka_spv_kill_demote: a pixel shader's early discard ahead of implicit derivatives, made a demotion to a helper invocation. The translator emits an early discard
// (`@P0 KILL`, `@P0 BRA` to one) as a selection whose kill block ends in OpKill and whose other branch is the rest of the shader: the discarded lanes skip the body, so
// implicit derivatives in B run while the quad's lanes are on different branches (undefined in SPIR-V). Both Turnip and Qualcomm's driver read stale or wrong values from the
// discarded lane: mips 5-11 on alpha-tested material permutations (foliage among them) in Elden Ring, their BC1 alpha cut-outs lost, and on Turnip a different picture from
// run to run. Demoting to a helper invocation and continuing through the body keeps the discarded lane in its quad so the survivors' implicit LOD is right (as Metal 2.3's
// discard_fragment does). Taken: a header H (OpSelectionMerge M, OpBranchConditional) to two blocks K and B, K reached only from H and holding nothing but stores to Function
// variables and OpKill (or OpTerminateInvocation), B reached only from H with no OpPhi, M being K or B, neither the merge or continue target of another header (B of none
// when M is K), and some implicit-derivative instruction reachable from B while no block reachable from B has a group or subgroup operation (quad operations included), a
// writing atomic, an invocation interlock or a function call (a helper's part in those is not a live lane's; a callee is not followed), in a fragment entry point's own
// function (not one that is called: its caller would run on). K's OpKill becomes OpDemoteToHelperInvocation and OpBranch B, so the demoted lane runs the body as a helper
// (its stores to memory and its outputs have no effect; its Function variables still update); when M is K, H's merge moves to B; and whenever K appears after B in the
// function, K is moved to just before B (its only dominator is H). The module gets the DemoteToHelperInvocation capability, and below SPIR-V 1.6 the
// SPV_EXT_demote_to_helper_invocation extension. Left alone: a module with a non-fragment entry point, OpIsHelperInvocationEXT or the HelperInvocation built-in (each would
// see the demotion).
enum { KD_Extension = 10, KD_Capability = 17, KD_CapDemote = 5379, KD_Demote = 5380, KD_IsHelper = 5381, KD_ModelFragment = 4, KD_SCFunction = 7, KD_DecBuiltIn = 11,
       KD_BIHelper = 23 };
static int kd_deriv(uint32_t op) {   // takes implicit derivatives across the quad: OpImageSample*ImplicitLod, OpImageQueryLod, OpDPdx … OpFwidthCoarse, the sparse samples
    return op == 87 || op == 89 || op == 91 || op == 93 || op == 105 || (op >= 207 && op <= 215) || op == 305 || op == 307 || op == 309 || op == 311;
}
static int kd_unsafe(uint32_t op) {   // group and subgroup operations, atomics that write, fragment invocation interlocks
    return (op >= 259 && op <= 271) || (op >= 333 && op <= 366) || op == 4421 || op == 4422 || (op >= 4428 && op <= 4432) || (op >= 5000 && op <= 5007) || op == 5110 || op == 5111
        || op == 5296 || op == 5364 || op == 5365 || (op >= 6401 && op <= 6408) || (op >= 228 && op <= 242) || op == 318 || op == 319 || op == 5614 || op == 5615 || op == 6035;
}
// A block: its words [start, end), its terminator's and OpSelectionMerge / OpLoopMerge's words (0: none), its function's id, how many times it is a merge or continue
// target (tgt_hdr: the header, when once), an OpSwitch case literal's words; kill: only stores to Function variables, then OpKill; entry: in an entry point's function
// that is not called
typedef struct {
    uint32_t start, end, term, merge, label, fn, npred, ntgt, tgt_hdr, lit;
    uint8_t deriv, unsafe, phi, kill, entry;
} kd_blk;
static int kd_succ(const uint32_t *w, const kd_blk *b, uint32_t k, uint32_t *out) {   // 1 with b's successor k (its label) in *out, 0 past the last
    uint32_t t = b->term, op = w[t] & 0xffff, len = w[t] >> 16;
    if (op == OpBranch) { if (k || len < 2) return 0; *out = w[t + 1]; return 1; }
    if (op == OpBranchConditional) { if (k >= 2 || len < 4) return 0; *out = w[t + 2 + k]; return 1; }
    if (op != OpSwitch || len < 3) return 0;
    if (!k) { *out = w[t + 2]; return 1; }
    size_t at = 3 + (size_t)(k - 1) * (b->lit + 1) + b->lit;
    if (at >= len) return 0;
    *out = w[t + at]; return 1;
}
uint32_t *vka_spv_kill_demote(const uint32_t *w, size_t nw, size_t *out_nw, int *changed, char *err, size_t errn) {
#define FAIL(...) do { snprintf(err, errn, __VA_ARGS__); goto fail; } while (0)
    static const char ext_name[36] = "SPV_EXT_demote_to_helper_invocation";
    uint8_t *idf = NULL; uint32_t *vt = NULL, *iw = NULL, *bof = NULL, *seen = NULL, *stack = NULL, *role = NULL, *before = NULL, *hmerge = NULL; kd_blk *b = NULL; vec_t o = {0};
    size_t nb = 0, cap = 0; int sites = 0; uint32_t stamp = 0;
    *changed = 0; *out_nw = 0; if (errn) err[0] = 0;
    if (nw < 5 || w[0] != 0x07230203) FAIL("not SPIR-V");
    if (nw > UINT32_MAX) FAIL("module too large");
    uint32_t bound = w[3];
    if (!bound || bound > 0x400000) FAIL("invalid ID bound %u", bound);
    if (!(idf = calloc(bound, 1)) || !(vt = calloc(bound, 4)) || !(iw = calloc(bound, 4)) || !(bof = calloc(bound, 4))) FAIL("out of memory");
    // Pass 1: the module's facts, and its blocks (idf per id: 1 a Function variable, 2 an entry point, 4 a function called)
    size_t after_caps = 0, after_exts = 0; int frag = 0, other = 0, has_cap = 0, has_ext = 0, refuse = 0, in_fn = 0; uint32_t fn = 0, cur = UINT32_MAX, tail = UINT32_MAX;
    for (size_t i = 5; i < nw;) {
        uint32_t len = w[i] >> 16, op = w[i] & 0xffff;
        if (!len || len > nw - i) FAIL("bad instruction at word %zu", i);
        if (op == KD_Capability && len >= 2) { after_caps = i + len; has_cap |= w[i + 1] == KD_CapDemote; }
        else if (op == KD_Extension) { after_exts = i + len; has_ext |= len == 10 && !memcmp(w + i + 1, ext_name, sizeof ext_name); }
        else if (op == OpEntryPoint && len >= 3) { if (w[i + 1] == KD_ModelFragment) frag = 1; else other = 1; if (w[i + 2] < bound) idf[w[i + 2]] |= 2; }
        else if (op == OpDecorate && len >= 4 && w[i + 2] == KD_DecBuiltIn && w[i + 3] == KD_BIHelper) refuse = 1;
        else if (op == KD_IsHelper) refuse = 1;
        else if (op == OpFunctionCall && len >= 4 && w[i + 3] < bound) idf[w[i + 3]] |= 4;
        else if (op == OpTypeInt && len >= 3 && w[i + 1] < bound) iw[w[i + 1]] = w[i + 2];
        else if (op == OpVariable && len >= 4 && w[i + 2] < bound && w[i + 3] == KD_SCFunction) idf[w[i + 2]] |= 1;
        if ((op == OpUndef || (op >= OpConstantTrue && op <= OpSpecConstantOp) || (in_fn && !no_result(op))) && len >= 3 && w[i + 2] < bound) vt[w[i + 2]] = w[i + 1];
        if (op == OpFunction) { if (in_fn || len < 3 || !w[i + 2] || w[i + 2] >= bound) FAIL("bad OpFunction at word %zu", i); in_fn = 1; fn = w[i + 2]; }
        else if (op == OpLabel) {
            if (!in_fn || len < 2 || !w[i + 1] || w[i + 1] >= bound || bof[w[i + 1]]) FAIL("bad OpLabel at word %zu", i);
            if (cur != UINT32_MAX) FAIL("block %u without a terminator", b[cur].label);
            if (tail != UINT32_MAX) b[tail].end = (uint32_t)i;
            if (nb == cap) { size_t c = cap ? 2 * cap : 256; kd_blk *p = realloc(b, c * sizeof *b); if (!p) FAIL("out of memory"); b = p; cap = c; }
            memset(&b[nb], 0, sizeof *b);
            b[nb].start = (uint32_t)i; b[nb].label = w[i + 1]; b[nb].fn = fn; b[nb].kill = 1; b[nb].lit = 1;
            bof[w[i + 1]] = (uint32_t)nb + 1; cur = tail = (uint32_t)nb++;
        } else if (op == OpFunctionEnd) {
            if (!in_fn || cur != UINT32_MAX) FAIL("bad OpFunctionEnd at word %zu", i);
            if (tail != UINT32_MAX) b[tail].end = (uint32_t)i;
            in_fn = 0; tail = UINT32_MAX;
        } else if (cur != UINT32_MAX) {   // inside a block, before its terminator
            kd_blk *k = &b[cur];
            k->phi |= op == OpPhi; k->deriv |= kd_deriv(op); k->unsafe |= kd_unsafe(op) || op == OpFunctionCall;
            if (op == OpSelectionMerge || op == OpLoopMerge) k->merge = (uint32_t)i;
            if (!(op == OpStore && len >= 3 && w[i + 1] < bound && (idf[w[i + 1]] & 1)) && !((op == OpKill || op == OpTerminateInvocation) && len == 1)) k->kill = 0;
            if (is_term(op)) {
                if ((op == OpBranch && len < 2) || (op == OpBranchConditional && len < 4) || (op == OpSwitch && len < 3)) FAIL("bad terminator at word %zu", i);
                k->term = (uint32_t)i; cur = UINT32_MAX;
                if (op == OpSwitch && len >= 3) {   // a case's literal: one word for a selector of up to 32 bits, two for 64
                    uint32_t t = w[i + 1] < bound ? vt[w[i + 1]] : 0, bits = t < bound ? iw[t] : 0;
                    if (!bits || bits > 64) FAIL("OpSwitch at word %zu: selector of unknown width", i);
                    k->lit = bits > 32 ? 2 : 1;
                    if ((len - 3) % (k->lit + 1)) FAIL("bad OpSwitch at word %zu", i);
                }
            }
        }
        i += len;
    }
    if (in_fn) FAIL("function without OpFunctionEnd");
    for (uint32_t j = 0; j < nb; j++) b[j].entry = (idf[b[j].fn] & 6) == 2;
    if (!frag || other || refuse || !nb) goto none;
    if (!after_caps) FAIL("no OpCapability");
    // Pass 2: predecessors, and the merge and continue targets
    for (uint32_t j = 0; j < nb; j++) {
        uint32_t s;
        for (uint32_t k = 0; kd_succ(w, &b[j], k, &s); k++) {
            if (!s || s >= bound || !bof[s] || b[bof[s] - 1].fn != b[j].fn) FAIL("block %u branches to %u, not a block of its function", b[j].label, s);
            b[bof[s] - 1].npred++;
        }
        if (!b[j].merge) continue;
        uint32_t m = b[j].merge, n = (w[m] & 0xffff) == OpLoopMerge ? 2 : 1;
        for (uint32_t x = 0; x < n; x++) {
            uint32_t t = (w[m] >> 16) > 1 + x ? w[m + 1 + x] : 0;
            if (!t || t >= bound || !bof[t] || b[bof[t] - 1].fn != b[j].fn) FAIL("block %u merges to %u, not a block of its function", b[j].label, t);
            kd_blk *k = &b[bof[t] - 1]; k->ntgt++; k->tgt_hdr = j;
        }
    }
    // Pass 3: the sites (role[K] = B's index + 1; role[H] = the merge's new label when it moves; before[B] = K's index + 1 when K moves before B)
    if (!(seen = calloc(nb, 4)) || !(stack = malloc(nb * 4)) || !(role = calloc(nb, 4)) || !(before = calloc(nb, 4)) || !(hmerge = calloc(nb, 4))) FAIL("out of memory");
    for (uint32_t h = 0; h < nb; h++) {
        uint32_t t = b[h].term, m = b[h].merge;
        if (!b[h].entry || (w[t] & 0xffff) != OpBranchConditional || (w[t] >> 16) < 4 || !m || (w[m] & 0xffff) != OpSelectionMerge || (w[m] >> 16) < 3 || m + (w[m] >> 16) != t) continue;
        uint32_t M = w[m + 1];
        for (int side = 0; side < 2; side++) {
            uint32_t kl = w[t + 2 + side], bl = w[t + 3 - side], ki = bof[kl] - 1, bi = bof[bl] - 1;
            if (kl == bl || ki == h || bi == h || (M != kl && M != bl)) continue;
            const kd_blk *K = &b[ki], *B = &b[bi];
            if (!K->kill || K->npred != 1 || (K->ntgt && !(M == kl && K->ntgt == 1 && K->tgt_hdr == h))) continue;
            if (B->npred != 1 || B->phi || (M == bl ? !(B->ntgt == 1 && B->tgt_hdr == h) : B->ntgt != 0)) continue;
            int deriv = 0, unsafe = 0; size_t sp = 0;   // everything the demoted lane runs from B on
            stack[sp++] = bi; seen[bi] = ++stamp;
            while (sp && !unsafe) {
                const kd_blk *x = &b[stack[--sp]]; uint32_t s;
                deriv |= x->deriv; unsafe |= x->unsafe;
                for (uint32_t k = 0; kd_succ(w, x, k, &s); k++) if (seen[bof[s] - 1] != stamp) { seen[bof[s] - 1] = stamp; stack[sp++] = bof[s] - 1; }
            }
            if (!deriv || unsafe) continue;
            role[ki] = bi + 1;
            if (M == kl) hmerge[h] = bl;
            if (K->start > B->start) before[bi] = ki + 1;
            sites++;
            break;
        }
    }
    if (!sites) goto none;
    // Pass 4: the module with each site rewritten, and the capability (and extension) declared
    int need_ext = w[1] < 0x00010600u && !has_ext;
    uint32_t xcap[2] = {2u << 16 | KD_Capability, KD_CapDemote}, xext[10] = {10u << 16 | KD_Extension};
    memcpy(xext + 1, ext_name, sizeof ext_name);
    int ok = put_n(&o, w, 5);
    for (size_t i = 5, j = 0; ok && i < nw;) {
        if (i == after_caps) {
            if (!has_cap) ok = put_n(&o, xcap, 2);
            if (ok && need_ext && !after_exts) ok = put_n(&o, xext, 10);
        }
        if (ok && i == after_exts && need_ext) ok = put_n(&o, xext, 10);
        if (j < nb && i == b[j].start) {
            for (int pass = 0; pass < 2 && ok; pass++) {   // a moved K before its B, then the block itself (unless it is a moved K)
                uint32_t x = pass ? (uint32_t)j : before[j] ? before[j] - 1 : UINT32_MAX;
                if (x == UINT32_MAX || (pass && role[x] && before[role[x] - 1] == x + 1)) continue;
                const kd_blk *k = &b[x]; size_t at = o.n;
                if (role[x]) {
                    uint32_t y[3] = {1u << 16 | KD_Demote, 2u << 16 | OpBranch, b[role[x] - 1].label};
                    ok = put_n(&o, w + k->start, k->term - k->start) && put_n(&o, y, 3) && put_n(&o, w + k->term + 1, k->end - k->term - 1);
                } else {
                    ok = put_n(&o, w + k->start, k->end - k->start);
                    if (ok && hmerge[x]) o.w[at + (k->merge - k->start) + 1] = hmerge[x];
                }
            }
            i = b[j].end; j++; continue;
        }
        uint32_t len = w[i] >> 16;
        ok = ok && put_n(&o, w + i, len); i += len;
    }
    if (!ok) FAIL("out of memory");
    free(idf); free(vt); free(iw); free(bof); free(seen); free(stack); free(role); free(before); free(hmerge); free(b);
    *changed = sites; *out_nw = o.n; return o.w;
none:
    free(idf); free(vt); free(iw); free(bof); free(seen); free(stack); free(role); free(before); free(hmerge); free(b);
    return NULL;
fail:
    free(idf); free(vt); free(iw); free(bof); free(seen); free(stack); free(role); free(before); free(hmerge); free(b); free(o.w);
    return NULL;
#undef FAIL
}

