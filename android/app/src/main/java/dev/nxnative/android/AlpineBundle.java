package dev.nxnative.android;

import android.app.ActivityManager;
import android.content.Context;
import android.content.SharedPreferences;
import android.util.Log;

import java.io.InputStream;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;

/**
 * The Alpine test bundle (BuildConfig.NX_ALPINE): what a tester's build carries so that every tester plays with the same settings and driver as the reports.
 *  - The GPU driver built with the APK (-PnxBundleDriver, assets/drivers/<zip>) is installed once and becomes the default driver when the player has picked none
 *    (a game's own pick and a recommended driver still win; GpuDriver.selected).
 *  - Ocarina of Time's tuned environment (defaults): lines before Advanced, env.txt and Extra environment, so any of those wins; every start logs them as env lines.
 */
final class AlpineBundle {
    private AlpineBundle() {}

    static final String OOT = "0400486024DEC000";
    static final String STAR_FOX = "0400E88025B1A000";
    /** Star Fox (2.0.701): a frame is copied to the screen after its GPU work is done, as Ocarina of Time's. By the queue's order the present held the queue's lock for
     *  24-55 ms a frame (vkQueuePresentKHR) and a frame reached the screen 52-102 ms after its last submission (2.0.700, Thor Max), against 9-36 ms in Ocarina of Time */
    static final List<String> STAR_FOX_DEFAULTS = Arrays.asList("DM_VK_PRESENT_ORDER=0", "DM_VI_HISTORY_GRID=2");

    static final String KART = "0400C3F00006E000";
    /**
     * Mario Kart World (2.0.710): its races on the Thor Max ran at 34-50 fps at 720p in the first log (2.0.709) with the recording thread at 15-22 ms a frame, 4 of a draw's
     * 7.7 us in descriptor writes (3.2 in its images), and the GPU at its highest clock with time left. So: what Ocarina of Time's bundle has had for that thread since
     * build 568 (larger view, sampler and class memos; a removed texture forgetting only its own views; only changed descriptors pushed; no mesh workgroup copies), its
     * thread classes and short yields (15,000 yields in 5 s here too), and memory given back off the frame path
     */
    static final List<String> KART_DEFAULTS = Arrays.asList("DM_VK_REPLAY_HOT=1", "DM_VK_TEX_SCOPED=1", "DM_VK_PUSH_DELTA=1", "DM_VK_MESH_STATS=0", "DM_QOS_MAP=1",
            "DM_SHORT_YIELD_THREADS=main,BaseProcExecutor,ModuleSystemWorker,WorkerMgr", "DM_VK_UNPLACE_ASYNC=1",
            // (2.0.711) one frame in 900 timed pass by pass, for the log: with 710 the recording fell to 5.3 us a draw and the GPU (19 ms a frame at 1,650 draws) is what holds races
            "DM_VK_GPUPROF=900",
            // (2.0.716) the recording thread on the fastest core: 4.1-4.8 us a draw there against 6.3-6.6 on any, in turns of 10 s through one race (2.0.715's log)
            "DM_VK_AFF_TOP=1", "DM_VK_TU_TUNE=1");

    static final String BANANZA = "040074A01BF12000";
    /**
     * Donkey Kong Bananza (2.0.734), before its first run here. Banana Native's runs on a 12 GB AYN Thor with Turnip (its game note, 2026-12-21): 5,000-7,650 draws a frame in the
     * opening, 18 ms a frame to record, 24-32 ms of GPU time, 25-29 fps at 1080p. So the recording thread's tuning and thread classes Mario Kart World's bundle has, a present
     * after its frame's GPU work, one compile at a time in play (more at once lost the device on the Adreno 740) and breadcrumbs (the game's note has GPU losses open).
     * Not the short yields: this game's thread names are not known here yet.
     * Instanced draws from 2.0.738: the Freezer Layer draws 10,000-16,000 times a frame, 39-50 % of them the mesh of the draw before (thousands of cubes of 36 vertices), at 2.3-2.8 us
     * of GPU and 2.5 us of recording each, 18-25 fps (log of 2.0.735, 2026-12-23). Ocarina of Time has had them on the same phone since its first bundle.
     * Not geometry runs (DM_VK_GEO_RUNS, on in 2.0.739 alone): each piece of ground has its mesh in a memory pool of its own, so 0 % of the draws joined, for 3 ms more recording a
     * frame at 10,000 draws. So such draws skip the walk instead (DM_VK_MESH_FAST, from
     * 2.0.742). Fewer splits of a pass (DM_VK_CHUNK_TUNE) were measured in 2.0.741: 0.06 ms a frame, +- 0.27, nothing. The render mode was
     * measured there (DM_VK_TU_TUNE, 2.0.738): Turnip's own choice and straight to memory are the same within 0.2 ms, so it is left alone
     */
    static final List<String> BANANZA_DEFAULTS = Arrays.asList("DM_VK_REPLAY_HOT=1", "DM_VK_TEX_SCOPED=1", "DM_VK_PUSH_DELTA=1", "DM_VK_MESH_STATS=0", "DM_QOS_MAP=1",
            "DM_VK_UNPLACE_ASYNC=1", "DM_VK_AFF_TOP=1", "DM_VK_PRESENT_ORDER=0", "DM_VK_PSO_SLOTS=1", "DM_VK_CRUMBS=1", "DM_VK_GPUPROF=450",
            "DM_VK_INSTANCE=1", "DM_VK_INSTANCE_VS=1", "DM_VK_MESH_FAST=1");

    static final String POKOPIA = "0400A3A01EE4C000";
    /**
     * Pokemon Pokopia (2.0.745), before its first run here. Banana Native's runs on an AYN Thor with Turnip: about 59 fps in the first area (its game note, 2026-12-19, 3.0.0). The recording
     * thread's tuning, a present after its frame's GPU work, one compile at a time in play and breadcrumbs, as Donkey Kong Bananza began with. Not the switches that join or shorten draws
     * (DM_VK_INSTANCE, DM_VK_MESH_FAST): nobody has looked at this game's picture with them
     */
    static final List<String> POKOPIA_DEFAULTS = Arrays.asList("DM_VK_REPLAY_HOT=1", "DM_VK_TEX_SCOPED=1", "DM_VK_PUSH_DELTA=1", "DM_VK_MESH_STATS=0", "DM_QOS_MAP=1",
            "DM_VK_UNPLACE_ASYNC=1", "DM_VK_AFF_TOP=1", "DM_VK_PRESENT_ORDER=0", "DM_VK_PSO_SLOTS=1", "DM_VK_CRUMBS=1", "DM_VK_GPUPROF=450");

    /**
     * Pokemon Pokopia by the phone's memory (2.0.773; players' reports: it closes on phones of 12 GB and less). On the 16 GB AYN Thor Max it holds 7.6 GB in play (dumpsys, 2026-12-24):
     * 2,755 MiB of its own memory, of which 45 s of play touch 339 and 770 are zeros; 2,941 MiB of pools for the GPU, 1,173 of them zeros; about 1.1 GB of images and driver memory.
     * The profile's low_ram_place_part_mb places all its pools by parts of 16 MiB on these phones (2,304 MiB of them hold data); parts of 4 (1,976) where every MiB counts. The rest is
     * its own idle memory, pushed into the compressed swap before Android has to (DM_MEM_HEAP_OUT_MB), and fewer pipelines made at once at the start
     */
    /** Game options that help one place, one driver or a test: folded under Fixes and experiments on the game's page (GameSettings), apart from what most players choose from */
    static final java.util.Set<String> SIDE_OPTIONS = BuildConfig.NX_ALPINE ? java.util.Set.of("DM_VK_MESH_UNSEEN_TURF", "DM_VK_MESH_UNSEEN", "DM_OOT_TEXTURE_POOL_X2", "DM_VK_OQ_SPLIT_PASS") : java.util.Collections.emptySet();

    static List<String> pokopiaEnv(long totalMem) {
        List<String> out = new ArrayList<>(POKOPIA_DEFAULTS);
        // (2.0.874) As Raiders and Orbitals before it: a player's full town (Adreno 740, 12 GB, 2,000-3,500 draws) ran at 46 to 56 fps with 14 to 16 ms of GPU work in frames of 18 to 20 ms,
        // the GPU 85 % busy and the recording waiting 8 to 10 ms a frame for it. A frame's copy goes to the screen by the queue's order, not behind the next frame's first parts
        out.remove("DM_VK_PRESENT_ORDER=0");
        java.util.Collections.addAll(out, "DM_VK_PRESENT_ORDER=2", "DM_VK_PRESENT_PREV_WAIT=1", "DM_VK_CHUNK_DRY=48", "DM_VK_GPU_GAPS=1");
        // (2.0.875 and 2.0.876 measured the render mode, DM_VK_TU_TUNE: straight to memory saves -0.03 ms a frame, +- 0.07, on an Adreno 740; Turnip chooses by pass again)
        // (2.0.876) The picture's brightness is counted from every pixel of every frame (2118ab534fac88c6, 1.1 ms at 1080p, after 8699f06477786c99 has cleared its 64 numbers): every second frame
        // is enough. The exposure still moves each frame (d0c17f1fff8e5db5), towards the count of the frame before. Both go together, or the game would read an empty count. The budget is Boost's
        java.util.Collections.addAll(out, "DM_VK_DISPATCH_EVERY=2118ab534fac88c6/4,8699f06477786c99/4", "DM_VK_VRS_MS=12", "DM_VK_SUB_SLOTS=12",
                "DM_VK_SPV_FOLD=1", "DM_VK_GPU_FLOOR_AUTO=2");
        if (totalMem <= 0 || totalMem > 12L << 30) return out;
        out.addAll(Arrays.asList("DM_MEM_HEAP_OUT_MB=3072", "DM_VK_PREPARE_SLOTS=2", "DM_VK_SCRATCH_IDLE_MB=32", "DM_VK_SCRATCH_KEEP_MS=0"));
        if (totalMem <= 9L << 30) {
            out.removeIf(l -> l.startsWith("DM_VK_PREPARE_SLOTS=") || l.startsWith("DM_VK_SCRATCH_IDLE_MB="));
            out.addAll(Arrays.asList("DM_VK_PLACE_GRANULE_MB=4", "DM_VK_PREPARE_SLOTS=1", "DM_VK_SCRATCH_IDLE_MB=16", "DM_VK_SCRATCH_READY=0", "DM_VK_UPLOAD_BATCH_MB=16", "DM_VK_UPLOAD_INFLIGHT_MB=64",
                    "DM_VK_MOD_RELEASE=1"));
        }
        return out;
    }

    static final String FORTUNES = "04007EF01F8AE000";
    /**
     * Fire Emblem: Fortune's Weave (2.0.753), before its first run here. Banana Native's runs on an AYN Thor with Turnip: 29-30 fps, the rate the game itself plays at (its game note). As
     * Pokemon Pokopia began: the recording thread's tuning, a present after its frame's GPU work, one compile at a time in play and breadcrumbs, and none of the switches that join or shorten draws
     */
    static final List<String> FORTUNES_DEFAULTS = new ArrayList<>(POKOPIA_DEFAULTS);
    static {
        // (2026-12-24, build 756) Torches: the deferred lighting samples the shadow cube of each light in the pixel's own list through the texture pool; without NonUniform on
        // those reads too, an 8x8 tile takes one light's cube for all its pixels. 1 is the profile's own (the probe arrays alone)
        FORTUNES_DEFAULTS.add("DM_VK_NONUNIFORM=2");
    }

    static final String RAIDERS = "0400380020056000";
    /**
     * Splatoon Raiders (2.0.777), before its first run here. Upstream calls it experimental: it starts and runs, but at a very low frame rate (its game note, 2026-11-08; the ink map's scene on
     * an AYN Thor with Turnip took 63-104 ms of GPU time at 1440p, 38-58 at 1080p and 21-24 at 720p). As Pokemon Pokopia began: the recording thread's tuning, a present after its frame's GPU
     * work, one compile at a time in play and breadcrumbs, and none of the switches that join, shorten or leave out draws.
     * (2026-12-25, build 782, after the first run: 35-60 fps at 720p) Its resolution changes from frame to frame, and each size leaves its render targets behind: those that are done with, and
     * the texture cache's own evictions, take at most 2 ms of a frame
     */
    static final List<String> RAIDERS_DEFAULTS = new ArrayList<>(POKOPIA_DEFAULTS);
    static {
        java.util.Collections.addAll(RAIDERS_DEFAULTS, "DM_VK_IMG_DEAD_MS=2", "DM_VK_PRUNE_MS=2");
        // (2.0.783) Even frames. In raids a frame lasted as long as its way from the first recorded command to the end of its GPU work, 18-20 ms, with 13-14 ms of GPU work in it (GPU busy
        // 70-78 %): a third of the frames stood 3 refreshes instead of 2. A frame's copy goes to the screen by the queue's order, not behind the next frame's first parts (as for Ocarina of
        // Time), and a GPU that ran dry gets what is recorded. DM_VK_GPU_GAPS: a log line of where the GPU still waits
        RAIDERS_DEFAULTS.remove("DM_VK_PRESENT_ORDER=0");
        java.util.Collections.addAll(RAIDERS_DEFAULTS, "DM_VK_PRESENT_ORDER=2", "DM_VK_PRESENT_PREV_WAIT=1", "DM_VK_CHUNK_DRY=48", "DM_VK_GPU_GAPS=1");
        // (2.0.784) The game asks 200-690 times a frame how much of a spot is inked: it sets the same targets again, draws once and counts. Compared by snapshot no two of these were the
        // same, so each was a render pass of its own (297 passes a frame in the first raids, 770 in the fourth). By texture serial, as Banana Native does, they share their pass
        RAIDERS_DEFAULTS.add("DM_VK_RT_SERIAL=1");
        // (2.0.785) The GPU waits 5-6 ms of a raid's frame, most of it for the game's next submission; its frame workers wait for each other by yielding (18,000 yields in 5 s), as Ocarina of
        // Time's and Mario Kart World's do. Breadcrumbs after each render pass name the pass that hangs the GPU for 0.33 s once in 1-3 minutes (~90 passes a frame since 2.0.784)
        // (2.0.788) In raids the targets left behind came about as fast as 2 ms a frame let them go: 3.8 GiB of images on a 12 GB AYN Thor, until it stopped (a player's report). With less
        // than 2 GiB free the two get up to 5 ms, and the largest go first
        RAIDERS_DEFAULTS.add("DM_VK_IMG_LOW_MS=5");
        // (2.0.790) A 26 minute run on 16 GB showed the finished ones are cleared in time (4-170 MiB waiting) and 3-4 GiB held all the same: a line every 15 s says what the idle ones are
        RAIDERS_DEFAULTS.add("DM_VK_IMG_DIAG=15");
        RAIDERS_DEFAULTS.remove("DM_VK_CRUMBS=1");
        java.util.Collections.addAll(RAIDERS_DEFAULTS, "DM_SHORT_YIELD_THREADS=main,BaseProcExecutor,ModuleSystemWorker", "DM_VK_CRUMBS=2");
    }

    static final String ORBITALS = "040032B023CA4000";
    /**
     * Orbitals (2.0.802), before its first run here. Upstream plays it in split screen on an AYN Thor (its game note, 2026-11-22: 24-27 fps by the options, the frame bound by its 7 million
     * primitives); its profile has the render mode, the coarser meshes and the resolution floors. So only what every game here begins with: the recording thread's tuning, one compile at a time in
     * play and breadcrumbs, as its note has a lost device open. No thread names are known here yet, so no short yields
     */
    static final List<String> ORBITALS_DEFAULTS = new ArrayList<>(POKOPIA_DEFAULTS);
    static {
        // (2.0.808) Textures whole: RAM saver keeps large ones without their finest level, but Unreal streams a texture in by copying the coarser levels it has into the next, larger
        // one, on the GPU; one that got its levels that way and is copied from in turn was made again from its storage, which never held them (34 in a three minute run). Costs about 140 MiB
        ORBITALS_DEFAULTS.add("DM_VK_TEX_SOFT=0");
        // (2.0.810) The large levels of a streamed texture, read from the file after its small ones were copied on the GPU: 50 material textures had them empty, everything solid was black
        ORBITALS_DEFAULTS.add("DM_VK_TEX_MIXED=1");
        // (2.0.812) Unreal makes its pools with the shader code flag whatever they hold, and its shaders take buffers from addresses kept in uniform buffers, which no command names:
        // such a pool stayed out of the GPU's memory and its buffers read zeros (what moves lost its place), and each small one went through a file first (1 GB in 20 seconds)
        ORBITALS_DEFAULTS.add("DM_VK_PLACE_SHADER_POOLS=1");
        // (2.0.823) The present waits for the copy before it ahead of the queue lock, and for its own frame by the queue's order, as in Ocarina and Raiders: with the lock held for
        // 8 to 11 ms a frame the next frame's work waited behind it, and scenes of 36 to 39 ms of GPU work sat at 20.0 fps; with both on they run at 24 to 26
        ORBITALS_DEFAULTS.remove("DM_VK_PRESENT_ORDER=0");
        java.util.Collections.addAll(ORBITALS_DEFAULTS, "DM_VK_PRESENT_ORDER=2", "DM_VK_PRESENT_PREV_WAIT=1");
        // (2.0.824; the lines are gone on the device) The walls' and floors' shader and the light's take the slope at a pixel from its neighbours with a shuffle, which Turnip answers with leftovers at a
        // triangle's edge: rows of white dots down the walls and across the floor. A quad swap reads the same neighbour and keeps it alive
        ORBITALS_DEFAULTS.add("DM_VK_QUAD_SWAP=1");
        // (2.0.827, under test) With frame generation on: its images on one timeline of the panel's refreshes (after Evenwake). Before, a generated image was asked for before the GPU had
        // made it and came late, so the images reached the screen in uneven steps. Costs about a frame of latency there
        ORBITALS_DEFAULTS.add("DM_LSFG_STEADY=1");
        ORBITALS_DEFAULTS.add("DM_VK_PRESENT_FREE=1");   // the bundled Turnip hands an image over without the queue, so the present is made outside its lock (Evenwake c5ee9448), under test (828)
        // (2.0.829, under test) The game hands every SetRenderTargets fresh snapshots of the same targets (its command lists are recorded on several threads), and compared by address each ended the pass: 70
        // lights in a pass each, the depth and the base pass in five parts a player. By serial they stay open, as in Raiders
        ORBITALS_DEFAULTS.add("DM_VK_RT_SERIAL=1");
        // (2.0.817) The motion pass's draws of meshes with bones (some 330 a frame in the settlement): 3.4 ms of GPU time there, the same picture without them on a still view, and nothing out
        // of place for a player who ran about. A character has no motion of its own for the temporal upscaling then, so it could smear a little
        ORBITALS_DEFAULTS.add("DM_VK_DRAW_SKIP_KEY=88f4bc794bc78a67");
    }
    static final String YOSHI = "0400245021D2C000";
    /**
     * Yoshi and the Mysterious Book (2.0.855), before its first run here; upstream has it at 60 fps on the Mac, not on Android. Unreal Engine 5.4 on NVN2, so what Orbitals (5.6) needed for a whole picture is on from the
     * start: textures whole, streamed levels read again, pools placed whatever flag they carry, shuffles within a quad as quad swaps, passes open over the same targets; and its way of presenting. None of it is measured in this game
     */
    static final List<String> YOSHI_DEFAULTS = new ArrayList<>(POKOPIA_DEFAULTS);
    static {
        YOSHI_DEFAULTS.remove("DM_VK_PRESENT_ORDER=0");
        java.util.Collections.addAll(YOSHI_DEFAULTS, "DM_VK_TEX_SOFT=0", "DM_VK_TEX_MIXED=1", "DM_VK_PLACE_SHADER_POOLS=1", "DM_VK_QUAD_SWAP=1", "DM_VK_RT_SERIAL=1", "DM_VK_PRESENT_ORDER=2", "DM_VK_PRESENT_PREV_WAIT=1");
        // (2.0.862) A chapter's page takes 34 to 40 ms of GPU time, most of it in passes of up to 1.3 million vertices, which tiles run twice and more; the same depth draws took 2.9 ms on one
        // page and 7.6 on another. Both ways of rendering are timed there and the faster one stays; the habitats (11 ms) and the opening are below the mark
        java.util.Collections.addAll(YOSHI_DEFAULTS, "DM_VK_TU_TUNE=1", "DM_VK_TU_TUNE_MS=16");
    }
    static final String ELDEN = "0400F5802371E000";
    /**
     * ELDEN RING Tarnished Edition (2.0.877), before its first run here. Others' runs: 31-33 fps docked in open Limgrave with 26 ms of GPU work on an Adreno 830 (Banana Native's game note), 27-32 fps on an
     * Adreno 740 with 24-27 ms (Elden Native's TESTING.md, 1920x864). What those measurements left on, by this app's names: the shaders' arithmetic worked out ahead (26.6 to 23.7 ms on the 740), the three colour
     * targets nobody writes left out of the geometry pass, also in the middle of it, passes open over the same targets (216 to 182 a frame), parts of 256 draws, twelve submissions in flight.
     * An early discard keeps its pixel for its neighbours' slopes, or leaves are read from the coarsest texture. Presenting as Pokopia, Raiders and Orbitals do. None of it is measured here
     */
    static final List<String> ELDEN_DEFAULTS = new ArrayList<>(POKOPIA_DEFAULTS);
    static {
        ELDEN_DEFAULTS.remove("DM_VK_PRESENT_ORDER=0");
        java.util.Collections.addAll(ELDEN_DEFAULTS, "DM_VK_PRESENT_ORDER=2", "DM_VK_PRESENT_PREV_WAIT=1", "DM_VK_CHUNK_DRY=48", "DM_VK_GPU_GAPS=1", "DM_VK_RT_SERIAL=1",
                "DM_VK_SPV_FOLD=1", "DM_VK_KILL_DEMOTE=1", "DM_VK_RT_TRIM=1", "DM_VK_RT_TRIM_SPLIT=12", "DM_VK_CHUNK=256", "DM_VK_SUB_SLOTS=12");
    }
    /**
     * Game options that start on (2.0.808; a player's own choice wins). Orbitals: in split screen the game lets its resolution drop as far as 5 % for 30 fps, and on the AYN Thor Max it
     * drew the scene at 96x56 for most of the first area, a smear without materials (a player's run, 2026-12-26: 62 ms of GPU time even so, its 7,800 draws and their geometry decide). So the floor at
     * 67 % with Unreal's temporal upscaling, and lighter shading, which pays for it (its game note's measurements). Simpler characters no longer (2.0.819): speed is to come from what nobody sees. 83 % in place of 67 (2.0.819): near 20 fps in the settlement all the same, its geometry decides
     */
    private static final java.util.Set<String> ORBITALS_ON = java.util.Set.of("DM_UE_RES_FLOOR_83", "DM_UE_TAAU", "DM_VK_VRS_COARSE");
    /** Yoshi (2.0.867, under test): the chapter pages alone, 25 to about 31 fps on the AYN Thor Max (its profile's ue_set rows) */
    private static final java.util.Set<String> YOSHI_ON = java.util.Set.of("DM_UE_PAGE_FAST", "DM_UE_PAGE_RES_83");
    static boolean optionOn(String titleId, String env) {
        return BuildConfig.NX_ALPINE && (ORBITALS.equals(titleId) && ORBITALS_ON.contains(env) || YOSHI.equals(titleId) && YOSHI_ON.contains(env));
    }

    /** Ocarina of Time on the AYN Thor Max (Turnip): the settings of the 2026-11-25 test runs */
    static final List<String> OOT_DEFAULTS = Arrays.asList(
            // pipelines: prewarm on one thread, of earlier runs' keys and (since 0.3.53) the game's shipped seed list (vk_prewarm.bin), so a tester's first run makes ahead
            // what the project's runs made; kept-target budget and compiler slots are tuned per RAM tier below
            "DM_VK_PREWARM=1", "DM_VK_SPEC_MAPS_PCT=60",
            // (2026-12-20, build 689) Graphics pipeline libraries off: a pipeline the cache lacks is made whole instead of linked from stage libraries for its first frames.
            // With them on, the mist and fog brightened and darkened, worst when new fog loaded in (one texel of the Model.Product.110 material fdadf10620fbd8ee up to 6,660
            // about one frame in 60, spread by the bloom); the player set DM_VK_GPL=0 on build 688 and the fog stopped flashing (2026-12-20), at 25 fps, 33 ms of GPU time
            // a frame, no more long frames than with them on. UBWC (TU_DEBUG=noubwc) and fp16 lowering (IR3_SHADER_DEBUG=nofp16) were ruled out first
            "DM_VK_GPL=0",
            // (2026-12-20, build 691) Mesh arenas start at 48 MiB (they grew to 32-58 MiB in Hyrule Field from 16): a batch past its arena leaves mesh workgroups undrawn for that
            // frame, and from Lake Hylia into Hyrule Field the arenas overflowed one after another (16 -> 32/40/48 MiB), where the player sees a cyan frame that turns the picture white
            "DM_VK_MESH_ARENA_START_MB=48",
            // Wait up to 2 s for a kept-target (one-shot lightmap/cubemap/material) pipeline compile instead of skipping it at 100 ms:
            // build 583 logs showed 100 ms timed out on 13 cold kept-target draws, leaving one-shot targets blank/white for the whole area.
            "DM_VK_PSO_KEPT_WAIT_MS=2000",
            // Area loads allocate and upload many images. Pause speculative compiles during bursts,
            // spread ordinary evictions across frames, defer >256 MiB cache writes to pause/exit so
            // ~500 MiB pipeline-cache saves do not stall gameplay, compact bloated (>256 MiB)
            // pipeline caches once per run, and rest vk-psopt past 78 C.
            "DM_VK_IMG_BURST_MB=64", "DM_VK_PRUNE_MS=2", "DM_VK_PCACHE_DEFER_MB=256",
            // (2026-12-13, build 602; which ones in 603: newest first, recent, filled, not already covered) Make the textures the game has registered but not drawn yet (the areas around the player, streamed in ahead) in the recording thread's
            // idle time, within 256 MiB not yet used (vka_tex.c "The texture preload"). Build 600's long frames: new images 32 % and first uploads 18 % of their time
            "DM_VK_TEX_PRELOAD=1",
            // (2.0.798, under test) The frame an area appears in made 160 to 700 textures at once (0.2 to 0.9 s). The ones seen that way are remembered, and made while the next
            // load's screen shows (vka_tex.c "Seen at an arrival"); at most 8 ms of each of those frames, under DM_VK_TEX_PRELOAD_MB as the rest
            "DM_VK_TEX_SEEN_MS=8",
            // (2026-12-14, build 611) Parked images (vka_tex.c "Parked images", ported from Asterwake 1.1.0): an image whose last texture object is finalized waits 30
            // frames for a texture object of the same storage and shape, and maps the GPU painted once stay until their storage is reused. The game paints its far terrain
            // tiles' maps at an area load and draws the floor later through new texture objects; without this the far ground drew streaks and flat patches that mended
            // only at the next area load. The player's ride with it on build 610: the ground right; 14,737 images parked, 5,011 taken again, kept maps 17.5 MiB
            "DM_VK_IMG_PARK=30",
            // (removed 2026-12-13, build 600) DM_VK_IMG_GPU_STALE=0 (build 599): the smeared ground came back with it on and no image evicted at all (build 599 run), so the
            // stale eviction was not its cause; it cost 762-846 MiB of kept GPU-written images
            // (2026-12-13) Entries unused for 6 starts and a day leave the pipeline cache (were 12 and 7): the file is read whole at every start and held for the run. Build
            // 595's ages over a 25-minute run: of the entries the run used, 7,925 had last been used 1-3 starts before, 0 at 4-6, 54 at 7-12, 6 at 13-30; the file kept
            // 7,203 entries (144 MiB) at 7-12 starts, 7,075 (170 MiB) at 13-30 and 598 (17 MiB) past that, about 330 MiB of a 642 MiB file
            // Keep visited areas in the pipeline cache for 12 starts / 7 days so previously compiled shaders do not
            // get evicted and pop in again on later sessions (build 627).
            "DM_VK_PCACHE_COMPACT_PAUSE_MB=256", "DM_VK_PCACHE_COMPACT_TIMED=0", "DM_VK_PCACHE_KEEP_RUNS=12", "DM_VK_PCACHE_KEEP_DAYS=7",
            "DM_VK_OPT_HOT_C=78",
            // (removed 2026-12-19, build 675) DM_VK_PASS_EVERY=128x128/4, the 128x128 reflection cube maps drawn every 4th frame: faces left stale lit the
            // foliage gold / white at night in the rain, and each late redraw made water reflections jump in brightness (the water flashing); with it off the
            // player saw steady water (2026-12-19, about 1-3 ms more GPU time a frame). The game's cube maps are drawn as it draws them again
            // (removed 2026-12-13, build 598) DM_VK_DISPATCH_EVERY=e7798c202c2c1c44/4, the engine compute shader (agl, 11 dispatches of 1,024 workgroups a frame, from
            // main+0x486a8) on the cubemap's frames only (builds 592-597, 1.5-2 ms of GPU time): what it computes was never shown, and with it the player saw the grass
            // and wading through water look wrong (2026-12-13). Every frame again, as the game runs it
            // Skip the two unseen Foliage task/mesh passes (~4.6-5.1 ms/frame GPU compute) and turn off
            // per-draw GPU mesh-stats buffer copies. Leave DM_VK_SKIP_FS unset (47eb514f6d5e9faf is a lit
            // Model.Product.110 material whose skip left banners unshaded) and leave 66c383579c983d46/5473fbd870e70a60
            // out of DM_VK_DISPATCH_EVERY (they are half-res screen-space agl passes whose /2 rate
            // left a 1-frame-stale double-image ghost overlay of Castle Town buildings when moving).
            "DM_VK_MESH_UNSEEN=1", "DM_VK_MESH_STATS=0",
            "DM_VK_DEPTH_STORE_NONE=1", "DM_VK_ZSHARE_WRITE_FIRST=1",
            "DM_VK_POOL_FB_DIRECT=1", "DM_VK_CHUNK_PASS_AUTO=1",
            // Let the first upload read compressed data before hashing its shared-page edges
            // (file-backed pool discounting and keep-frames are tuned per RAM tier below).
            "DM_VK_FIRST_EDGES_AFTER_UPLOAD=1",
            // Texture handling common to both memory tiers: render targets/storage use 4 MiB blocks for <512 KiB
            // (so >=512 KiB stale targets return 100% immediately to KGSL), while evictable sampled textures
            // sub-allocate up to 2 MiB inside 8 MiB blocks to avoid per-image vkAllocateMemory camera-pan stalls.
            // DM_VK_IMGMEM_FIT=1 packs into the fullest fitting block first; DM_VK_MOD_RELEASE=1 is kept in the
            // <=12 GiB tier below so >12 GiB devices avoid 100-350 ms VkShaderModule remake stalls on area loads.
            "DM_VK_TEX_SOFT=1", "DM_VK_IMGMEM_BLOCK_MB=4", "DM_VK_IMGMEM_MAX_KB=512",
            "DM_VK_IMGMEM_SAMPLED_BLOCK_MB=8", "DM_VK_IMGMEM_SAMPLED_MAX_KB=2048",
            "DM_VK_IMGMEM_FIT=1",
            // presenting: a frame is copied to the screen by the queue's order (2.0.762). With 0 the copy went behind the next frame's first parts and stood 34-46 ms after its last
            // submission, at an uneven distance, and in stretches of Kakariko and Hyrule Field the game fell to 20 fps with a GPU of 35 ms a frame (2026-12-24). 1 looped a few old
            // frames at area loads in build 406, when GPU waits for the CPU were gates (DM_VK_EVENT_GATE, 0 here since); 2 goes the old way after a long frame or a wait let go
            "DM_VK_PRESENT_ORDER=2", "DM_VK_PRESENT_PREV_WAIT=1",
            // Not DM_FPS_EVEN (2.0.837): even frames cost the field 4 to 5 fps and added 30 to 50 ms before a picture was on the screen; the player felt no gain
            // drawing: instancing (pool feedback sampling cadence is tuned per RAM tier below).
            "DM_VK_INSTANCE=1",
            // Keep contiguous segment coalescing (which calls vkQueueWaitIdle) out of normal 38-42% map
            // pressure so busy scenes do not lose 4.7-14.6 ms/frame to idle storms.
            "DM_VK_COALESCE_PCT=65", "DM_VK_COALESCE_GAP_MS=500",
            // Guest memory read directly through one flat sparse window (re-enabled in build 570 with
            // batched vks_flush_wait(vka_hang_ns()) on vk-give so sparse unbinds never time out at 2 s or
            // free memory underneath an in-flight unbind): cuts character vertex shaders 7,108 -> 3,071
            // instructions and field vertex work 8.8 -> 2.8 ms on Thor Max.
            "DM_GUEST_BASE=3000000000", "DM_VK_PLACE_OWN=1", "DM_VK_GMEM_FLAT=1", "DM_VK_GMEM_FLAT_BIG=1",
            // (2.0.838, under test) the plants' mesh shaders read that window too without looking an address up: 24,000-50,000 instructions each to 8,000-16,000
            "DM_VK_GMEM_ONE=1",
            // GPU occlusion culling with ordered deferred query waits (build 624, after Asterwake bb7e2f0):
            // Turnip patch 0009 drains pending sample events before CP_DRAW_PRED_ENABLE_GLOBAL and advertises [tu-oq-wfi],
            // while single non-inverted draws and emulated mesh draws predicate via vkCmdDraw*IndirectCount directly from the
            // 32-bit query buffer. Skips ~450-600 hidden draws/frame in Hyrule Field & Castle Town and restores real occlusion counts.
            // Occlusion culling is off again (build 668; DM_VK_RC_GPU off since 667). Screen recordings over ADB in Hyrule Field
            // (2026-12-18) showed single frames drawn from stale occlusion decisions whenever any of the three was on: grass flashing
            // white, mint or cyan, giant blades in front of the camera, Link and fences drawn as flat cyan silhouettes (drawn in one
            // pass, skipped in the next). With DM_VK_OCCLUSION, DM_VK_OQ_COND_SKIP and DM_VK_RC_GPU all off the same play showed none.
            // The cause in the skip decisions needs finding before culling returns (it was also off for this game from build 524).
            "TU_OQ_WFI=2", "DM_VK_OCCLUSION=0", "DM_VK_RC_GPU=0", "DM_VK_OQ_COND_SKIP=0",
            // Not DM_VK_RC_STALE (builds 548-549): it never skipped a condition; the game's report records do not keep one address per object from frame to frame
            // Not DM_VK_OQ_CONDREAD_CONST (build 547): a bar flashed on screen with it, and no gain showed (proxy draws write depth or colour, so none were left out)
            // baked-lighting atlases made once when their pool slot is registered (build 530; build 568 stops re-uploading them after cache eviction)
            "DM_VK_LIGHT_ATLAS_EAGER=1",
            // NaN/Inf-safe colour outputs for the 4 ground-mist pixel shaders (AglShader) and all 28 Foliage colour
            // pixel shaders (Foliage.Product.110 + ApplicationPackage/Foliage var0): fixes fp16 glowing foliage and
            // ground mist veils while keeping 99.6% of the on-disk pipeline cache intact (build 659's =all invalidated
            // all 8,464 fragment shaders at once, causing a 281 s recompile storm and KGSL OOM).
            "DM_VK_FS_NAN_ZERO="
                    + "5ad65c0eefd09c7f,04574e4e5bcc2948,6cf0023b54d92524,85bf6f4cd035f45a,"
                    + "087ef21b3a72ad3a,bc214ce5c4f88db8,4a1bf8a23dd76493,73f646b30d90fd57,"
                    + "4b825abdc0916973,c56d958147f5abd3,96dbc0392691b437,1019c4564aa0d265,"
                    + "0fb4823639295a2d,72fba2ec8558f6d4,bff828d56948fe9c,92e2734cd2ddc626,"
                    + "3854a6599e1aa3ba,797b9f9f9fc5c81c,"
                    + "6b49892282eae408,dd8c522f6c1af5b7,8f6fc6427e63f8f3,3747b228f5dfd2c9,"
                    + "28f6613aa5289730,1305edfd83c0b763,22f5bb5b261d06b7,cf0469c854dc0eb8,"
                    + "6aabc46eda1907d9,8ea7c15e3ceb7c42,76ca2b6e1b25e8d5,b124da69467c5f5f,"
                    + "ee4a4ff3cfc7d2d5,9414bb92bbd27f1c",
            // (build 683) DM_VK_FS_CLAMP=fdadf10620fbd8ee (build 682) removed: the player saw the brightening and darkening little better with it (Known issues 20)
            // The game's main threads ahead of its loading threads, push descriptor deltas, larger descriptor memos / framebuffer bitset, and background pool release (build 568)
            // (2026-12-13, build 600) DM_DIRTY_FAULT_RUN_KB=128 (build 590) removed: back to the 1,024 KiB default. With it, streamed ground textures were missed as Link
            // walked (patches of Hyrule Field drawn smeared or half loaded): build 599's run counted 12,352 write faults and 38 re-uploads in 4,086 frames; with 1,024 KiB
            // and DM_VK_BANDS_HASH=0, 910,172 faults and 1,348 re-uploads in 5,942 frames, the player saw the ground right (one wooded patch left), and fps per draw bucket
            // stayed within a frame
            // Keep GPU-painted terrain maps alive across texture-object finalization (DM_VK_IMG_PARK=30), write small
            // minimally-tiled mip chains back into guest storage (DM_VK_MIP_WRITEBACK=1), and scope view-memo invalidation
            // to the deleted texture's serial bucket (DM_VK_TEX_SCOPED=1).
            "DM_QOS_MAP=1", "DM_VK_PUSH_DELTA=1", "DM_VK_REPLAY_HOT=1", "DM_VK_UNPLACE_ASYNC=1", "DM_VK_MIP_WRITEBACK=1", "DM_VK_TEX_SCOPED=1",
            // The main thread and frame workers yield with a 10 us sleep instead of sched_yield (build 523, hle_thread.c thr_yield; after Asterwake's DM_OOT_SHORT_YIELD,
            // which its Thor profile turns on): a yielding thread could stay runnable for tens of milliseconds, and they yield 100,000-300,000 times a second in busy areas
            "DM_SHORT_YIELD_THREADS=main,BaseProcExecutor,ModuleSystemWorker",
            // the game's own detail (the tested balance of LOD, foliage and shadows). Not DM_OOT_DRAW_DISTANCE (300 until build 423) and so not DM_OOT_FOG_AT_CUT, which only
            // acts with it: with the main camera's far plane cut to 300 the sun's disc showed through every building and tree, gone with the game's own far plane (2026-11-27,
            // Thor Max), and in that spot the cut bought nothing (10.1 fps at 2,243 draws without it against 10.4-11.4 at 2,161-2,276 with it)
            // DM_OOT_LOD_STEP_SCALE=1 (0.30 until build 450): a step scale under 1 shrinks ModelLodParam MaxLevelDistScale, and trees then ran through their levels to the
            // last, which fades out where the game's far trees take over, at a few tens of metres: trees broke up and vanished at middle distance and came back up close
            // (2026-11-30, Hyrule Field, Thor Max). With 1 they stayed whole and the field ran the same, 13-19 fps (dm/games/0400486024DEC000/README.md "Model LOD distance")
            // No DM_OOT_LOD_SCALE (0.40 until build 671): under 1 the Kakariko windmill's central mechanism went to its last LOD level, which draws nothing, and the
            // room showed a pit even up close (2026-12-18, Thor Max, a live switch to 1 brought it back); Asterwake measured no GPU time saved by it in Castle Town
            "DM_OOT_LOD_STEP_SCALE=1", "DM_OOT_FOLIAGE_DISTANCE=50", "DM_OOT_SHADOW_RANGE=25",
            "DM_OOT_SHADOW_CASCADES=2",
            // Runtime clean-room BYML graphics optimizer (build 664, hle_fs.c): cuts 3->2 shadow cascades at 512x512,
            // trims 4096->2048 static shadow map, normalizes Kokiri Forest shadow pre-pass blur/PCF to MainField,
            // lightens SSAO/DoF/Bloom passes, and scales grass blade density to 50% (preserving lush grass).
            "DM_OOT_GFX_OPT=1", "DM_OOT_TURF_DENSITY=50",
            // Avoid Turnip warm-play GPU-side event-gate hangs (rendering.md: park CPU waits on replay instead of GPU),
            // and keep low-cost per-part GPU breadcrumbs on so any future device loss pinpoints the exact pass.
            "DM_VK_EVENT_GATE=0", "DM_VK_CRUMBS=1", "DM_VK_CHUNK_DRY=48", "DM_VK_DIRTY_SPANS=1",
            // (2.0.759) placing a small pool while walking took 10-43 ms, nearly all of it reading the process's 25,000-30,000 mappings again: one read for the run instead
            "DM_VK_MAPS_KEEP=1",
            // (2.0.720) a parked wait is not given up because the main thread waits for its fence while the GPU still works: up to 48 of 300 frames in heavy scenes were replayed
            // before their lighting was written (white flashes, blinking plants). And the flashes themselves in the log, with what the replay did before each
            "DM_VK_PARK_CPU_MS=20", "DM_VK_FLASH_LOG=1", "DM_VK_GPU_GAPS=1" /* (2.0.724) one log line in 3 s: why the GPU stands idle 5-12 ms a frame in heavy scenes */,
            // what a tester's log needs to be read: pacing every 3 s, long frames, the texture cache's state
            "DM_VK_PACE_LOG=3000", "DM_LONGFRAME=1", "DM_LONGFRAME_THREADS=250", "DM_VK_IMG_DIAG=5", "DM_MEM_RSSLOG=0");

    /** Whether Game settings › Fast FP16 shader math and Keep GPU clock up start on for this game (Prefs.fp16, Prefs.keepGpuUp; a player's own choice wins): Alpine's
     *  Ocarina of Time, the settings of the project's own runs on the AYN Thor Max (build 493, 2026-12-04), so testers on other devices measure the same setup.
     *  RAM saver starts on for it too (Prefs.ramSaver) */
    static boolean perfDefault(String titleId) { return BuildConfig.NX_ALPINE && OOT.equals(titleId); }

    /** The bundle's lines for a game (empty outside Alpine builds and for other games) */
    static List<String> env(Context context, String titleId) {
        if (!BuildConfig.NX_ALPINE) return new ArrayList<>();
        List<String> out = null;
        if (STAR_FOX.equals(titleId)) out = new ArrayList<>(STAR_FOX_DEFAULTS);
        else if (KART.equals(titleId)) {
            out = new ArrayList<>(KART_DEFAULTS);
            ActivityManager am = context.getSystemService(ActivityManager.class); ActivityManager.MemoryInfo mi = new ActivityManager.MemoryInfo();
            if (am != null) am.getMemoryInfo(mi);
            // (2.0.744) the shipped pipeline recipes (vk_prewarm.tsv, 3,484) stay in memory once made, about 0.2 MB each by Ocarina of Time's measure: not on phones of 8 GB
            if (am != null && memTotal(context, titleId, mi.totalMem) < 10L << 30) out.add("DM_VK_PREWARM_SEED=0");
            out.add("DM_VK_GPU_FLOOR_AUTO=2");
        } else if (BANANZA.equals(titleId)) out = new ArrayList<>(BANANZA_DEFAULTS);
        else if (POKOPIA.equals(titleId)) {
            ActivityManager am = context.getSystemService(ActivityManager.class); ActivityManager.MemoryInfo mi = new ActivityManager.MemoryInfo();
            if (am != null) am.getMemoryInfo(mi);
            out = pokopiaEnv(am == null ? 0 : memTotal(context, titleId, mi.totalMem));
        } else if (FORTUNES.equals(titleId)) out = new ArrayList<>(FORTUNES_DEFAULTS);
        else if (RAIDERS.equals(titleId)) { out = new ArrayList<>(RAIDERS_DEFAULTS); RaidersCool.start(context, out); }
        else if (ORBITALS.equals(titleId)) out = new ArrayList<>(ORBITALS_DEFAULTS);
        else if (YOSHI.equals(titleId)) out = new ArrayList<>(YOSHI_DEFAULTS);
        else if (ELDEN.equals(titleId)) {
            out = new ArrayList<>(ELDEN_DEFAULTS);
            out.add("DM_VK_GPU_FLOOR_AUTO=2");
        } else if (OOT.equals(titleId)) {
            ActivityManager manager = context.getSystemService(ActivityManager.class);
            ActivityManager.MemoryInfo memory = new ActivityManager.MemoryInfo();
            if (manager != null) manager.getMemoryInfo(memory);
            out = ootEnv(memTotal(context, titleId, memory.totalMem));
            ootLook(out, Prefs.ootLook(context, titleId));
            // Tail-only KGSL GPU clock boost: boosts when draws are in flight on the GPU and lets the governor
            // breathe while the CPU records, preventing 79 C sustained GPU thermal soak without losing FPS.
            out.add("DM_VK_GPU_FLOOR_AUTO=2");
        }
        if (out == null) return new ArrayList<>();
        // Mesa's disk shader cache is disabled by default on Android; enable it for all Alpine games.
        out.add("MESA_SHADER_CACHE_DISABLE=false");
        out.add("MESA_SHADER_CACHE_DIR=" + context.getFilesDir().getAbsolutePath());
        return out;
    }

    /** The phone's memory as the memory class in the game's Extra environment says, else as it is (2026-12-12). DM_MEM_CLASS_GB=8 runs the 16 GB AYN Thor Max as the
     *  8 GB Thor Base would be set up (the same chip): its MemTotal there is 0.93 of the class's GiB, as the Max reports 15,255 MiB. The host reads the same line
     *  (vka_memclass.h) for its memory classes and MemAvailable thresholds; Android's low-memory killer still acts on the real phone */
    static long memTotal(Context c, String titleId, long real) {
        for (String l : GameActivity.envLines(Prefs.gameEnv(c, titleId))) {
            if (!l.startsWith("DM_MEM_CLASS_GB=")) continue;
            try { double g = Double.parseDouble(l.substring(16).trim()); long t = (long) (g * 0.93 * (1L << 30)); if (g > 0 && t < real) return t; } catch (NumberFormatException ignored) { }
        }
        return real;
    }

    /** The graphics presets of Ocarina of Time (Prefs.ootLook), lightest first. Balanced is OOT_DEFAULTS as it stands, the look and speed of the project's own runs */
    static final String FASTEST = "fastest", BALANCED = "balanced", QUALITY = "quality", ORIGINAL = "original";
    static final List<String> OOT_LOOKS = Arrays.asList(FASTEST, BALANCED, QUALITY, ORIGINAL);

    /** Whether a preset keeps the 3D scene at 540 lines (Resolution 720p) in place of the recommended 720p Fast, which lets it fall lower under load */
    static boolean steadyScene(String look) { return QUALITY.equals(look) || ORIGINAL.equals(look); }

    /** A preset's lines in place of OOT_DEFAULTS' own. Only what makes the picture lighter than the game's data differs: the shadows' range, cascades and maps, ambient occlusion,
     *  depth of field and bloom (DM_OOT_GFX_OPT), the grass density (which acts with it only) and the foliage's distances. The rest of the bundle changes speed, not the picture */
    static void ootLook(List<String> env, String look) {
        if (BALANCED.equals(look)) return;
        for (String k : new String[] {"DM_OOT_FOLIAGE_DISTANCE", "DM_OOT_SHADOW_RANGE", "DM_OOT_SHADOW_CASCADES", "DM_OOT_GFX_OPT", "DM_OOT_TURF_DENSITY"}) env.removeIf(l -> l.startsWith(k + "="));
        if (FASTEST.equals(look)) env.addAll(Arrays.asList("DM_OOT_GFX_OPT=1", "DM_OOT_TURF_DENSITY=25", "DM_OOT_FOLIAGE_DISTANCE=35", "DM_OOT_SHADOW_RANGE=25", "DM_OOT_SHADOW_CASCADES=2"));
        else env.addAll(Arrays.asList("DM_OOT_GFX_OPT=0", "DM_OOT_TURF_DENSITY=100"));
        if (QUALITY.equals(look)) env.addAll(Arrays.asList("DM_OOT_FOLIAGE_DISTANCE=75", "DM_OOT_SHADOW_RANGE=50", "DM_OOT_SHADOW_CASCADES=2"));
    }

    static List<String> ootEnv(long totalMem) {
        List<String> out = new ArrayList<>(OOT_DEFAULTS);
        // Grow mesh scratch in 8 MiB steps and reclaim idle arenas after their fences finish
        // (idle timeout is tuned per RAM tier below so >12 GiB avoids 2 s camera-pan shrink/grow churn).
        out.add("DM_VK_MESH_ARENA_COMPACT=1");
        // Match the native profile's 12 GiB MemTotal cutoff. Use the lean
        // defaults if Android cannot report the amount of usable memory.
        if (totalMem > (12L << 30)) {
            // Keep gameplay background compiles at 1 slot on Turnip (after Asterwake: >1 concurrent
            // compile while rendering caused VK_ERROR_DEVICE_LOST on Adreno 740; boot hold still uses
            // all performance cores). Prewarm the 4,096 newest live pipelines (plus all compute/mesh)
            // so MemAvailable stays >4 GiB and the 1,920 MiB image cache never collapses into swap thrash.
            out.add("DM_VK_DISK_FILL=2");   // (2.0.730) once: this device's own older shaders into the driver's disk cache too, so one the cache file dropped is not compiled in play
            out.add("DM_VK_PSO_SLOTS=1");
            // DM_VK_PCACHE_SPLIT_SKIP stays off here: in 2.0.767 letting the 614 MiB cache file go cost 3.8 s of pipeline making in play (0.2 s before) and saved nothing in malloc
            out.add("DM_VK_PSO_KEPT_MS=200");
            out.add("DM_VK_PREWARM_RECENT=4096");
            // Keep early-Z/LRZ active on 87.5% of frames (1 in 8 feedback sample) now that the 1,920 MiB
            // cache + 180 keep frames prevent live-texture eviction storms, and hold idle mesh arenas for
            // 10 s instead of 2 s so camera turns do not shrink and re-fault thousands of pages.
            out.add("DM_VK_POOL_FB_SAMPLE=8");
            out.add("DM_VK_MESH_ARENA_IDLE_MS=10000");
            out.add("DM_VK_MESH_ARENA_SHARE=1");   // (2.0.795) one grass buffer for all frames in flight: 192-240 MiB to 64-72 in Hyrule Field on the AYN Thor Max, the grass right to the player
            out.add("DM_VK_MESH_ARENA_START_MB=64");   // (2.0.731) above what most areas ask for (17-64 MiB): a batch that does not fit is a flash
            // File-back large (>=64 MiB) texture pools on >12 GiB devices so MemAvailable stays 3.5-4.6 GiB
            // and swap stays ~400 MiB without Android RUNNING_LOW trims (build 588 proved removing
            // DM_MEM_FILEBACK_TEXTURE=1 jumped anon RAM +1.2 GiB to 13.1 GB, spiked swap to 2.1 GiB / 67%,
            // fired 6x RUNNING_LOW trims, and evicted ground clipmap tiles). Disable DM_VK_IMG_FB_AVAIL on
            // >12 GiB so the 3,015 MiB mostly-sparse virtual fileback range is not subtracted from MemAvailable
            // (which collapsed limit from 1,920 -> 1,191 MiB in build 587 despite 3.5 GiB free RAM).
            // Ignore false-positive Android onTrimMemory purges and 50 % ZRAM swap-ceiling slashes while
            // >=2 GiB RAM is free, swap < 75-80 %, and PSI < 5 %.
            // Cap idle staging blocks at 48 MiB, set image cache target to 1,920 MiB with 180 keep frames,
            // disable the DM_VK_ROOM_MB slash, and keep GPU-written terrain clipmaps protected above 2 GiB free.
            out.add("DM_MEM_FILEBACK_TEXTURE=1");
            // (2.0.770) At least this much really free: with 100-250 MiB Android killed and restarted the home screen twice a second for minutes, and GPU hangs came with it
            out.add("DM_MEM_FREE_KEEP_MB=768");
            out.add("DM_MEM_FREE_KEEP_NORMAL_MB=128");   // (2.0.773) the zone GPU memory comes from: 45-100 MiB free there set off 344 kills in 100 s with 400-500 free in all
            out.add("DM_VK_IMG_FB_AVAIL=0");
            out.add("DM_VK_MEM_TRIM_AVAIL_MB=2048");
            out.add("DM_VK_IMG_SWAP_AVAIL_MB=2048");
            out.add("DM_VK_SCRATCH_IDLE_MB=48");
            out.add("DM_VK_IMG_TARGET_MAX_MB=1920");
            out.add("DM_VK_IMG_KEEP_FRAMES=180");
            out.add("DM_VK_ROOM_MB=0");
            out.add("DM_VK_IMG_GPU_AVAIL_MB=2048");
            // Place large (~220 MiB) texture pools in 64 MiB parts on demand instead of blocking 205-408 ms at once.
            out.add("DM_VK_PLACE_PART_MB=64");
        } else if (totalMem > (9L << 30)) {
            // 12 GiB tier (e.g., Thor Pro): lean cache + demand-paged 32 MiB pool slices.
            out.add("DM_VK_MOD_RELEASE=1");
            // (2.0.795) One grass buffer for all frames in flight: a 12 GB Odin 2 held three of 128 MiB in Hyrule Field, and Android closed the game (two players' reports)
            out.add("DM_VK_MESH_ARENA_SHARE=1");
            // (2.0.866) As over 12 GiB since 2.0.770, with less: an Odin 2 of 12 GB (six reports) had 96-325 MiB really free at its lowest, 400-640 in between. Five of the six runs ended
            // as another app's screen took the top for half a second (the game then no longer the app Android spares), with 1.4-1.9 GB still available
            out.add("DM_MEM_FREE_KEEP_MB=512");
            out.add("DM_MEM_FREE_KEEP_NORMAL_MB=128");
            out.add("DM_VK_PCACHE_SPLIT_SKIP=1");   // (2.0.728) the shader cache file let go once the driver's disk cache is seen to hold it
            out.add("DM_VK_PSO_SLOTS=1");
            out.add("DM_VK_PSO_KEPT_MS=24");
            out.add("DM_VK_PREWARM_RECENT=1024");
            out.add("DM_VK_POOL_FB_SAMPLE=4");
            out.add("DM_VK_MESH_ARENA_IDLE_MS=2000");
            out.add("DM_VK_IMG_FB_AVAIL=1");
            out.add("DM_VK_SCRATCH_IDLE_MB=32");
            out.add("DM_VK_IMG_TARGET_MAX_MB=1024");
            out.add("DM_VK_IMG_KEEP_FRAMES=60");
            out.add("DM_VK_IMG_GPU_AVAIL_MB=1536");
            out.add("DM_VK_PLACE_PART_MB=32");
            out.add("DM_VK_TEX_PRELOAD_MB=96");
            out.add("DM_VK_PREPARE_SLOTS=1");
            out.add("DM_VK_SCRATCH_KEEP_MS=0");
            out.add("DM_VK_SCRATCH_READY=0");
        } else {
            // <= 9 GiB tier (e.g., 8 GiB Thor Base — prevents area-transition OOM spikes & hard freezes
            // under relaxed OOM policies / TG NO LIMIT by placing pools in 16 MiB parts, turning off
            // speculative texture preloading, shrinking sampled blocks to 4 MiB, and capping live caches).
            out.add("DM_VK_MOD_RELEASE=1");
            // (2.0.728) An 8 GB Thor ran out of memory loading an area: the shader cache file held 234 MiB, and one spike had set all three mesh arenas to 96 MiB
            // (DM_VK_MESH_ARENA_HW: each new one starts at the largest any needed). Each learns its own size here, from 32 MiB, and gives back what it does not use after 3 s
            out.add("DM_VK_MESH_ARENA_SHARE=1");   // (2.0.795) one for all frames in flight, as on 12 GB: three of 32 here before the first field (three players' reports)
            java.util.Collections.addAll(out, "DM_VK_PCACHE_SPLIT_SKIP=1", "DM_VK_MESH_ARENA_HW=0", "DM_VK_MESH_ARENA_START_MB=32", "DM_VK_MESH_ARENA_SHRINK_MS=3000");
            out.add("DM_VK_PSO_SLOTS=1");
            out.add("DM_VK_PSO_KEPT_MS=24");
            out.add("DM_VK_PREWARM_RECENT=512");
            out.add("DM_VK_POOL_FB_SAMPLE=4");
            out.add("DM_VK_MESH_ARENA_IDLE_MS=1500");
            out.add("DM_MEM_FILEBACK_ADAPTIVE=1");
            out.add("DM_MEM_FILEBACK_TEXTURE=1");
            out.add("DM_VK_IMG_FB_AVAIL=1");
            out.add("DM_VK_TEX_PRELOAD=0");
            out.add("DM_VK_PLACE_PART_MB=16");
            out.add("DM_VK_IMGMEM_SAMPLED_BLOCK_MB=4");
            out.add("DM_VK_IMGMEM_SAMPLED_MAX_KB=1024");
            out.add("DM_VK_IMG_RESERVE_MB=768");
            out.add("DM_VK_IMG_TARGET_MAX_MB=640");
            out.add("DM_VK_IMG_KEEP_FRAMES=30");
            out.add("DM_VK_IMG_EMERG_MB=384");   // (2.0.806) nearly out: the 30 frame keep gives way before Android closes the game; (2.0.831) 256 came seconds before the end, with 1,434 MiB of images at 337 available
            out.add("DM_VK_IMG_GPU_AVAIL_MB=1024");
            out.add("DM_VK_IMG_PARK_ONCE_MB=4");
            out.add("DM_VK_UPLOAD_BATCH_MB=16");
            out.add("DM_VK_UPLOAD_INFLIGHT_MB=64");
            out.add("DM_VK_SCRATCH_IDLE_MB=16");
            out.add("DM_VK_PRUNE_MS=3");
            out.add("DM_VK_PREPARE_SLOTS=1");
            out.add("DM_VK_SCRATCH_KEEP_MS=0");
            out.add("DM_VK_SCRATCH_READY=0");
        }
        return out;
    }

    /** The bundled driver, installed once per APK driver (the player may remove or replace it afterwards: it is not put back), then picked when no default is set. A newer
     *  APK driver takes the place of the one an earlier APK bundled wherever that one is picked (the default, a game's own pick): the player had not chosen a driver of
     *  their own there, only the app's. The earlier one stays installed, to pick again. A driver the player installed themselves is never replaced */
    static void ensureDriver(Context c) {
        String asset = BuildConfig.NX_BUNDLED_DRIVER;
        if (!BuildConfig.NX_ALPINE || asset == null || asset.isEmpty()) return;
        Context app = c.getApplicationContext();
        SharedPreferences p = Prefs.of(app);
        if (asset.equals(p.getString("bundled_driver", ""))) return;
        new Thread(() -> {
            try (InputStream in = app.getAssets().open("drivers/" + asset)) {
                GpuDriver.Info i = GpuDriver.install(app, in, asset.replaceAll("\\.zip$", ""));
                String was = p.getString("bundled_driver_dir", "");
                if (was.isEmpty()) was = earlierBundled(app, i);   // (an APK before 0.3.53-alpine68, build 441, kept no folder name)
                String now = i.dir.getName();
                GpuDriver.Info def = GpuDriver.selected(app);
                if (def == null || (!was.isEmpty() && def.dir.getName().equals(was))) GpuDriver.select(app, i);
                if (!was.isEmpty() && !was.equals(now)) {
                    SharedPreferences.Editor e = p.edit(); String pre = Prefs.gameKey("gpu_driver", "");
                    for (java.util.Map.Entry<String, ?> en : p.getAll().entrySet())
                        if (en.getKey().startsWith(pre) && was.equals(en.getValue())) e.putString(en.getKey(), now);
                    e.commit();
                }
                p.edit().putString("bundled_driver", asset).putString("bundled_driver_dir", now).commit();
                Log.i("nxnative", "Alpine bundle: GPU driver " + i.label() + " installed from the APK");
            } catch (Throwable e) {
                Log.w("nxnative", "Alpine bundle: the APK's GPU driver " + asset + " not installed: " + GpuDriver.why(e));
            }
        }, "bundled-driver").start();
    }

    /** The folder of the driver an earlier Alpine APK bundled: one built by ci/build_turnip_thor.sh ("Alpine Turnip <version> - Thor Max (<commit>)", "Mesa Turnip ..." before build 442), other than the
     *  one just installed; "" when there is none or more than one */
    private static String earlierBundled(Context c, GpuDriver.Info now) {
        String found = "";
        for (GpuDriver.Info i : GpuDriver.installed(c)) {
            if (i.dir.equals(now.dir) || !(i.name.startsWith("Alpine Turnip ") || i.name.startsWith("Mesa Turnip ")) || !i.name.contains(" - Thor Max (")) continue;
            if (!found.isEmpty()) return "";
            found = i.dir.getName();
        }
        return found;
    }
}
