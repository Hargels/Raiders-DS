# Yoshi and the Mysterious Book (`0400245021D2C000`)

A Switch 2 game: update v131072 (Ver. 1.0.2 on its title screen), SDK 20.5.15 built for the Switch 2 (`Ounce`). Unreal Engine 5.4.4 (`SDK MW+EpicGames+UnrealEngine-5_4_4` in `main`; project `PJ045`, platform `Sage`) with its deferred renderer on NVN2. Modules `main`, `subsdk2` (NintendoSDK_movie) and `sdk`; `sdk` and the movie module are the builds Hyrule Warriors: Age of Imprisonment runs. **Plays on the Mac** at 60 fps from a new save: the opening movie, Mr. E's dialogue, Chapter 1's page, the first habitat, walking, jumping and the flower friend, ending an exploration, a save, and a reload of that save. No IPA has been built. **Android:** in Alpine since 2.0.855, not run yet ([below](#android)).

## What it needs

| Setting | Where | Why |
|---|---|---|
| `mem_alias 0x118000000`, `mem_reserve 0x140000000` (the Mac; 16 GB since 2.0.855, for Android) | [`game.tsv`](game.tsv) | Engage's 5 GB block. Unreal's engine region takes 4.06 GB of it (the rewriter's engine-wide gate) and the allocator is the host's (the engine-wide cut). See [Memory](#memory) |
| Node area cut 1 GB → 62 MB (`sdk+0x14df18` / `+0x14dfa4`) | [`dm/tools/sdk_patches.py`](../../../dm/tools/sdk_patches.py) SDK-wide rule, no build ID | without it the engine region did not fit and `nninitStartup` called `exit(1)` |
| `mem_stack 0x10000000`, `app_pool 0x240000000` | `game.tsv` | as Donkey Kong Bananza, the Switch 2's 9 GB |
| `sys_resource 0x1400000` | `game.tsv` | the NPDM declares 20 MB, so virtual address memory is on |
| `depth_mode zero` | `game.tsv` | the game sets near = 0, so pipeline bases made offline use `main0_z` |
| `pad_layout full` | `game.tsv` | a 3D field and both triggers in use |

`subsdk0` (NVIDIA's DLSS library, 41 MB) and `subsdk1` (CUDA) are not loaded: `main` takes nothing from them that the host does not supply. There is no `tex_dyn_slots`: the translator traces every read's handle in the 1,519 shaders of the playtests.

## Files

- One [NUP container](../../../docs/development.md#the-packing-script-in-detail) of 41 GB: the base game and update v131072, whose RomFS (20 GB, 147 files) is whole. No NACP; the name comes from the profile.
- RomFS: one IoStore container, `PJ045/Content/Paks/PJ045-Sage.utoc` / `.ucas` (19 GB, TOC version 6, Oodle, 84,412 chunks), `PJ045-Sage.pak` (102 MB, 4,723 files: configs and the global shader cache), and loose movies under `PJ045/Content/Movies` (`.mp4` for the opening, the title and the ending, `.webm` for the staff roll).

## Shaders

- 133,154 in [`shader_map.tsv`](shader_map.tsv) (45,614 vertex, 60,840 pixel, 21,654 compute, 5,041 mesh, 5 geometry), split in 76 s: Unreal Engine 5.4 shaders for the Switch 2.
- The runs here used a partial Mac library of the keys the playtests asked for, listed in [`shader_seen.tsv`](shader_seen.tsv) (1,519, of which 395 come from [PR 1261](https://github.com/seedds/nxnative/pull/1261)'s runs through part of the second level) ([Building selected Mac shaders](../../../docs/development.md#building-selected-mac-shaders)), which takes about a minute to build. A full build is not estimated yet; Pokopia's similar map came to about 6 hours on an M4 Pro. All of the listed shaders translate. With no stamp the host logs a red line at each start and every c1 takes its own 64 KiB.
- Resolved: 3 pixel shaders of the playtests lost 5 texture reads, handles built under a guard, 130 reads in 78 shaders of the whole map. `6f91c450371a880c` (`MM_Masked_SingleLayerWater`) and `c132ee1a17f37080` (`M_HoneyPoolB`) each lost a gather through a register (0x364) of the depth behind the water, c3 +0x18 | +0x68. Both draw on Chapter 1's page, and with the gather's result 0 the pool's water surface there is darker and has no foam. `cbd80cb96ad38a61`, a global lighting pass that draws at the title, lost 3 reads, with no difference in the title's picture. `03be149072c3a673` (`MI_SingleLayerWater_PansySanA`), which draws in the first habitat, read c3 +0x18 with no sampler word; that change was not compared in a picture. Across the map, 189 reads in 152 shaders had that form.
- Resolved: the uniform vote 0x886 writes UP, not P: VOTEU writes the uniform predicate. The handles above do not depend on it, and which pictures it reaches is still unknown.
- Open: SURED.MAX.U64 (33,550 uses in the map, Nanite's visibility buffer) is refused at translation, so those shaders are left out. The first chapter does not ask for them. `SageEngine.ini` sets `r.Nanite.*`, so another level might.

## Frame rate

- Current: 60 fps, the game's own: `rhi.syncinterval=1` in `DefaultDeviceProfiles.ini`, so no `fps_target`. In the first habitat on an M6 Mac with 16 GB, frame time p50 16.7 ms, p95 17.1 ms, CPU about 47% of one core and 1.5 W, with an occasional long frame of 65–79 ms. Long frames were not traced.

## Memory

- Current: `nninitStartup` reserves a 62 GB region, and the rewriter's engine-wide gate gives it 4.06 GB. Unreal's FMallocBinned3 is replaced by the host's allocator through the engine-wide cut (`main+0x11aa0`).
- The alias region is mapped up to +3.51 GB, +3.51 GB and +3.75 GB after one, two and three entries into the first habitat, of 4.38 GB; about 3 GB is mapped at a time. 5.6 GB resident, about 3 GB of Metal allocations.
- Open: later chapters are not measured, and the room left is about 0.6 GB. If they run out, a Mac can take Splatoon Raiders' 16 GB alias region; an iPhone cannot.

## Saves

- The save is one file, `Slot00`. The game creates it empty when New Game is chosen, and writes it (308 KB) when an exploration ends. So until then a reboot shows New Game again. The title then lists the slot, and Start Game continues at Chapter 1's page with the discovery recorded.

## Android

- **Before its first run (2.0.855):** the profile is the Mac's with the 16 GB alias region of the other Switch 2 games, handheld mode and timestamps by segment. Alpine starts it (`AlpineBundle.YOSHI_DEFAULTS`) with what [Orbitals](../040032B023CA4000/README.md), the other Unreal Engine 5 game, needed for a whole picture. Prepare builds the 1,519 shaders of [`shader_seen.tsv`](shader_seen.tsv) and the shader layer makes the others as the game asks for them, so a new area can lack things for a moment the first time.
- **"Also build all shaders" stopped (2.0.855, AYN Thor Max, 2026-12-27):** the code was rewritten in a minute (155 MB of `main`); the shader split then read for nine minutes and said the file may be damaged. It is not: the shaders are inline in 57,695 cooked packages packed with Oodle, and the split asked for the Mac's decoder for those (`oodle_ask`), while the phone's own (`OodleService`) was used for shader archives alone, and was not started for this game either: `PackService.unreal` looked for `ue_` rows, which this profile has none of (now also for a marker below `Content/Paks`). It asks the phone's now (from 2.0.857; not run on a device; three million requests, so expect it to be slow). The game needs none of this step: Finish without shaders, and it makes them as it plays.
- **To look at first:** walls or characters black, things missing, the water of Chapter 1's page, the red lines PR 1261 names on the second level, how much of the alias region is mapped, and whether anything asks for a shader with SURED.MAX.U64.

- **The chapter's page is the slow place (AYN Thor Max, Turnip, 2.0.860):** the habitats take 11-12.5 ms of GPU time (640x360, upscaled by the DLSS stand-in) and hold 60; a page takes 20-40 ms (25-34 fps), the GPU 98 % busy. It draws at 1280x720 without upscaling, and with a habitat's preview open a second scene at 860x484 (about 7 ms). Costliest: the depth prepass (`d23f62829431ade6`, one model of 1.33 M vertices in 6 draws: 2.9 ms on one page, 7.6 on another), the base pass 5-7, the motion pass (`c0:91`) 4.7-5.0, the same model's outline (`e1279d2de7ce2c5e`) 2.7, a half-size compute step (`b979d75a8038d5d2` and others) 2.7-3.3, the 6144x2048 shadow map 2.1-2.6.
- **The pages alone, faster (2.0.867, under test):** the game sets `r.ScreenPercentage` to 50 in a habitat and has it at 0 or 100 elsewhere, so `ue_set` rows with a condition hold on the pages only. 0 is what it has until the first habitat; after one, 2.0.868 (condition `=0`) never held again and the page was back at 25 fps (a player's run, 38.6 ms: the whole picture, so not 50 either). The condition is `!0..100` since 2.0.869. Live on Chapter 1's page (AYN Thor Max, 2026-12-27; 38.6 ms, 25 fps as it is): `r.SkeletalMeshLODBias` 1 36.4 ms and 2 35.7, `r.DepthOfFieldQuality` 0 35.9 (1 nothing), both (1 and 0) 34.0 ms and 28.3 fps, both with 83 % 31.4 ms and 30.9 fps, 67 % alone 32.3 ms and 29.7 fps. No difference seen from the models, the background sharper without the depth of field, the page a little softer at 83 %. One picture at 83 % had a white glow over the page, a second had none: to be watched. Without effect: `r.Velocity.EnableVertexDeformation` 0 (the motion pass stays), `r.AmbientOcclusionLevels` 0, `r.GTAO.Downsample`, `r.StaticMeshLODDistanceScale` 2, `r.Shadow.MaxCSMResolution` 1024, `r.Lumen.DiffuseIndirect.Allow` 0; `r.Shadow.CSMCaching` 1 cost 0.8 ms. Writing 0 while a habitat is open takes its upscaling away (44 fps): the condition is what keeps these rows off it.
- **Render mode, measured (2.0.863, AYN Thor Max):** straight to memory (`TU_DEBUG=sysmem`) saves 2.92 ms a frame on a page (+- 0.79, 10 comparisons), so it stays on. The first page with it: 26-29 fps at 34-37 ms of GPU time (the largest view), 41 at 22; the second habitat of that run 49-57 fps at 17-20 ms.
- **Second run (2.0.864):** the same choice again, 2.58 ms (+- 0.76). In the first habitat 53-60 fps; a new discovery (`PansySan_GreenArch`) turned the companion to its page and was drawn, each drawing made in 0.3-0.5 s.
- **Render mode (2.0.862):** Turnip was left to choose between tiles and straight to memory; in Orbitals that choice cost 10-15 % on just such passes. `DM_VK_TU_TUNE` measures both, with `DM_VK_TU_TUNE_MS=16` only on the pages. The log's `render mode` line has the verdict. The picture is the same either way.

## The companion

Begun in 2.0.856, its pages since 2.0.858; what is known from the files and from the reflection tables in `main` (build `893c30e7…`):

- **What there is to show.** `AchievementsDataTable` (a row for each discovery: its kind, related ones, its picture), `CourseDataTable` (a habitat: `maxFlowerCount_` at 0x20, its creatures), `WorldDataTable` (a chapter: the stars it asks for, `openConditionCount_` at 0xc), `CharacterUnitDataTable` (a creature), `SensorCollectionDataTable` (the exploration tools), all in `Content/Assets/DataTable`; the words in `Content/Localization/Game/<language>/Game.locres` in the `.pak`, 14 languages. Each discovery has a drawing of its own below `UI/Widgets/Textures/CoursePageCharactorIllust` (`_L` large, `_C` small, `_S` and `_M` masks by their names).
- **A discovery's drawing (2.0.864).** The table names its small picture (`_C`, 220 px, colour) in field 18, or an empty one there and the picture in 19 where a page does something with it (43 rows; without it they showed a bare check mark), the large one (`_L`, 880 px) in 13: red its lines, green where the wash lies, blue how light it is. `YoshiArt.compose` puts the small one's colours under the large one's lines. Field 4 (0 to 3) is how much room the book gives it, field 2 its stars. Two of the 1,639 rows have neither picture nor caption and are left out: the game counts 1,637.
- **The pages (2.0.864).** A habitat has a title page (every discovery a mark) and pages set like the book's: two rows, a size 2 with a row to itself, a size 3 with a page in the book's frame, the gaps in the book's script (`TextDecoration`). The game's own page widgets (`Blueprints/UI/PictureBookPage/CharacterPage`) are not read. One still to be made is a shadow, its place for words the unreadable script until its hint was asked for. Drawings are made page by page and kept as WebP.
- **Turning a page (2.0.867).** The whole sheet bends round a cylinder and shows its back (`page_turn.h`, drawn by the CPU into one picture: this screen is not the GPU's for this game), under the finger while it is held; let go early it falls back. The contents lie before a habitat's title page.
- **Finding the way (2.0.869).** The bar's first button is always the habitat being played, or the last one that was (kept in the preferences), at the page it was left at; from its own pages it leads to its title page. The one opened from the contents has its name beside the page number. A Collection button on every page after the first leads to the title page, where all the discoveries stand (2.0.870; the page number does too). The contents mark the habitat being played. A new discovery turns to its page from anywhere in the book.
- **Set as the book sets its pages (2.0.871).** After the game's own creature page: a page before the leather with the creatures of the chapter as tabs above it (`TU_TabBase01`; a red ribbon on the habitat being played), each drawing on a wash (`TU_MissionSilhouetteBase02`) with the leaves and its stars under it (`TU_Rank01Ribbon00`, `TU_Starmark00`, whose colours are channels) and its caption in the headings' letters. The notes are the game's `<discovery>_FlavorText1` and `_FlavorText2` (467 and 70), on paper with tape (`TU_SensorCustomize_Memo00`, `_Tape00`): of what was made, and not with hints off. Discoveries whose field 18 holds the clear picture stand together on a page with a title, `<creature>_GroupAchievement1_CaptionText` (one key is short of a letter); not shown as a group when there is one alone.
- **Yoshi's colour (2.0.871).** He is white in the `_C` pictures; `_M` (497 of them) has his body in red and his shoes in green, for the player's colour. `YoshiArt.dress` makes him green with orange shoes.
- **Drawn on a computer.** Robolectric 4.16 with native graphics draws `YoshiCompanionView` from the pulled files: `YoshiArt.ready` filled by hand, a `YoshiLive` made of lines, the view measured at 1240x1080.
- **How its files are read.** `YoshiBook.java` reads the cooked tables (rows of unversioned properties) and the `.locres`; `OrbitalsFiles.java` the pictures: the packages here close with the engine's tag, 4 bytes behind the texture's measures, and a small texture's block height follows the console's rule (1.5 times its rows).
- **The player's progress.** `YsGameInstance.gameData_` (0x2c0) holds the parts: play 0x28, world map 0x40, characters 0x68, achievements 0x70, picture book 0x78, tools 0x80 and the creatures' own. What lies in them has no reflection table; it was compared in a running game (none made, six, ten discoveries):
  - achievements: a list of all 1,637 `AchievementsObject` at 0x90; each has its name at 0x28, `EAchievementsFlag` at 0x30 (bit 0 made, 1 hint opened), where it was made at 0x40 and 0x50 (doubles, across and up) and in which habitat at 0x58.
  - world map: the habitat being played at 0x30 (its creature at 0x38), the chapter at 0x48.
  - `CourseGameState` of a habitat: a byte for each of its Smiley Flowers taken in this visit (list at 0x430) and those from before (0x440). Where the save keeps them is still to be seen: `PlayCourseData` has the habitat's number of them at 0x44, and 0x40 before it is taken for the ones found.
  - An empty folder `temp/<title>/art` gets `live-N.bin` every minute and a half: these parts as they lie in memory, now and then with every object's name.

## Driving it on the Mac

Run headless, `DM_CTL` at a control file. The work folder has `boot.sh <secs> <log>`, `ctl.sh` (control lines, `snap NAME`, `wait S`), `to_level.sh`, `keys.sh <logs>` (adds the keys the logs ask for and builds them), `loop.sh` and `run/save_ref` (Chapter 1's page, after one exploration).

From an empty save: at 70 s `A` (title), 8 s later `A` (New Game), 10 s later `Plus` then `Plus~2` skips the movie, 15 s later 34 `A` presses 3 s apart through the dialogue. The magnifier is on the left stick: from the centre, `LLeft~0.4` and `LDown~0.25` put it on the flower, then `A`, about 9 more presses into the first habitat. `LRight` walks, `A` jumps. In a habitat: `Plus`, `LDown` four times, `A` (End Exploration), then `A` a few times to the page.

From `save_ref`: at 72 s `A`, 8 s later `A`, 14 s later the book is open at Chapter 1.

## Open

- Current, on chain 1df0f6cd2b57: Chapter 1's page with the pool's water fixed, and the first habitat plays with no new red line.
- Current, on chain 9bb5d8678204: the first habitat's picture and frame times are as on 3dd02e581c0c, the pause menu's blurred background included. The black background seen there earlier did not come back on this route.
- Reported by [PR 1261](https://github.com/seedds/nxnative/pull/1261), not run here: the first level and part of the second work; "Who's there?" has the game's picture behind it on a Switch 2, never black; on the second level the red lines `program has no vertex shader`, `dispatched program has no compute shader`, `image read as float` (format 13) and a geometry shader `502dcf1ce20751aa_b` with no vertex shader.
- The second level on the 5 GB block (see [Memory](#memory)), later chapters, the picture against a Switch 2, listening to the sound (audio opens and starts with no red line), the `.webm` staff roll, Nanite.
- An IPA: the 5 GB block suits iOS, but no iOS shader build or iPhone run has been done.

## Found on this game

- Unreal Engine 5.4 shaders for the Switch 2: `shaders: 0` from the split.
- [The SDK's address-region node area](../../../docs/reference/memory.md#the-sdks-address-region-node-area): `nninitStartup` exits. The rule for this `sdk` also matches those of Mario Kart World and Donkey Kong Bananza.
- More than 16 vertex attributes: every bind refused.
- Images and buffer textures with their handle in a uniform buffer: compute passes skipped.
- A guarded load whose destination is its address: the scene's instance data read at index 0.
- Texture and sampler words in either order: the G-buffer bound as dummies, a black picture.
- Buffer textures behind handles in uniform buffers, and rows of finalized descriptors: flat-coloured objects, and a new Metal texture per bind.
- A deferred write under a false guard: the white-out from bloom.
- Ampere forms with a handle in a register, and SURED's other operations.
- [TXD through a uniform register kept no handle](../../../docs/reference/shaders.md#txd-through-a-uniform-register-kept-no-handle): reads deleted in 14,079 shaders the playtests have not reached.
- [Layer entry points with the point size passed by reference](../../../docs/reference/shaders.md#layer-entry-points-with-the-point-size-passed-by-reference): 38 vertex shaders without them.
- Handles built under a guard the read's guard cannot be tied to: the water on Chapter 1's page.
- VOTEU writes the uniform predicate: 7,560 of its shaders change, no picture does so far; in the keys asked in play only `cbd80cb96ad38a61`, whose uniform registers under the vote are unused.
- Texture views re-made for finalized textures every submission: resolved. Its menus read finalized textures' buffers as 2D rows (114,091 binds to frame 5,100 from an empty save); kept by the memory they view they made 40,308 rows views, kept with the texture 788.
- **GPU page faults with water puddles (2.0.864-865, AYN Thor Max, open, harmless so far):** one bad read a frame while a single layer water material draws (pixel shader `58ec9ded574f5f70`, on the chapter maps and in some habitats); no cost in speed and no hang from it: [rendering.md](../../../docs/reference/rendering.md#a-gpu-hang-or-lost-device-in-warm-play-android-open).
