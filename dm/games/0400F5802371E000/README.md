# ELDEN RING Tarnished Edition (`0400F5802371E000`)

A Switch 2 game: base build `v0`, which a .nup of the release names `v131072` (display version 1.0.1, the same code), SDK 19.3.9 built for the Switch 2 (`Ounce`), NVN2. FromSoftware's engine (`GR_Ounce64_Master.nss`) with Havok (`hk2018_1_0_r1`), Wwise, Bink 2, Scaleform and Oodle. Modules `main` and `sdk`; `subsdk0` (DLSS/NGX) and `subsdk1` (CUDA) have no imports from `main` and are not loaded.

**Alpine: added in build 877, not run here yet.** The profile and its findings are Banana Native's (adb327d3 and the commits named below, GPL, by mircowuffwuff), which plays it to open Limgrave on an AYN Odin 3. The Adreno 740's measurements and the repairs marked so are Elden Native's (0xm3trix, MIT).

## What it needs

| Setting | Where | Why |
|---|---|---|
| `mem_reserve 0x270000000`, `mem_alias` / `mem_stack 0x10000000`, `app_pool 0x240000000` | [`game.tsv`](game.tsv) | the Switch 2 9 GB pool; `main` opens a heap of 8.81 GB (`nninitStartup`) with no virtual address memory |
| `mem_used 0x5600000` | `game.tsv` | the loaded modules are larger than the 64 MB reported by default, and the heap is all the rest of the pool (Elden Native) |
| `sys_resource 0x0`, `core_mask 0x3f` | `game.tsv` | the NPDM declares no system resource, and its thread capability allows cores 0 to 5 |
| `romfs_marker shader/shaderbdle.shaderbdlebnd.dcx`, `zip_store .dcx:.pck:.bk2:.metallib` | `game.tsv` | 41.14 GB of RomFS (113,673 files): DCX archives, Wwise banks and Bink 2 movies |
| `shader_groups /shader/=shader` | `game.tsv` | the shaders are `CGSB` NVN2 records in the BND4 archives of `/shader/*.dcx` |
| `depth_mode zero` | `game.tsv` | the game calls `nvnDeviceSetDepthMode` with near = 0 |
| `storage_classes on` | `game.tsv` | its texture allocator picks the memory pool by `GetStorageClass`; with 0 for every texture the 512 MB one ran out before the title screen ([Texture storage classes](../../../docs/reference/nvn-objects.md#texture-storage-classes-getstorageclass)) |
| `fps_target 60` | `game.tsv` | `CSFlipper` waits out 25 ms docked and 33 ms handheld while the game steps by the real time ([the table](../../../docs/reference/frame-rate.md#fromsoftwares-csflipper-frame-time-table-found-by-its-lookup)) |
| `dlss_input_range 2 1` | `game.tsv` | handheld draws the scene at 1536x864 into a network of that size; with one input size the picture is cut to its top left quarter |
| `vrs_passes`, `option DM_VK_VRS_COARSE` | `game.tsv` | Lighter shading: 1.0 ms docked and 3.6 ms handheld on an Adreno 830 (Banana Native), off by default |
| `window_host on` and the options `DM_ER_*` | `game.tsv`, [`eld_host.c`](../../host/android/eld_host.c) | the picture's size, the 3D scene's and the game's own quality settings, which the console has no menu for (Elden Native) |
| hardware rows | [`readiness.tsv`](readiness.tsv) | tessellation, draw parameters and BC textures are required |

No `patches.py`. Alpine's settings for it are `AlpineBundle.ELDEN_DEFAULTS`.

## Shaders

`shader_map.tsv` has 21,260 shaders (4,971 vertex, 38 hull, 88 domain, 25 geometry, 15,996 pixel, 142 compute): 21,211 from 52,174 `CGSB` records in the 12 `/shader/*.dcx` archives (7 `DFLT` zlib, 5 `KRAK` Oodle Kraken) and 49 out of `main`. The targeted split reads those 12 files alone. The five Kraken streams go to the game's own `OodleLZ_Decompress`: Prepare on the phone starts it in a process of its own (`OodleService`, `PackService.dcx`), as for Unreal's archives.

33 domain shaders read storage buffers through `c0` 0x310 (`vk_android_build.py` `SSBO`, `vka_bind.c` `C0_SSBO_DS`).

`vk_prewarm.tsv` has the 31 compute pipelines of a Mac run. The graphics recipes need a run on a phone.

## What the renderer does for it

- **Tessellated draws** (particles, water, the Guidance of Grace) are drawn; before build 877 every patch draw was left out. Their triangles, spacing and winding come from the NVN2 control sections, and four particle pairs and the grace's ribbon, whose sections name nothing, are quads (`vka_tess.h`).
- **Occlusion counts** begin at the first report: the game never resets the counter and reads pairs of a running total, about 120 a frame ([the note](../../../docs/reference/rendering.md)).
- **Cube views** that count their layers in cubes (its light probes: 0 + 1 of 128x128x6).
- **Early discards** keep their pixel as a helper (`DM_VK_KILL_DEMOTE`): SpeedTree's leaves (`c9f357c54e529405`, `3a53875efd246495`, `d262dc6a53b71188`) otherwise sample mips 5 to 11 up close.
- **Three guards** in `eld_host.c` where `main` follows a pointer that can be missing: skipping Melina's cutscene, Continue with shadows at their lowest, and a graphics worker's resource list. Each checks its instructions first.

## The companion screen

**From 2.0.891 (rendered from a real save and the game's files off the device, not yet seen on one): the game's pause menu beside the game.** `EldenCompanionView.java`: the world map is what lies there, five of the menu's framed pictures at the foot turn it to Grace (the road, the Great Runes, the lands), Inventory, Status and System. What the player has comes from the save alone (`EldenState.java`), read again when the game writes it, so the player's place is that of the last save.

- **The painting** (`EldenArt.map`): `L2` is 9 x 9 tiles of 256, column from the left, row from below. Every tile is there in each mix of map fragments found; the name's last eight digits are the bits. `M00` 0 to 12 are goods 8600 to 8612 and 13 is 8618; `M01` 0 to 4 are 8613 to 8617; `M10` 0 to 4 are 2008600 to 2008604. 15 to 20 are seas and edges without a fragment (when the game opens them is not known: here with the lands around them). All zeroes is the unfound map.
- **Places on it:** a square of the world's grid (area 60 or 61, 256 long, the block and region numbers of the save) at `(x - 27.5) / 45` from the left and `(64.5 - z) / 45` from above, both in parts of the nine tiles; the save's own x and z are from the square's middle. Checked by eye on the coast, Redmane Castle and Castle Sol. Caves and catacombs (areas 30 to 59) and the Roundtable have no place on it.
- **What is worn:** 22 numbers at the character's block + 0x2f4 (left and right hand by turns, three each; arrows, bolts; from 12 on head, chest, arms, legs; from 17 on talismans), the same again as handles, then the bag at + 0x3a8.
- **The items' pictures** (`eld_companion.c`): which `MENU_ItemIcon_<n>` belongs to an item is in the item tables, open in memory once the game runs. They are found by the name of their kind and checked against `paramdef.paramdefbnd` (goods 0xb0 a row, picture at 0x30; weapons 0x298, 0xbe; talismans 0x60, 0x26; armour 0x1a0, 0xa6; ashes 0x60, 0x04). Read once, kept in the app's cache; the log says `item pictures: 5 of 5 tables`. Without them the slots show names.
- A weapon's `materialSetId` (0x5c) of 2200 is taken for somber stones and 0 for ordinary ones; the tables of 1.0.1 have it so (Rivers of Blood, Moonveil and Reduvia 2200; Longsword and Halberd 0).

**From 2.0.892 (rendered off the device with a real save; the world's tables below not yet read on one): records, ways and stories.** The item pictures of 2.0.891 were read on the AYN Thor Max on 2026-12-28 (5 of 5 tables, 6,812 rows).

- **What is done** (`EldenFlags.java`): the save's event bits, 0x1BF99F bytes, a thousand events a block of 125. Which block lies where is a rule: 0 to 9, 60 to 100, 110 to 990 by tens; the Lands Between's squares from 1,848 on, 280 a column and 7 a row (their blocks 0, 2, 4, 5, 7, 8, 9); the Land of Shadow's before and between them; the dungeons nine each. Checked against all 11,920 blocks known (seven of a test map are left out) and on a Switch save. The way to the bits (`EldenState.walk`): spells 0x74, items at hand 0x8c, gestures 0x18, shots 4 + 8 n, worn 0x9c, tears 0xc, the face 0x12f, the chest 0x6010, gestures 0x100, regions 4 + 4 n, the horse 0x28, lost runes 1 + 0x44 when there are any, 8, the menu's 8 + 0x1000, 0x34, 0x1b588, the hints' 8 + size, 3, 0x1a. The PC's layout, unchanged here (version 260).
- **Where things are** (`eld_companion.c` `nxhost_eld_world`, `EldenWorld.java`): nine tables out of the running game, kept in the app's cache (`eld-world-1/world.bin`): graces, the lists they are shown in, great foes (`GAME_AREA_PARAM_ST`: the event that says beaten, the place), places, what lies about and what foes leave (`ITEMLOT_PARAM_ST`, twice: a row's number is the map's), what is sold, and `WORLD_MAP_LEGACY_CONV_PARAM_ST`, which brings a dungeon's points to the open world. A thing lying in the open is known to its square (256 long) only.
- Names of foes: `assets/companion/elden_foes.tsv`; the guide: `elden_guide.txt`, own words, every place and item in it by the game's own name.
- The Shadow of the Erdtree's texts are in the `_dlc01` files; `_dlc02` holds only stand-ins (read wrongly up to 2.0.891: those items had no names).

`EldenCompanionView.java` with `EldenLands.java` (its lists and sums, this app's own words); what is done is what the player marks. Its letters are the game's (`EldenArt.java`, `EldenFiles.java`): `font/eu_std/font.gfx` (the menus) and `font/eu_map/font.gfx` (the map) lie plain in the RomFS, one `DefineFont3` tag each, and become TrueType fonts on the phone.

Every text and picture is a `KRAK` DCX: `msg/<language>/*.msgbnd` (FMG texts), `menu/{hi,low}/01_common.tpf` (the icons, placed by `.sblytbnd`), `menu/71_maptile.tpfbhd` / `.tpfbdt` (16,402 map tiles: `M00` the Lands Between, `M01` below ground, `M10` and `M11` the Land of Shadow; `L0` to `L2` from near to far; the last number a mask of what is uncovered). They need the game's own decoder, so an empty folder `art` in the game's temp folder has the app unpack the texts, the `L2` tiles and the icons there once, for work on the companion.

## Measured elsewhere, to check here

- Adreno 740, 1920x864, a still view in Limgrave (Elden Native): 26.56 ms of GPU time as translated, 23.67 with the arithmetic worked out ahead (`DM_VK_SPV_FOLD`), 30.1 to 31.4 fps. The split of the geometry pass (`DM_VK_RT_TRIM_SPLIT`) 25.6 to 27.2 fps in one run, 25.8 to 27.8 in another.
- Adreno 840: passes compared by serial (`DM_VK_RT_SERIAL`) 216 to 182 a frame, 31.27 to 30.67 ms; parts of 256 draws 28.6 to 30.0 fps; the masked targets left out at a pass's start 31.27 to 30.78 ms.
- Adreno 830 (Banana Native): with 8 submissions in flight the recording waited 13 ms a frame for the oldest one. Elden Native found 12 best and 16 no better (more frames over 40 ms), 24 no better.
- Memory: 5.4 to 5.6 GiB resident on Turnip in open Limgrave.
- Tried there without gain: moving discards in the landscape's shader, optimizing whole modules, depth-only vertex shaders, narrower render areas, MAILBOX, folding barriers in the encoder.

## Open

- Everything on this page is to be confirmed by a first run on the AYN Thor.
- The haze and leaf-mask changes Elden Native makes for the Adreno 740 are not taken: they change the game's look, and the leaves' cause is treated above.
- Its ocean repair (the forward sea's domain shader `c6c41a9524e01df2` writes a clip plane and cuts/flickers the water at screen center; Elden Native #45) is ported in `vka_shader.c` (`er_ocean_clip`, `DM_ER_OCEAN`, on by default) via a generic SPIR-V `BuiltIn ClipDistance` scan independent of translator IDs.
- Qualcomm's own driver: stripes from small compute workgroups and blue skin (Banana Native).
