// SPIR-V rewrites made by the replay at pipeline time (vka_spvpatch.c). Plain C, no Vulkan
#pragma once
#include <stddef.h>
#include <stdint.h>
// The vertex module w (nw words) with the vec4 float Input variables at the locations of umask retyped as uvec4 and those of smask as ivec4, every load of them bit-cast back
// to float: the shader then sees the integer register bits Maxwell's fetch gives an integer format. A malloc'd copy (*out_nw words), or NULL with the reason in err
uint32_t *vka_spv_vin_retype(const uint32_t *w, size_t nw, uint32_t umask, uint32_t smask, size_t *out_nw, char *err, size_t errn);
// Subgroup operations and built-ins rewritten as subgroups of one invocation, for a stage the device runs none in (vka_spvpatch.c). A malloc'd copy (*out_nw words,
// *changed = 1), NULL with err empty when the module has none, NULL with the reason in err when it cannot be rewritten
uint32_t *vka_spv_subgroup_single(const uint32_t *w, size_t nw, size_t *out_nw, int *changed, char *err, size_t errn);
int vka_spv_replay_slots(uint32_t *w, size_t nw, uint32_t slots, uint32_t gaps);   // DM_VK_REPLAY_SLOTS / _GAPS into a replayed module, in place
int vka_spv_replay_flat(uint32_t *w, size_t nw, uint32_t on);   // the replay's flat window (dm_gmem_flat): 0 slots, 1 one delta, 2 by window; 1 when the module has it
extern int vka_spv_keep_wave;   // 1 (default): vka_spv_subgroup_single leaves results named "dm_wave" (the raw-load replay's subgroup operations)
uint32_t *vka_spv_subgroup_single_keep(const uint32_t *w, size_t nw, size_t *out_nw, int *changed, char *err, size_t errn, int keep_wave);   // keep_wave: leave them
// 1 when module w (nw words) decorates BuiltIn SubgroupId or NumSubgroups: it addresses whole subgroups, which vka_spv_subgroup_single leaves as the device has them
int vka_spv_subgroup_rows(const uint32_t *w, size_t nw);
// A geometry shader's memory writes, counted (the return; -1 with err on failure) and, with out and a count above 0, the module with each of them made only by the run of
// the shader that first claims its primitive in the storage buffer at set 0 binding (zeroed for each draw, a word per primitive), malloc'd (*out_nw words): vka_spvpatch.c
int vka_spv_gs_claim(const uint32_t *w, size_t nw, uint32_t binding, uint32_t **out, size_t *out_nw, char *err, size_t errn);
// A pixel shader's float colour outputs at the locations of umask / smask as unsigned / signed integers of their bits (each store bit-cast), for integer attachments: malloc'd
// (*out_nw words), NULL with the reason in err (vka_spvpatch.c)
uint32_t *vka_spv_fout_retype(const uint32_t *w, size_t nw, uint32_t umask, uint32_t smask, size_t *out_nw, char *err, size_t errn);
// A compute-like module's specialization constants made plain constants, SpecId spec_id taking value, when it reads a subgroup lane built-in (Qualcomm's driver reads the
// lane as 0 in such a module that has any specialization constant): malloc'd (*out_nw words), NULL when there is nothing to do or it cannot (vka_spvpatch.c)
uint32_t *vka_spv_spec_freeze(const uint32_t *w, size_t nw, uint32_t spec_id, uint32_t value, size_t *out_nw);
// The module's float storage images of unknown format at set 0 bindings base + n (n in umask / smask) as images of uint / int sampled type, each read and written texel
// bit-cast, for integer textures bound to them (a formatted surface access moves register bits the texture's format reads): malloc'd (*out_nw words), NULL with the reason in err
uint32_t *vka_spv_img_retype(const uint32_t *w, size_t nw, uint32_t base, uint64_t umask, uint64_t smask, size_t *out_nw, char *err, size_t errn);
// An instanced variant of a vertex or pixel shader: reads of the uniform block at `binding` moved by a per-instance offset (a uint vertex input at `loc`, passed flat to
// the pixel shader), malloc'd (*out_nw words), NULL with the reason in err (vka_spvpatch.c)
uint32_t *vka_spv_instance(const uint32_t *w, size_t nw, uint32_t binding, uint32_t loc, size_t *out_nw, char *err, size_t errn);
// A geometry shader with outputs added for the pixel shader's inputs it does not write, each copied from the vertex shader's output at the same location for the vertex
// emitted (or null when the vertex shader has none): the passthrough copies a shader translated alone lacks (vka_spvpatch.c). A malloc'd copy (*out_nw words; *copied /
// *nulled the locations added); NULL with err empty when the pixel shader reads nothing more, NULL with the reason in err when it cannot be made
uint32_t *vka_spv_gs_link(const uint32_t *gw, size_t gn, const uint32_t *vw, size_t vn, const uint32_t *fw, size_t fn, uint32_t *copied, uint32_t *nulled, size_t *out_nw, char *err, size_t errn);
// A geometry shader that may emit nothing for a primitive made to emit one degenerate primitive instead (Adreno's binning pass; vka_spvpatch.c). NULL with err empty: nothing to do
uint32_t *vka_spv_gs_fill(const uint32_t *w, size_t nw, size_t *out_nw, char *err, size_t errn);
// A pixel shader's colour outputs: the components each location's stores can write (bit c of comp[loc]), for the colour write mask: 0, or -1 when the module is not read
int vka_spv_fout_comps(const uint32_t *w, size_t nw, uint8_t comp[8]);
// Texture-use feedback for the texture pool (vka_spvpatch.c vka_spv_pool_fb): before each read of the pool (a one-index access chain into the sampled-image array at set
// `set` binding `tex_binding`) the module sets bit (id & 31) of word id >> 5 of a storage buffer at set `fb_set` binding `fb_binding`, id the index's low 20 bits: an atomic
// OR when a load finds the bit clear. flags: VKA_PFB_VTX_STORES (the device has vertexPipelineStoresAndAtomics: vertex, tessellation and geometry modules may take it),
// VKA_PFB_EARLY (a pixel shader whose tests can give the same result early gets EarlyFragmentTests: its stores would otherwise move its depth test after shading).
// alpha_spec: the SpecId of the alpha test's function (DMSH_VK_SPEC_ALPHA_FUNC). A malloc'd copy (*out_nw words; *sites the reads given code; *early 0 no mode added,
// 1 added and right for every pipeline without alpha to coverage, 2 added and right only with the alpha test off too); NULL with err empty when the module reads no pool,
// NULL with the reason in err when it cannot take the code (the module is then used as it is: its pool reads report nothing)
enum { VKA_PFB_VTX_STORES = 1, VKA_PFB_EARLY = 2 };
uint32_t *vka_spv_pool_fb(const uint32_t *w, size_t nw, uint32_t set, uint32_t tex_binding, uint32_t fb_set, uint32_t fb_binding, unsigned flags, uint32_t alpha_spec, size_t *out_nw, int *sites, int *early, char *err, size_t errn);
// A pixel shader's user inputs moved to other locations, or made constant, for another earlier stage than its own (vka_spvpatch.c vka_spv_input_remap): the input at location
// L < 16 moves to nibble L of map, or with nibble 0xf becomes a Private (0, 0, 0, 1). A malloc'd copy (*out_nw words; *moved / *consts the original locations of each kind);
// NULL with err empty when nothing changes, NULL with the reason in err when it cannot be made
uint32_t *vka_spv_input_remap(const uint32_t *w, size_t nw, uint64_t map, size_t *out_nw, uint32_t *moved, uint32_t *consts, char *err, size_t errn);
// The memory pool table's entry of the translator's raw global-memory helpers kept in registers (vka_spvpatch.c vka_spv_gmem_cache): every load of words 0..5 of the
// table entry a Private index variable names (start, end, delta) reads six Private copies instead, refilled after each store of that index and once at each entry point.
// A malloc'd copy (*out_nw words; *loads the table loads it replaced); NULL with err empty when the module has no such loads, NULL with the reason in err when it cannot be made
uint32_t *vka_spv_gmem_cache(const uint32_t *w, size_t nw, size_t *out_nw, int *loads, char *err, size_t errn);
// The raw global-memory helpers' calls sunk to their first use (vka_spvpatch.c vka_spv_sink_helpers): in the entry points' blocks, every instruction without side effects,
// and each call to a raw global-memory helper with the loads of its Private outputs that follow it, moves down to just before the first instruction that uses it.
// A malloc'd copy (*out_nw words; *moved the units moved); NULL with err empty when nothing moves, NULL with the reason in err when it cannot be made
uint32_t *vka_spv_sink_helpers(const uint32_t *w, size_t nw, size_t *out_nw, int *moved, char *err, size_t errn);
// The raw lookups' fine hint word given the page map's entry (vka_spvpatch.c vka_spv_gmem_direct, vka_gmem.h vka_gmem_direct): each load of table[(fch & 8191) * 8 + 7]
// is followed by the page map's lookup; → the rewritten module (malloc'd; *sites the loads rewritten), NULL when there is none (err empty) or on an error (err set)
uint32_t *vka_spv_gmem_direct(const uint32_t *w, size_t nw, size_t *out_nw, int *sites, char *err, size_t errn);
// The translator's shuffles of a lane of the invocation's own 32-lane half ((lane & ~31) | k, k constant) as two broadcasts and a select (vka_spvpatch.c
// vka_spv_half_bcast): Turnip made each a loop of 32 rotates. For subgroups of 32 or 64 lanes. NULL with err empty: nothing to rewrite
uint32_t *vka_spv_half_bcast(const uint32_t *w, size_t nw, size_t *out_nw, int *sites, char *err, size_t errn);
// The depth of a 3D texture where the shader has 1 for it: a size query on a slot the translator took for 2D gives 1 as its z, and the build then made the slot 3D
// (vk_android_spv.py query_dim3), its x and y right and the 1 left as it was. The third part of the query's own result in its place. *sites: how many. NULL: nothing to rewrite
uint32_t *vka_spv_size_z(const uint32_t *w, size_t nw, size_t *out_nw, int *sites);

// preserve the rounding of arithmetic feeding a translated FragDepth store. NULL if no decorations are needed.
uint32_t *vka_spv_precise_depth(const uint32_t *words, size_t count, size_t *out_count);
// NonUniform on a module's dynamically indexed sampled-image arrays outside the texture pool (set pool_set bindings pool_tex / pool_smp), for the game profile's
// nonuniform_texture_arrays (vka_spvpatch.c vka_spv_nonuniform): only decorations, capabilities and the extension added. A malloc'd copy (*out_nw words), NULL with
// err empty when there is nothing to add, NULL with the reason in err when refused (c->refused). c: sites taken, decorations / capabilities / extension added, dynamic
// chains into the pool and into other arrays left alone. pool_too: the pool's textures and samplers are sites as well (c->pool counts them all the same)
typedef struct { int sites, decorated, caps, ext, pool, skipped, refused; } vka_nu_count;
uint32_t *vka_spv_nonuniform(const uint32_t *w, size_t nw, uint32_t pool_set, uint32_t pool_tex, uint32_t pool_smp, int pool_too, size_t *out_nw, vka_nu_count *c, char *err, size_t errn);
// A module whose only 64-bit integers make physical-storage-buffer pointers from two 32-bit words, rewritten without them for a device that has no shaderInt64 (SPIR-V 1.5:
// OpBitcast from the vector to the pointer). NULL with *changed 0: nothing to do or not this case (the module as it is)
uint32_t *vka_spv_no_int64(const uint32_t *w, size_t nw, size_t *out_nw, int *changed, char *err, size_t errn);
int vka_spv_declares_int64(const uint32_t *w, size_t nw);   // 1 = the module declares the Int64 capability
// A pixel shader's float colour outputs stored as 0 where a component is NaN or infinite (vka_spvpatch.c vka_spv_fout_finite; DM_VK_FS_NAN_ZERO). A malloc'd copy
// (*out_nw words, *sites stores rewritten); NULL with err empty when it stores no float colour output, NULL with the reason in err when refused
uint32_t *vka_spv_fout_finite(const uint32_t *w, size_t nw, size_t *out_nw, int *sites, char *err, size_t errn);
// A pixel shader's float colour outputs stored no higher than maxv (vka_spvpatch.c vka_spv_fout_clamp; DM_VK_FS_CLAMP). A malloc'd copy, NULL with err empty when there is no such store
uint32_t *vka_spv_fout_clamp(const uint32_t *w, size_t nw, float maxv, size_t *out_nw, int *sites, char *err, size_t errn);

// Reuse the last matching guest-pool entry in a module's wide raw memory loads.
// Returns an owned rewritten module, or NULL to retain the original.
uint32_t *vka_spv_gmem_one(const uint32_t *w, size_t nw, size_t *out_nw, int *nfn, char *err, size_t errn);   // the raw lookups with one entry over the guest block (vka_flat_mode 1): no hints, no search
uint32_t *vka_spv_rawload(const uint32_t *w, size_t nw, size_t *out_nw, int *calls, char *err, size_t errn);

// A compute module's float adds to memory (each a compare-and-swap retry loop) added up over the subgroup first where every lane adds to the same word (vka_spv_fadd.c,
// DM_VK_FADD_REDUCE). A malloc'd copy (*out_nw words, *sites the loops changed, *left loops of that look not taken); NULL with err empty when there is nothing to change,
// NULL with the reason in err when the module cannot be read
uint32_t *vka_spv_fadd_reduce(const uint32_t *w, size_t nw, size_t *out_nw, int *sites, int *left, char *err, size_t errn);

// A pixel shader's shuffles to the neighbours in its quad, (lane & 31) ^ k, as quad swaps (vka_spv_quadswap.c, DM_VK_QUAD_SWAP). A malloc'd copy (*sites the shuffles
// changed, *left those left); NULL with err empty when there is nothing to change, NULL with the reason in err when the module cannot be read
uint32_t *vka_spv_quad_swap(const uint32_t *w, size_t nw, size_t *out_nw, int *sites, int *left, char *err, size_t errn);
// A pixel shader's early discards ahead of implicit derivatives (an OpKill block of a selection whose other branch reaches them) made demotions to a helper invocation, which
// stays in its quad for the survivors' derivatives as Metal's discard_fragment does (vka_spvpatch.c vka_spv_kill_demote): a malloc'd copy (*out_nw words, *changed the sites
// rewritten); NULL with err empty when there is nothing to do, NULL with the reason in err when the module cannot be read. Idempotent
uint32_t *vka_spv_kill_demote(const uint32_t *w, size_t nw, size_t *out_nw, int *changed, char *err, size_t errn);
