# Patches for the Mesa 944ddb8 test driver

The same four Thor patches as `../patches`, for a test build of Turnip at Mesa commit 944ddb88a181 (the commit Asterwake bundles since
its 0.3.51-aw186; it measured Ocarina of Time's Hyrule Field at about 16 fps on 01638af and 18-20 fps on 944ddb8, 2026-11-30). No
`build-id.txt`: another Mesa commit compiles other shaders, so this driver keeps its own pipeline cache key (one cold start).

Built from the Actions tab: Run workflow with `mesa_commit` 944ddb88a181fdc2b9545e17356b00854f2f2518 and `thor_patches` patches-944ddb8.

**Shaders rebuilt every start on this driver (2026-12-07, builds 523-525).** With patch 0001's used-only write on (`DM_VK_PCACHE_COMPACT`, default 1) the same pipelines were compiled again at every start on 944ddb8, never on 01638af585 p4: the compute pipelines `ced70c3677c1e765`, `9ed48d1011f1b48b` and `c109d8aafce9a7f3` in every 944ddb8 log, a prewarm hold of 31.5 s. With `DM_VK_PCACHE_COMPACT=0` (the whole cache written) the next start compiled none of them and the hold took 4.4 s. Likely cause, not traced in Mesa: on 944ddb8 a live pipeline no longer holds a reference to its cache objects, so the used-only write (reference count over 1) drops them. At the same build and resolution the two drivers ran alike (24.7 fps at about 2,200 draws on both), so the bundled driver stays 01638af585; a 944ddb8 build that is to be the default needs this fixed first.

**Correction (2026-12-07, build 526):** `DM_VK_PCACHE_COMPACT=0` does not fix it. A later run with it on compiled the same three compute pipelines again (98, 162, 207 ms), held 29.1 s at the start (32 of 4,004 prewarm records cold) and spent 24 s building 94 pipelines in 92 long frames while riding through Hyrule Field. The one clean run with it was in an area whose pipelines the previous run had just written. The cause is still open; this driver is not to be recommended until it is found.
