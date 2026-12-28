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
<a href="#build-test-publish">Development</a> ·
<a href="README.fr.md">Français</a>
</p>

XRecomp is a free Android app that plays games of the **original Xbox** (2001) from your own discs. It is not an
emulator that interprets the game while you play: it translates the game's code once, on your device, then runs the
result as native code.

**No game is included**, and the app is **experimental**: the 23 games we check all start on our test device, but none was
played to its end yet ([results](#games-we-checked)).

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

> **These pictures show the new interface**, the default since release 0.19.12. It was tried in an emulator; its full
> trial on a real handheld is still to come. To go back to the old one: **Settings › General › New interface**.

## Install and play

You need an Android 11 device with a 64-bit ARM chip ([which ones?](#will-it-run-on-my-device)) and a game you dumped
from your own disc: a disc image (`.iso`, `.xiso`) or the disc's extracted folder (the one with `default.xbe`).

1. **Install.** Download `xrecomp-v<version>.apk` from the
   [latest release](https://github.com/MisterAlex95/Xrecomp/releases/latest) and open it on your device. Android asks
   once to allow installs from your browser or file manager.
2. **Choose your games folder.** The app lists the games it finds there.
3. **Prepare.** Open a game and press **Prepare**. Keep the device plugged in: on an AYN Thor it takes about 6 minutes
   for most games and up to 22 for the largest; expect more on a slower chip, up to an hour with less
   than 6 GB. You can leave the app meanwhile. It is
   done once per game, and again after some updates.
4. **Play**, with the device's buttons, a controller or the touch controls.

Each release's notes say what changed and what is known to fail: [releases](https://github.com/MisterAlex95/Xrecomp/releases).
The [test build](https://github.com/MisterAlex95/Xrecomp/releases/tag/xrecomp-latest) follows every change: newer, less tested.

Something fails? **Check my library**, in the library's options, tries every game you own and says how far each one gets.
Then [tell us](https://github.com/MisterAlex95/Xrecomp/issues/new?template=game-report.yml): that report holds no game
data.

## What works today

| | State |
|---|---|
| **Games** | The 23 original Xbox games we check all start on the one device we test on, and 21 keep running ([list](#games-we-checked)). Others may fail. There is no code made for one game: a fix helps every game |
| **Prepare on the device** | Works, without a computer |
| **Picture** | Higher resolution (2×, 3×…), widescreen, screen shaders. OpenGL ES by default, a Vulkan renderer as an experiment |
| **Controls** | Built-in buttons, controllers, touch controls you can move and resize |
| **Comfort** | Settings per game, cheats, mods, fast-forward, copies of your saves |
| **Second screen** | On dual-screen handhelds: tools (save, load, sound, speed) and panels you choose, such as filters or enlarged parts of the picture. Tried in an emulator only: their effect on speed and heat is not known |
| **Save states, resume, rewind** | For some games only: the app says when a game cannot. A saved state shows a picture of the game (since 0.19.14) and loads **only in the version of the app that made it** |

<!-- checked games: begin -->
### Games we checked

On 2026-12-27, on an AYN Thor (Snapdragon 8 Gen 2), the app's own **Check my library** prepared each of these 23 games
on the device, then ran it for three minutes with a scripted controller. **All 23 start and show a picture; 21 get the
best grade**: at the end they still ran, drew and read the controller. Star Wars: Knights of the Old Republic and Star
Wars: Knights of the Old Republic II are one grade below. These were test builds: some of their fixes came after release
0.19.14, which may do less well.

The figures are frames per second at 4 times the console's resolution. Many Xbox games aim for 30.

| Game | OpenGL ×4 | Vulkan ×4 |
|---|---|---|
| Beyond Good & Evil | 40 | 58 |
| Black | 30 | 30 |
| Burnout 2: Point of Impact | 59 | 59 |
| Burnout 3: Takedown | 59 | 60 |
| Crash Bandicoot: The Wrath of Cortex | 59 | 59 |
| Crimson Skies | 30 | 30 |
| Dead or Alive 3 | 60 | 59 |
| Doom 3 | 30 | 30 |
| Fable: The Lost Chapters | 30 | 30 |
| Forza Motorsport | 30 | 30 |
| Grand Theft Auto: San Andreas | 30 | 30 |
| Halo 2 | 30 | 30 |
| Halo: Combat Evolved | 30 | 30 |
| Jade Empire | 58 | 58 |
| Jet Set Radio Future | 60 | 60 |
| Max Payne | 59 | 59 |
| Oddworld: Munch's Oddysee | 50 | 50 |
| Project Gotham Racing | 58 | 59 |
| Sonic Heroes | 59 | 60 |
| Soulcalibur II | 56 | 55 |
| Star Wars: Knights of the Old Republic | 54 | 53 |
| Star Wars: Knights of the Old Republic II | 29 | 29 |
| The Elder Scrolls III: Morrowind | 50 | 59 |

<sub>Oddworld is a European disc: 50 is its full speed. The two Knights of the Old Republic spend most of the test in
videos.</sub>

**Which settings?** On this device, 4× costs nothing in nearly every game: start there, with OpenGL. Beyond Good & Evil
is the exception: keep it at 2× in OpenGL, or take Vulkan for 4×.

<details>
<summary><b>Every setting, game by game</b></summary>

GL is OpenGL ES, VK is Vulkan; ×1 is the console's own resolution; « max » is ×4 with widescreen and 16× texture
filtering.

| Game | GL ×1 | GL ×2 | GL ×3 | GL ×4 | GL max | VK ×1 | VK ×2 | VK ×3 | VK ×4 | VK max |
|---|---|---|---|---|---|---|---|---|---|---|
| Beyond Good & Evil | 59 | 59 | 50 | 40 | 40 | 59 | 59 | 58 | 58 | 59 |
| Black | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 |
| Burnout 2: Point of Impact | 60 | 59 | 59 | 59 | 59 | 59 | 60 | 59 | 59 | 59 |
| Burnout 3: Takedown | 59 | 59 | 59 | 59 | 59 | 59 | 59 | 59 | 60 | 60 |
| Crash Bandicoot: The Wrath of Cortex | 59 | 59 | 59 | 59 | 60 | 58 | 60 | 60 | 59 | 60 |
| Crimson Skies | 29 | 29 | 29 | 30 | 30 | 23 | 20 | 23 | 30 | 18 |
| Dead or Alive 3 | 59 | 59 | 60 | 60 | 59 | 59 | 59 | 59 | 59 | 59 |
| Doom 3 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 |
| Fable: The Lost Chapters | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 |
| Forza Motorsport | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 |
| Grand Theft Auto: San Andreas | 30 | 30 | stopped | 30 | stopped | stopped | stopped | 30 | 30 | stopped |
| Halo 2 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 |
| Halo: Combat Evolved | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 | 30 |
| Jade Empire | 59 | 59 | 59 | 58 | 58 | 58 | 59 | 59 | 58 | 59 |
| Jet Set Radio Future | 59 | 59 | 60 | 60 | 59 | 59 | 59 | 59 | 60 | 59 |
| Max Payne | 60 | 59 | 59 | 59 | 59 | 59 | 59 | 59 | 59 | 59 |
| Oddworld: Munch's Oddysee | 50 | 50 | 50 | 50 | 50 | 50 | 50 | 50 | 50 | 50 |
| Project Gotham Racing | 59 | 59 | 59 | 58 | 58 | 59 | 59 | 60 | 59 | 59 |
| Sonic Heroes | 59 | 59 | 60 | 59 | 59 | 59 | 59 | 59 | 60 | 59 |
| Soulcalibur II | 54 | 54 | 54 | 56 | 54 | 55 | 55 | 54 | 55 | 55 |
| Star Wars: Knights of the Old Republic | 56 | 55 | 55 | 54 | 55 | 55 | 55 | 55 | 53 | 51 |
| Star Wars: Knights of the Old Republic II | 29 | 29 | 29 | 29 | 29 | 29 | 29 | 29 | 29 | 29 |
| The Elder Scrolls III: Morrowind | – | – | – | 50 | – | – | – | – | 59 | – |

<sub>Measured over two days with successive test builds; the ×4 columns are the most recent. « stopped »: the game
froze in that run, with a build older than the fix for it; Crimson Skies' other Vulkan columns are also from before it
was made faster. « – »: not measured.</sub>

</details>

**What this does not say.** Three minutes is the start of a game, and none was played to its end: a later level can
still show a wrong picture, slow down or stop. The check measures speed, it does not judge the picture. Only one device
was used. Psychonauts, tried on a computer only, reaches its first scenes.
<!-- checked games: end -->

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
a game again. But saved states of original Xbox games do not load in another version: **save inside the game before you
update**.

**Is there a version for computers?** The releases are for Android only. The macOS, Linux and Windows code is still in the
repository, [to build yourself](docs/DEVELOPMENT.md#on-a-computer).

**I want to help.** Trying the games you own and reporting the result is the most useful thing. For code, start with
[docs/DEVELOPMENT.md](docs/DEVELOPMENT.md) and [CONTRIBUTING.md](CONTRIBUTING.md).

## Build, test, publish

No game file is needed. With Docker, from the root of the repository:

```bash
docker build -f tools/docker/linux.Dockerfile --target test .      # the tests, as CI runs them
docker build -f tools/docker/android.Dockerfile --target prepare-apk-out --output type=local,dest=out .   # the APK
```

| Path | What |
|---|---|
| `android/` | The app |
| `tools/` | What Prepare runs: reads the game's code and translates it to C (Python) |
| `src/`, `include/` | What stands in for the console: kernel, graphics, sound, controllers (C) |
| `consoles/` | The work on other consoles |
| `tests/` | The C tests |
| `docs/` | Everything else: [index](docs/INDEX.md) |

- Without Docker, how it works, the full map: [docs/DEVELOPMENT.md](docs/DEVELOPMENT.md). The app's build and signing:
  [docs/android/toolchain.md](docs/android/toolchain.md).
- To try the app without a game: [our small test program](tools/demo_title/README.md).
- A release is published by merging its release pull request, on the maintainers' side:
  [docs/releases/README.md](docs/releases/README.md#making-a-release-maintainers).

## Credits and licence

XRecomp began as a fork of [sp00nznet/xboxrecomp](https://github.com/sp00nznet/xboxrecomp): the Xbox runtime and the
recompiler are the work of sp00nz and its contributors ([CONTRIBUTORS.md](CONTRIBUTORS.md)). Its sound and graphics
code derives from [xemu](https://xemu.app). Please report XRecomp's problems here, not to them.

The licence is [MIT](LICENSE), except for the third-party parts listed in [NOTICE](NOTICE) and [LICENSES/](LICENSES/)
(the code from xemu is LGPL-2.1 or later). The app shows them under About › Licences. Security: [SECURITY.md](SECURITY.md).

XRecomp is not affiliated with, or endorsed by, Microsoft or any game publisher. Trademarks belong to their owners.
Issues and pull requests that contain game code or game data are deleted.
