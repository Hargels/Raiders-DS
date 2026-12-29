<div align="center">

<p><img src="android/images/alpine-logo.svg" alt="Alpine logo" width="128" /></p>

# Alpine

<p>
  <a href="https://github.com/AlpineBuilds/alpine-releases/releases">
    <img src="https://img.shields.io/github/v/release/AlpineBuilds/alpine-releases?include_prereleases&style=for-the-badge&label=Tester%20Build&color=3FC7A8&labelColor=0E2540" alt="Latest Tester Build" />
  </a>
  <a href="https://ko-fi.com/alpineonandroid">
    <img src="https://img.shields.io/badge/Support%20on-Ko--fi-FF5E5B?style=for-the-badge&logo=ko-fi&logoColor=white&labelColor=0E2540" alt="Support Alpine on Ko-fi" />
  </a>
</p>

<p>
  <strong>Alpine</strong> is a performance-tuned Android native ARM64 Vulkan runtime and Turnip GPU driver build,<br />
  profiled and optimized for the <strong>AYN Thor Max</strong> (Snapdragon 8 Gen 2 · Adreno 740 · Turnip).
</p>

<p>
  <a href="https://github.com/AlpineBuilds/alpine-releases/releases"><strong>Tester Releases</strong></a>
  &nbsp;&middot;&nbsp;
  <a href="https://ko-fi.com/alpineonandroid"><strong>Support on Ko-fi</strong></a>
  &nbsp;&middot;&nbsp;
  <a href="#setup"><strong>Setup</strong></a>
  &nbsp;&middot;&nbsp;
  <a href="#building-and-development"><strong>Development</strong></a>
</p>

</div>

---

Alpine executes native ARM64 code directly on the device CPU, provides host system services, and translates graphics workloads to Vulkan with a bundled Turnip driver and performance-tuned Android runtime.

> [!NOTE]
> Unofficial, independent, and experimental open-source project. Contains no copyrighted software, firmware, or keys and decrypts nothing. [More](docs/players/about.md).

> [!CAUTION]
> **Never uninstall Alpine to install a newer build.** Uninstalling deletes your saves and prepared packs. Every Alpine APK is signed with the same key and installs directly over the previous build.

## Focus & Highlights

- **Vulkan & memory performance tuning:** flat sparse GPU memory window (`DM_VK_GMEM_FLAT=1`, `DM_VK_GMEM_FLAT_BIG=1`), async pool give-back worker (`DM_VK_UNPLACE_ASYNC=1`), low-overhead hot replay (`DM_VK_REPLAY_HOT=1`), narrowed GPU barriers (`DM_VK_RP_BAR_NARROW=1`), learned storage-image intent (`DM_VK_IMG_STORAGE_LEARN=1`), per-band dirty hashing (`DM_VK_BANDS_HASH=1`), adaptive file-backed texture pools (`DM_MEM_FILEBACK_TEXTURE=1`), stale GPU-target reclamation, and live anti-thrash retention.
- **Bundled Alpine Turnip driver:** built in CI alongside the APK (`thor-build.yml`) and installed automatically on first launch for Adreno 740 / Snapdragon 8 Gen 2.
- **Alpine Night launcher:** dark mountain-night theme, in-app tester updater backed by [alpine-releases](https://github.com/AlpineBuilds/alpine-releases), dual-screen top-focus protection for the AYN Thor Max, and one-tap log sharing.

## Compatibility & Engineering Notes

See [dm/games/README.md](dm/games/README.md) and [docs/guides/experimental-games.md](docs/guides/experimental-games.md) for detailed runtime profiles, status, and known issues.

## What You Need

- An Android 13+ device with a Snapdragon (Adreno) GPU and at least 12 GB of RAM (16 GB strongly recommended; primary testing is on the 16 GB **AYN Thor Max**).
- Your own legally backed-up software files.
- Optional: a Mac or Windows PC for faster offline shader packing, and active cooling for extended sessions.

## Setup

1. Install the latest Alpine APK from [**alpine-releases**](https://github.com/AlpineBuilds/alpine-releases/releases) (install directly over any existing Alpine build—never uninstall) and grant **All files access**.
2. On first launch, Alpine installs and selects its bundled Turnip driver automatically.
3. Add your files in Alpine and tap **Prepare** to build the local shader cache on-device (or pack on a computer following [PC or Mac packing](docs/guides/pc-mac-packing.md)).
4. Keep **Game settings › RAM saver** enabled, close background apps, and tap **Play**.

## Support & Reporting Issues

- **Support development:** Optional donations help fund testing and driver work at **[ko-fi.com/alpineonandroid](https://ko-fi.com/alpineonandroid)** — every Alpine build remains free.
- **Diagnostics:** Run **Settings › Readiness check** first, and share the newest log from `Android/data/dev.nxnative.android.thormesh/files/logs/` (or **⋯ › Share log**).
- **Bug reports:** Open an [issue](https://github.com/AlpineBuilds/alpine-thor-build/issues/new/choose) with your device, build number, and session log. See [Troubleshooting](docs/guides/troubleshooting.md).

## Guides & Docs

[Getting started](docs/guides/getting-started.md) ·
[PC or Mac](docs/guides/pc-mac-packing.md) ·
[Storage access](docs/guides/storage-access.md) ·
[Saves](docs/guides/saves.md) ·
[Packs and app updates](docs/guides/packs-and-updates.md) ·
[GPU drivers](docs/guides/gpu-drivers.md) ·
[Troubleshooting](docs/guides/troubleshooting.md) ·
[Experimental games](docs/guides/experimental-games.md) ·
[Tester guide](ci/alpine/TESTERS.md)

[Features](docs/players/features.md) ·
[Performance](docs/players/performance.md) ·
[How it works](docs/players/how-it-works.md) ·
[About](docs/players/about.md) ·
[History](docs/players/history.md)

## Building and Development

- **Android & CI builds:** [.github/workflows/thor-build.yml](.github/workflows/thor-build.yml) builds the bundled Turnip driver, native Android libraries, and signed Alpine APK (`-PnxApp=thormesh -PnxLabel=Alpine`).
- **Architecture & contributor guides:** [AGENTS.md](AGENTS.md), [docs/agents/README.md](docs/agents/README.md), [android/README.md](android/README.md), [docs/reference/README.md](docs/reference/README.md)

## Contributors

Thank you to everyone whose upstream work and pull requests built the foundation Alpine runs on:

<!-- contributors:start -->
[1982tito](https://git.eden-emu.dev/1982tito), [aidankinzett](https://git.eden-emu.dev/aidankinzett), [Amost-](https://github.com/Amost-), [blasteryui](https://git.eden-emu.dev/blasteryui), [casual-goon](https://git.eden-emu.dev/casual-goon), [Cer0-D](https://git.eden-emu.dev/Cer0-D), [cr1stian](https://git.eden-emu.dev/cr1stian), [dopper](https://git.eden-emu.dev/dopper), [drew2388](https://git.eden-emu.dev/drew2388), [endSly](https://git.eden-emu.dev/endSly), [FrenklinFish](https://git.eden-emu.dev/FrenklinFish), [huahuahuahuahuahuahuahua](https://git.eden-emu.dev/huahuahuahuahuahuahuahua), [iH8Ecchi](https://git.eden-emu.dev/iH8Ecchi), [inazuma2k8](https://git.eden-emu.dev/inazuma2k8), [ishtiaq156](https://git.eden-emu.dev/ishtiaq156), [ligne12](https://git.eden-emu.dev/ligne12), [loganrennick](https://git.eden-emu.dev/loganrennick), [lsmsmx](https://git.eden-emu.dev/lsmsmx), [miol7s.h](https://git.eden-emu.dev/miol7s.h), [mleo2003](https://git.eden-emu.dev/mleo2003), [MOHAMM3DX](https://git.eden-emu.dev/MOHAMM3DX), [nebadasSwifty](https://git.eden-emu.dev/nebadasSwifty), [nevercholt](https://git.eden-emu.dev/nevercholt), [Omnicrash](https://git.eden-emu.dev/Omnicrash), [P1R4N351](https://git.eden-emu.dev/P1R4N351), [parsifal295](https://git.eden-emu.dev/parsifal295), [pyrodonkey](https://git.eden-emu.dev/pyrodonkey), [racerx](https://git.eden-emu.dev/racerx), [Raphix91](https://git.eden-emu.dev/Raphix91), [sabogalc](https://git.eden-emu.dev/sabogalc), [ts-miller](https://git.eden-emu.dev/ts-miller), [v0lumehi](https://git.eden-emu.dev/v0lumehi), [vscunha](https://git.eden-emu.dev/vscunha), [Wick3dPhant0m](https://git.eden-emu.dev/Wick3dPhant0m), [wraphs](https://git.eden-emu.dev/wraphs)
<!-- contributors:end -->

## Licence and Credits

The Android app is **GPL-3.0-or-later** as a whole ([android/NOTICE.md](android/NOTICE.md)), including frame generation ported from [Eden](https://git.eden-emu.dev/eden-emu/eden) / [lsfg-vk](https://github.com/PancakeTAS/lsfg-vk) and task/mesh shader lowering from [switch2mac](https://github.com/azmasm/switch2mac) / [Eglantine](https://github.com/djihads80/eglantine). Each release is built from its tagged commit.

Alpine builds on open-source upstream components (MIT / GPL-3.0-or-later; see [LICENSE](LICENSE), [android/NOTICE.md](android/NOTICE.md), [dm/third_party](dm/third_party/README.md), and [docs/nxnative.md](docs/nxnative.md#acknowledgements)).

Do not request copyrighted files, keys, or dumps.
