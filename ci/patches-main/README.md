# Patches for Turnip at Mesa main of 2026-12-20

The Thor patches of `../patches` that apply to Mesa main at a9441627c9a2 (2026-12-21 01:21 UTC), for the driver Alpine bundles from build 692:
0001 (pipeline cache used-only write), 0002 (release oversized command stream BOs), 0003 (no binning vertex shaders under sysmem),
0006 (one copy of each shader binary) and 0008 (ir3 spill tables for live values only).

Left out: 0004, 0005 and 0009, the occlusion query wait patches. Upstream reworked occlusion queries since 01638af585 (a788d2fe splits the
sample counting pair out of query begin and end, a51bb292 counts queries outside render passes around each tile, 98d11362 waits for pending
query writes before a reset), and the three no longer apply. Alpine's Ocarina of Time bundle runs with `DM_VK_OCCLUSION=0`, so its draws do
not use occlusion queries; `V.query_draw_count` (the `[tu-oq-wfi]` driver tag) stays off on this driver.

Added for build 828, both from Evenwake's driver: 0010 (an image goes to Android without a queue submission; driverInfo says `[tu-sync-copy]`,
and Alpine then presents outside its queue lock, `DM_VK_PRESENT_FREE`) and 0011 (the RB's static registers are written by the render thread
alone; the binning thread's writes are refused, with a kernel interrupt for each command buffer on the Adreno 740). Evenwake's third one, the
context flag for power constraints, is left out: Alpine sets it from the host (`DM_VK_KGSL_FILTER`).

`build-id.txt` pins the pipeline cache key of build 692's driver (p5): 0010 and 0011 change no compiled shader, so nothing is built again.

Watch for (from the 944ddb8 test, `../patches-944ddb8/README.md`): on Mesa 944ddb8 the same pipelines were compiled again at every start,
with patch 0001 on or off; the cause was not found. If a second start on this driver compiles again what the first one did, that came back.

Why: the player reported fewer stutters on Asterwake aw605, which bundles a newer Turnip (944ddb8 with its own patches), than on Alpine with
01638af585 (2026-12-20).
