<p align="center"><picture><source media="(prefers-color-scheme: light)" srcset="docs/images/readme/banner-light.webp"><img src="docs/images/readme/banner-dark.webp" alt="XRecomp: original Xbox games, recompiled on your Android device and played as native code"></picture></p>

<p align="center">
<a href="https://github.com/MisterAlex95/Xrecomp/releases/latest"><img src="https://img.shields.io/github/v/release/MisterAlex95/Xrecomp?label=release" alt="Latest release"></a>
<a href="https://github.com/MisterAlex95/Xrecomp/actions/workflows/tests.yml"><img src="https://github.com/MisterAlex95/Xrecomp/actions/workflows/tests.yml/badge.svg" alt="Tests"></a>
<a href="LICENSE"><img src="https://img.shields.io/badge/licence-MIT-blue" alt="MIT licence"></a>
</p>

<p align="center">
<a href="#install-and-play">Install</a> ·
<a href="#what-works-today">What works</a> ·
<a href="#will-it-run-on-my-device">Devices</a> ·
<a href="#questions">Questions</a> ·
<a href="docs/DEVELOPMENT.md">Development</a> ·
<a href="README.fr.md">Français</a>
</p>

XRecomp is a free Android app that plays games of the **original Xbox** (2001) from your own discs. It is not an
emulator that interprets the game while you play: it translates the game's code once, on your device, then runs the
result as native code.

**No game is included**, and the app is **experimental**: a few games are playable today, many are not yet.

<picture><source media="(prefers-color-scheme: light)" srcset="docs/images/readme/how-it-works-light.svg"><img src="docs/images/readme/how-it-works-dark.svg" alt="1. Your game, from a disc you own. 2. Prepare, once: the app translates the game's code and compiles it on your device. 3. Play: the game's code runs natively."></picture>

## See it

| Browse your library | Prepare a game, once |
|---|---|
| ![The library: moving through the shelves, by state then by name](docs/images/readme/clip-library.webp) | ![Preparing a game: progress bar, then Play, then the game](docs/images/readme/clip-prepare.webp) |
| **Tune the picture** | **The menu, in game** |
| ![Picture profiles with a before and after view](docs/images/readme/clip-picture.webp) | ![The in-game menu over the paused game](docs/images/readme/clip-menu.webp) |

<sub>Filmed in the real app, on an Android emulator. The game shown running is [our own small test program](tools/demo_title/README.md),
which prepares in under a minute; a real game takes much longer. The other titles and covers are invented.</sub>

<details>
<summary><b>More pictures</b>: game page, settings, light look, phone</summary>

| Dark | Light |
|---|---|
| ![Library, dark](docs/images/readme/library-dark.webp) | ![Library, light](docs/images/readme/library-light.webp) |
| ![Game page, dark](docs/images/readme/game-page-dark.webp) | ![Game page, light](docs/images/readme/game-page-light.webp) |
| ![Picture profiles, dark](docs/images/readme/profile-dark.webp) | ![Picture profiles, light](docs/images/readme/profile-light.webp) |
| ![On a phone, dark](docs/images/readme/phone-dark.webp) | ![On a phone, light](docs/images/readme/phone-light.webp) |

![The in-game menu](docs/images/readme/game-menu.webp)

</details>

> **These pictures show the new interface, still on trial.** It is off until you turn it on: **Settings › General ›
> New interface (trial)**. It is in the [test build](https://github.com/MisterAlex95/Xrecomp/releases/tag/xrecomp-latest);
> release 0.19.11 and older do not have it.

## Install and play

You need an Android 11 device with a 64-bit ARM chip ([which ones?](#will-it-run-on-my-device)) and a game you dumped
from your own disc: a disc image (`.iso`, `.xiso`) or the disc's extracted folder (the one with `default.xbe`).

1. **Install.** Download `xrecomp-v<version>.apk` from the
   [latest release](https://github.com/MisterAlex95/Xrecomp/releases/latest) and open it on your device. Android asks
   once to allow installs from your browser or file manager.
2. **Choose your games folder.** The app lists the games it finds there.
3. **Prepare.** Open a game and press **Prepare**. Keep the device plugged in: it takes about 20 to 30 minutes on a fast
   handheld with enough memory, up to an hour on a device with less than 6 GB. You can leave the app meanwhile. It is
   done once per game, and again after some updates.
4. **Play**, with the device's buttons, a controller or the touch controls.

Something fails? **Check my library**, in the library's options, tries every game you own and says how far each one gets.
Then [tell us](https://github.com/MisterAlex95/Xrecomp/issues/new?template=game-report.yml): that report holds no game
data.

## What works today

| | State |
|---|---|
| **Games** | A few original Xbox games are playable on the one device we test on, others only start, many fail. There is no code made for one game: a fix helps every game |
| **Prepare on the device** | Works, without a computer |
| **Picture** | Higher resolution (2×, 3×…), widescreen, screen shaders. OpenGL ES by default, a Vulkan renderer as an experiment |
| **Controls** | Built-in buttons, controllers, touch controls you can move and resize |
| **Comfort** | Settings per game, cheats, mods, fast-forward, copies of your saves, a panel on the second screen of dual-screen handhelds |
| **Save states, resume, rewind** | For some games only: the app says when a game cannot |

**Other consoles.** The app shows the original Xbox only for now, to get it right first (release 0.19.11 and older still
show others). The repository also holds work on other consoles at various stages ([list](consoles/README.md)); we make
no promise about when, or whether, they come back to the app.

## Will it run on my device?

These are **estimates of 2026-12-24**, except « tested »: a real game was played on that device.

| | Minimum | Recommended |
|---|---|---|
| Android | 11, 64-bit ARM | same |
| Graphics | OpenGL ES 3.0 | same |
| Chip | Snapdragon 865 | Snapdragon 8 Gen 2 |
| Memory | 4 GB | 8 GB |
| Free storage | the game (up to about 7 GB) + 2 GB to prepare | same |

| Device | Original Xbox |
|---|---|
| **AYN Thor** (Snapdragon 8 Gen 2) | **tested** |
| AYN Odin 3, KONKR Pocket FIT 8 Elite, Retroid Pocket 6, Pocket Nova, AYANEO Pocket DS / ACE / S2 | should work |
| Snapdragon 865: Thor Lite, Retroid Pocket 5, MANGMI Pocket Max / AIR X Pro | borderline |
| Anbernic RG 477M / 477V / 557 | borderline (their GPU was never tried) |
| Entry-level handhelds | unlikely |

Phones with a chip of the same class should behave alike; none was tested. Every handheld, the reasons and the sources:
[docs/android/devices.md](docs/android/devices.md).

## Questions

**Do you provide games, or tell where to find them?** No. Use games you dumped from discs you own. Nothing from a
game leaves your device when it is prepared.

**Do I need a BIOS or files from the console?** No.

**Will an update delete my games or saves?** No. Install the new version over the old one. Some updates ask to prepare
a game again.

**Is there a version for computers?** The releases are for Android only. The macOS, Linux and Windows code is still in the
repository, [to build yourself](docs/DEVELOPMENT.md#on-a-computer).

**I want to help.** Trying the games you own and reporting the result is the most useful thing. For code, start with
[docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) and [CONTRIBUTING.md](CONTRIBUTING.md).

## Credits and licence

XRecomp began as a fork of [sp00nznet/xboxrecomp](https://github.com/sp00nznet/xboxrecomp): the Xbox runtime and the
recompiler are the work of sp00nz and its contributors ([CONTRIBUTORS.md](CONTRIBUTORS.md)). Its sound and graphics
code derives from [xemu](https://xemu.app). Please report XRecomp's problems here, not to them.

The licence is [MIT](LICENSE), except for the third-party parts listed in [NOTICE](NOTICE) and [LICENSES/](LICENSES/)
(the code from xemu is LGPL-2.1 or later). The app shows them under About › Licences. Security: [SECURITY.md](SECURITY.md).

XRecomp is not affiliated with, or endorsed by, Microsoft or any game publisher. Trademarks belong to their owners.
Issues and pull requests that contain game code or game data are deleted.
