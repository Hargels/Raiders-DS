<p align="center"><img src="images/raiders-ds.svg" alt="Raiders DS icon: one splat of ink over two screens" width="120"></p>

# Raiders DS

A dual-screen build of **[Alpine](https://github.com/AlpineBuilds/alpine-releases)** for Splatoon Raiders on the AYN Thor. It is made to run cooler and has an ink-covered second screen. This is an unofficial fork: please report problems here, not to Alpine.

**Early: not tried on a device yet.** No game files are included. You need your own copy of the game, update 65536.

## What is different from Alpine 2.0.896

- **Run cooler:** Off, Cool (40 fps at most) or Coolest (30 fps at most), changed while you play. Cool is on at first. It keeps every thread off the hottest CPU core, lets the graphics chip slow down while it waits, and lets a graphics thread sleep sooner.
- **Second screen:** a new look in four pairs of inks, with your level, shards and ship level at a glance, and the chip's temperature next to the frame rate. What it tells you about raids, foes, gadgets and materials is Alpine's work.
- **Its own app:** it installs beside Alpine, with its own saves. Problem reports are not sent to Alpine.

The splats and drips are drawn by the app. Pictures, names and letters of the game are read from your own copy, on your device.

## License and credits

GPL-3.0-or-later as a whole, as Alpine is; the project's own files are MIT ([LICENSE](LICENSE), [NOTICE](android/NOTICE.md)). Built on Alpine by AlpineBuilds, [Banana Native](https://git.eden-emu.dev/moceure/BananaNative) and nxnative; [Alpine's credits](https://github.com/AlpineBuilds/alpine-releases/blob/main/CREDITS.md) list everyone else. The temperature reading comes from [Elden DS](https://github.com/Hargels/elden-DS). The changes were written with Claude, an AI model by Anthropic.

Raiders DS is a fan project, not connected to Nintendo, AYN or Alpine.
