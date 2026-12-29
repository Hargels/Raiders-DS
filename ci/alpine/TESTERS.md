# Alpine tester bundle: the game on the AYN Thor Max

This bundle is a test build of Alpine, made for the AYN Thor Max. It contains:

- `Alpine-test-<version>-Thor-Max.apk`: the app (package `dev.nxnative.android.thormesh`, shown as **Alpine test <version>**).
- `Alpine-Turnip-…-Thor-Max-….zip`: the Turnip GPU driver (Mesa's Turnip, built by this project; "Alpine Turnip" in Settings > GPU driver) built for the Thor Max's Adreno 740. The APK carries the same driver and installs it on its first start, so you only need this zip to reinstall it by hand.
- This guide.

It contains no game files. You need your own dump of the game from your own console, prepared in the app as usual (add the game, then **Prepare**).

## What is built in

The app uses these settings for the game unless you set them yourself. Anything you set in Game settings, Advanced, Extra environment or `env.txt` wins.

- **GPU driver:** the bundled Turnip driver is installed and picked as the default driver on the first start. A driver you pick for the game yourself wins. An update with a newer bundled driver takes the old bundled one's place wherever it was picked (the old one stays installed); a driver you installed yourself is left alone. The first session on a new driver starts slowly and stutters while its pipelines are built again.
- **Pipelines:** prewarm on (`DM_VK_PREWARM=1`): the game's shipped list of pipelines and those of your earlier runs are made ahead in the background; two background compiles at once (`DM_VK_PSO_SLOTS=2`); a 250 ms per-frame budget for compiles a draw needs (`DM_VK_PSO_KEPT_MS=250`).
- **RAM saver:** on (Game settings › RAM saver): texture and shader pools are kept in a file instead of the app's own memory. Leave it on: without it the game was killed for memory within minutes. If you turned it off, turn it back on.
- **Memory:** texture cache ceiling 1024 MiB (`DM_VK_IMG_LIMIT_MB=1024`), reserve 4096 MiB, memory pools placed in 256 MiB parts, 16 MiB image blocks, soft textures on. Once the startup pipelines are made, the pipeline cache read from the last runs is let go (the pipelines in use keep what they need), and new pipelines are saved beside it.
- **Detail:** `DM_OOT_LOD_SCALE=0.50`, `DM_OOT_LOD_STEP_SCALE=1`, `DM_OOT_FOLIAGE_DISTANCE=35`, `DM_OOT_SHADOW_RANGE=50`: the balance of foliage and shadows the test runs used. Up to build 450 the step scale was 0.30 with an automatic lowering under load, and trees broke up and vanished at middle distance; if you added `DM_OOT_LOD_STEP_SCALE=1` or `DM_OOT_LOD_FAR_ADAPT=0` to Extra environment yourself, you can remove them. The game's own draw distance is kept: a shorter one (`DM_OOT_DRAW_DISTANCE`) makes the sun show through buildings and trees.
- **Graphics preset:** Balanced (at the top of the game's page, from 2.0.750). Fastest has less grass; Quality and Original bring back more of the game's own shadows, grass and distances, and run slower in big areas.
- **Skip turf (the frozen area):** off (Game settings › Game options, also in the in-game panel). In the frozen area it takes the game from 9-11 fps to about 17 by leaving out the turf grass, which shows nothing there. It turns the ground plain brown in grassy places such as the ranch and the desert valley: switch it on in the in-game panel in the frozen area and off when you leave.
- **Skip hidden plant passes (experimental):** off (Game settings › Game options, also in the in-game panel). Leaves out two plant passes that changed nothing on screen in the open field and the frozen area. Build 449 had a grass version of it on by default, which turned the ground plain brown in the ranch and the desert valley; it is gone. If you try this one, report any place where plants look thin or missing.
- **Shaders:** the townspeople and other characters use a cheaper vertex shader form (2 pool slots instead of 4): about a quarter less GPU time for them in the town.
- **Presenting:** a frame goes to the screen once its GPU work is done (`DM_VK_PRESENT_ORDER=0`); 0.3.53's faster way repeated a few frames in a loop at area loads on the Thor.
- **Logging for reports:** pacing lines every 3 s, long-frame reports, texture cache state (`DM_VK_PACE_LOG=3000`, `DM_LONGFRAME=1`, `DM_VK_IMG_DIAG=5`).

### Protection against Android's low-memory kills

The game needs most of the Thor's memory. Android kills the app on the screen last, but the game loses that protection whenever another app takes the top. On the Thor that happened at every outdoor scene load: the app on the bottom screen took the top, and the game was killed a second or two later. This build guards against it:

- **The bottom screen goes black while the game shows** (`NX_COVER_SCREENS=0`: off). The screen belongs to the game, so the app that was there can no longer take the top from it. A tap on it hands the controls straight back to the game. It comes back when you leave the game.
- **Room for the big shadow map:** every outdoor scene makes a 300 MB shadow map. The texture cache clears out the previous scene's textures in that same frame (`DM_VK_ROOM_MB=0`: off). Expect one longer hitch at the scene load.
- **Memory warnings:** when Android warns that memory is low, the game pauses background shader compiles, shrinks the texture cache to what the last few seconds used and gives memory back (`DM_VK_MEM_TRIM=0`: off). If another window still takes the top, the game tries to take it back (`NX_TOP_RECLAIM=0`: off).

These are also on by default in this build, and each has a switch to turn it off for an A/B test:

| What | Off with |
|---|---|
| Raw memory helpers keep their pool entry in registers | `DM_VK_GMEM_CACHE=0` |
| Shader loads moved to their first use (no register spills) | `DM_VK_SINK=0` |
| Two mesh workgroups per GPU wave (mesh drawing through compute) | `DM_VK_MESH_PAIR=0` |
| The pipeline cache of the last runs let go after the startup pipelines | `DM_VK_PCACHE_SPLIT=0` (`=1`: at the first memory warning) |
| Old render targets dropped once their memory was drawn over by another one | `DM_VK_IMG_GPU_STALE=0` |
| Characters' vertex shaders with 2 pool slots and 1 stretch (4 and 2: as built) | `DM_VK_REPLAY_SLOTS=4` and `DM_VK_REPLAY_GAPS=2` |

## Updates

From v2 on, the app checks for a new tester release each time it starts and offers it on a page with its notes: tap Update, and Android asks you to confirm (the first time, it asks you to allow installs from the app). Settings › Updates › Check for updates checks at once. It installs over your app, so your saves and the prepared game stay. If a release needs new shaders, its notes say so.

Settings › About › What's new shows what changed in this version and the ones before it.

## Frame generation (Lossless Scaling)

Frame generation needs Lossless.dll from Lossless Scaling for Windows, which you must own; it is not included. Put it in Download, or open a game's Frame generation (or Settings › Defaults for all games › Frame generation), tap Choose my Lossless.dll and pick it wherever it is. The app remembers your file and takes a newer copy of it at the next start. The top of that screen says which file is in use, and Forget my file goes back to looking in Download and the other usual folders.

## Before you play

1. Install over an earlier Alpine test build. If Android refuses the update, do not uninstall: that deletes your saves. Send us the message instead.
2. Close other apps.
3. Expect the first run to stutter while shaders compile. Judge speed from the second run.

## What to test

A short route covers most of what we look at:

1. **Starting forest**: start and walk around for a minute.
2. **Open field**: run across the field for 3 to 5 minutes, through the grass, at day and at night if you can.
3. **Busy town square**: walk through the crowd; this is the heaviest scene.

Watch for:

- **Crashes or the game closing**: note what you were doing.
- **Wrong pictures**: missing or flickering grass, foliage or terrain, black or white areas, stretched geometry.
- **Speed**: the overlay's fps in each place.

## Sending a report

1. After a run, open the app's log for that run. After a crash, the "The game stopped unexpectedly" dialog has **Send report** (from 2.0.774; **Share log** before). If something only looked wrong, open the in-game menu and tap **Mark this moment** right away, then use Help › **Report a problem**. Otherwise, the newest file in `Android/data/dev.nxnative.android.thormesh/files/logs/`.
2. If the game was killed or crashed, **start the game once more** (to the title screen is enough), then send that log too. The record of how the previous run ended, and its memory trail, are written at the top of the next run's log.
3. Send the log (and its `.digest.txt` if there is one) with a sentence on what you did and what you saw, and your phone model.

For a speed report, play the same open-field spot twice: once as it is, and once with `DM_VK_GPUPROF=90` in Extra environment (the GPU profiler: slower on purpose, only for the log).
