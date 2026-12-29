The Thor Max driver's patches (`../patches`) plus two from Asterwake 1.1.0 (`android/tools/thor-turnip/`, GPL; Mesa's code is MIT), for a test build
(the workflow's `thor_patches` input: `patches-mem`, build 618, run 271). No driver suffix: the driver keeps the bundled one's name, so it replaces it in place and keeps
its pipeline cache (the file is named after the driver's folder, and `build-id.txt` pins the cache key); with a suffix (run 270) the first run starts cold. They move to `../patches` once a run on the AYN Thor Max shows them working.

- `0006-tu-one-copy-of-each-shader-binary.patch` (Asterwake `shader-memory.patch`): Turnip kept each compiled shader's code twice, in its GPU buffer and in a heap copy
  only the pipeline cache's save reads later; the heap copy is freed and the save reads the buffer's mapping. A vertex shader whose binning variant is the shader itself
  (`0003`, with `TU_DEBUG=sysmem`) is uploaded once instead of twice.
- `0008-ir3-spill-tables-for-live-values-only.patch` (Asterwake `spill-memory.patch`; its blob `index` line dropped): the register allocator's spill pass kept a
  next-use distance for every definition in every block; only the live-in and live-out ones are kept now (the rest were UINT_MAX). Same code out; a large shader
  took 1 GB in so many mappings that a few compiled at once ran into the process's map limit.

Both are listed as runtime-only in `build-id.txt` (the pipeline cache key stays).

Not here: Asterwake's `compute-state.patch` (a compute program already bound is not emitted again). It reads `tu_cmd_state::compute_program_stale`, which
Mesa 01638af585 does not have (run 269: `no member named 'compute_program_stale' in 'tu_cmd_state'`); without that Mesa's source at hand, where else the
compute program's registers may be written is not known, so it is left out rather than guessed.
