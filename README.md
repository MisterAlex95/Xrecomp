<p align="center"><img src="docs/images/xrecomp-icon.svg" width="128" alt="XRecomp icon"></p>

<h1 align="center">XRecomp</h1>

<p align="center"><b>Your console games, rebuilt as native apps.</b><br>
No emulator. No JIT. The game's machine code becomes C, then a real executable for your phone or computer.</p>

<p align="center"><a href="https://github.com/MisterAlex95/Xrecomp/actions/workflows/tests.yml"><img src="https://github.com/MisterAlex95/Xrecomp/actions/workflows/tests.yml/badge.svg" alt="Tests"></a> <a href="https://github.com/MisterAlex95/Xrecomp/releases/latest"><img src="https://img.shields.io/github/v/release/MisterAlex95/Xrecomp?label=release" alt="Latest release"></a> <img src="https://img.shields.io/badge/licence-MIT-blue" alt="MIT licence"> <img src="https://img.shields.io/badge/consoles-Xbox%20%C2%B7%20Xbox%20360%20%C2%B7%20GameCube%20%C2%B7%20N64%20%C2%B7%20PS1%20%C2%B7%20GBA-green" alt="Consoles"></p>

<p align="center">
<a href="#-try-it-in-five-minutes">Try it</a> ·
<a href="#-whats-running-today">What runs</a> ·
<a href="#-how-it-works">How it works</a> ·
<a href="#-jump-in">Contribute</a> ·
<a href="docs/INDEX.md">Docs</a>
</p>

---

**Star Wars: Knights of the Old Republic, in game on an Android handheld.** Crash Bandicoot at 4× resolution. Fable
booting into Oakvale with music. Not through an emulator interpreting instructions one by one, but as programs **compiled ahead
of time** from the original game code, running against a runtime that stands in for the console's hardware and OS.

And you don't need a PC for it: point the Android app at a game you dumped, press **Prepare**, wait 20–30 minutes
once, press **Play**. The whole recompiler (Python, capstone, LLVM) runs on the phone.

<p align="center"><a href="docs/images/xrecomp-teaser.mp4"><img src="docs/images/xrecomp-teaser.gif" width="800" alt="XRecomp teaser: machine code becomes C becomes a native app; Crash Bandicoot, KotOR, Ocarina of Time, Pokémon Pinball, the library and dual screen on a handheld; six consoles in one app"></a><br><sub>24 s teaser · <a href="docs/images/xrecomp-teaser.mp4">watch the 1080p video with sound (MP4)</a></sub></p>

<table>
  <tr>
    <td width="50%" align="center"><img src="docs/images/screens/xbox-kotor.jpg" alt="Star Wars: Knights of the Old Republic, in game on the Endar Spire"><br><sub><b>Star Wars: KotOR</b> · Original Xbox · in game</sub></td>
    <td width="50%" align="center"><img src="docs/images/screens/ps1-crash-bandicoot.jpg" alt="Crash Bandicoot on N. Sanity Beach, upscaled"><br><sub><b>Crash Bandicoot</b> · PS1 · 4× internal resolution</sub></td>
  </tr>
  <tr>
    <td width="50%" align="center"><img src="docs/images/screens/n64-ocarina-of-time.jpg" alt="The Legend of Zelda: Ocarina of Time, Link meets Saria in the Kokiri Forest"><br><sub><b>Ocarina of Time</b> · N64 · Vulkan RDP, upscaled</sub></td>
    <td width="50%" align="center"><img src="docs/images/screens/gba-pokemon-pinball.png" alt="Pokémon Pinball: Ruby &amp; Sapphire, Ruby table"><br><sub><b>Pokémon Pinball: Ruby &amp; Sapphire</b> · GBA · 60 fps</sub></td>
  </tr>
  <tr>
    <td width="50%" align="center"><img src="docs/images/screens/android-library.jpg" alt="The XRecomp library on Android: Xbox, PS1 and GBA games side by side"><br><sub><b>The launcher</b> · every console in one library</sub></td>
    <td width="50%" align="center"><img src="docs/images/screens/android-companion.png" alt="The companion panel on the AYN Thor's second screen: fps, battery, screenshot, quick menu"><br><sub><b>Dual screen</b> · companion panel on the Thor's second screen</sub></td>
  </tr>
</table>

<p align="center"><sub>All captured on an AYN Thor (Snapdragon 8 Gen 2) from games dumped from original discs and cartridges.</sub></p>

## ✨ Why it's interesting

- 🔁 **Static recompilation, six CPUs.** x86 (Xbox), 64-bit PowerPC Xenon with VMX128 (Xbox 360), PowerPC Gekko
  (GameCube), MIPS R4300i (N64), MIPS R3000A (PS1) and ARM7TDMI (GBA) all lift to portable C. When the static pass
  misses code, an interpreter takes over and records the address so the next Prepare compiles it too.
- 🧩 **No per-game code.** Every title goes through the same pipeline and runtime: no game-specific code ships, and a
  CI guard keeps it that way. A game's extras (a widescreen patch, faster menus) are **mods** you install and turn
  on or off per game ([mods](docs/technical/mods.md)).
- 📱 **Prepare on the device.** Analysis, lifting and compilation happen inside the app. No toolchain to install, no
  desktop step.
- 🎮 **A real launcher, not a demo.** Library with cover art, gamepad-first UI, dual-screen support, per-game
  options, save states with thumbnails, quick save / load on the pad, *resume where I left off* (or start from the
  boot), fast-forward, rewind, cheats, a first-start guide and Help.
- 🖼️ **Better than the original.** PS1 and N64 at 2×, 4× or 8× internal resolution, frame generation (LSFG) on every
  console, custom Vulkan drivers (Mesa Turnip) downloaded from the app.
- 📦 **One game, one app.** Turn a prepared game into its own standalone Android or macOS app.
- 🧪 **Tested like a compiler.** Every test runs on every push, a conformance suite that checks lifted C
  against a real x86 CPU, and the community test ROMs of each console (n64-systemtest, jsmolka/gba-tests, …).

## 🚀 Try it in five minutes

> **Bring your own games.** XRecomp ships no game, no BIOS and no cover art. Use games you dumped from your own
> discs and cartridges. Nothing you prepare leaves your machine.

**Android** (arm64, Android 11+)

1. Install `xrecomp-v<version>.apk` from the [latest release](https://github.com/MisterAlex95/Xrecomp/releases/latest)
   (or the rolling [`xrecomp-latest`](https://github.com/MisterAlex95/Xrecomp/releases/tag/xrecomp-latest)).
2. Add a game: an Xbox ISO or folder, a `.gba`, a PS1 `.cue` / `.bin` / `.iso`, a `.z64` / `.n64` / `.v64`, a GameCube
   `.iso` / `.gcm` / `.ciso` / `.rvz` / `.gcz` / `.wia` or `.dol`, an Xbox 360 `.xex` or disc image.
3. **Prepare**, then **Play**. N64 on Adreno: pick a Turnip driver in Settings › Graphics
   ([details](docs/android/app-shell.md#vulkan-drivers)).

**On a computer**: the releases carry the Android app only since 0.19.12. The macOS, Linux and (experimental) Windows
code stays in the repository, built from a checkout: [Mac app](docs/macos/launcher.md#install),
[command line](docs/desktop/cli.md#install), [Windows](docs/desktop/windows.md). The desktop downloads of 0.19.11 and
earlier stay on their release pages.

## 🎮 What's running today

| Console | CPU | Status | Highlights |
|---|---|---|---|
| **Nintendo 64** | MIPS R4300i | 🧪 Playable | *The Legend of Zelda: Ocarina of Time* (PAL) at full speed on an AYN Thor. LLE RSP, RDP on Vulkan (paraLLEl-RDP) with upscaling, software fallback, emulated PIF, no symbols needed |
| **PlayStation** | MIPS R3000A | 🧪 Playable | *Crash Bandicoot*. No BIOS image needed (HLE BIOS in C, OpenBIOS optional), overlays recompiled, save states, upscaling |
| **Game Boy Advance** | ARM7TDMI | 🧪 Playable | *Pokémon Pinball: Ruby & Sapphire*. ARM + Thumb, all save types, save states |
| **GameCube** | PowerPC Gekko | 🌱 First version (0.13) | Disc images and homebrew DOLs, Prepare on the device, GX on GLES 3.0 with upscaling and a shader cache, DSP sound, memory cards, save states, rewind, cheats. Android app, macOS app and `xrecomp`. Tested with homebrew so far: expect commercial games to fail or glitch |
| **Original Xbox** | x86 (Pentium III) | ⚙️ Some games playable | *Star Wars: KotOR* and *Sonic Heroes* in game, *Fable: The Lost Chapters* in Oakvale with music and pad, others booting. No per-game code: every title on the same generic runtime. D3D8 / NV2A → OpenGL (ES) or D3D11, save states, rewind, cheats, mods |
| **Xbox 360** | PowerPC Xenon + VMX128 | 🌱 Early | In the Android app (Prepare on the device) and on Linux (`x360_play`): Xenos → GLES 3.0, XMA sound, save states. The first retail games start, none is playable yet: expect them to fail |

| Host | Play | Prepare | Front end |
|---|---|---|---|
| **Android** arm64, GLES 3.0 | ✅ | ✅ on the device | XRecomp app (AYN Thor first): launcher, gamepad UI, dual screen and single screen (16:9, 4:3, 1:1) |
| **macOS** | ✅ | ✅ | XRecomp.app or the command line, built from source |
| **Linux** x86-64 / arm64 | ✅ | ✅ | command line, from source |
| **Windows** x86-64 | ⚠️ experimental, Xbox only | ⚠️ experimental | command line (`xrecomp.cmd`), from source |

Coming next, as spikes for now (a homebrew hello world recompiled and checked headless on Linux, nothing in the
app): Nintendo DS, PSP, PlayStation 2, Dreamcast, Nintendo 3DS and Windows PC games. Order and scope:
[Other consoles](consoles/README.md).

> **Status: experimental, moving fast.** Expect crashes and the odd re-Prepare after an update. The app's « Check my
> library » grades every game you own (prepared, boots, in game) in a report with no game data
> ([compat runner](docs/technical/compat-runner.md)); what changed is in the [release notes](docs/releases/README.md).

## 📟 Will it run on my device?

**Estimates, 2026-12-24**, not promises: only the AYN Thor has been tested. Every device needs Android 11 or later,
a 64-bit ARM chip and OpenGL ES 3.0. RAM is the device's total; **Prepare**, done once per game, needs 2 GB of free
storage and can need more memory than the game. The details, every handheld and the sources:
[docs/android/devices.md](docs/android/devices.md).

| Console | RAM to play: min / recommended | RAM to Prepare: min / recommended | Minimum chip | Recommended chip |
|---|---|---|---|---|
| **Xbox** | 4 / 8 GB | 4 / 8 GB | Snapdragon 865 | Snapdragon 8 Gen 2 |
| **Xbox 360** (no retail game playable yet) | 6 / 12 GB | 6 / 12 GB | Snapdragon 8 Gen 2 | Snapdragon 8 Elite |
| **GameCube** | 3 / 6 GB | 4 / 6 GB | Snapdragon 865 | Snapdragon 8 Gen 2 |
| **Nintendo 64** | 3 / 4 GB | 3 / 4 GB | Cortex-A76 at 2.4 GHz, Vulkan 1.1 | Snapdragon 865 with a Turnip driver |
| **PlayStation** | 2 / 3 GB | 3 / 4 GB | four Cortex-A55 | Cortex-A75 class |
| **Game Boy Advance** | 2 / 3 GB | 2 / 3 GB | four Cortex-A55 | any newer chip |

| Android handhelds | Xbox | Xbox 360 | GameCube | N64 | PS1, GBA |
|---|---|---|---|---|---|
| **AYN Thor** (Snapdragon 8 Gen 2) | **tested** | borderline | borderline | **tested** | **tested** |
| AYN Odin 3, KONKR Pocket FIT 8 Elite | should work | borderline | should work | borderline | should work |
| Retroid Pocket 6, Pocket Nova, AYANEO Pocket DS / ACE / S2 | should work | borderline | borderline | should work | should work |
| Snapdragon 865: Thor Lite, Retroid Pocket 5, MANGMI Pocket Max / AIR X Pro | borderline | unlikely | borderline | should work | should work |
| Anbernic RG 477M / 477V / 557 (Mali GPU, none tested) | borderline | unlikely | borderline | borderline | should work |
| Retroid Pocket Classic, Anbernic RG 476H / RG Cube / RG 47G1, GameMT EX8 | unlikely | unlikely | unlikely | borderline | should work |
| MANGMI AIR X, Retroid Pocket Duo Lite, Anbernic RG Rotate / RG VITA | unlikely | unlikely | unlikely | unlikely | should work |
| MagicX Zero 40 (Android 10, 2 GB) | cannot | cannot | cannot | cannot | cannot |

« Tested » means the hardware played at least one game of that console, not that every game runs.

## 🔧 How it works

```
 your disc ─► executable ─► parse ─► disassemble ─► find functions ─► calling conventions ─► lift to C
                                        (tools/, Python + capstone)                              │
                                                                                                 ▼
      native game ◄── link ◄── compile (clang / gcc / MSVC) ◄──────── C project (+ your mods' patches)
          │
          └─ runs on the runtime (src/): kernel · GPU → OpenGL (ES) / Vulkan / D3D11 · audio · input
                                      └─ on a console-agnostic host layer (src/host)
```

- **Pipeline** (`tools/`, `consoles/*/tools/`): Python. `tools.prepare` runs it end to end
  ([tools/README.md](tools/README.md)).
- **Runtime** (`src/`, `consoles/*/runtime/`): static C libraries that replace the console's kernel, GPU, audio and
  input, on one host layer for Android, POSIX and Windows ([src/README.md](src/README.md)).
- **Mods** (`tools/mods/`): a player's own patches and display hints for one game, applied to a copy of the
  executable before Prepare and turned on or off per game ([mods.md](docs/technical/mods.md)). The toolkit itself
  carries no title, engine or game-specific code ([profiles.md](docs/technical/profiles.md)).

Want the deep end? [Register model](docs/technical/register-model.md) ·
[Indirect calls](docs/technical/indirect-calls.md) · [GPU back end](docs/technical/gpu-backend.md) ·
[Pushbuffer executor](docs/technical/pushbuffer-executor.md) · [Kernel replacement](docs/technical/kernel-replacement.md) ·
[Other consoles](consoles/README.md)

## 🙌 Jump in

There's room for you whether you like compilers, GPUs, Android or just testing games you own.

| If you like… | Good places to start |
|---|---|
| **Trying games** | Run a game you own, report how far it gets in a [game report](https://github.com/MisterAlex95/Xrecomp/issues/new?template=game-report.yml) (device, version from About, log). [Candidate games](docs/technical/candidate-games.md) lists likely next targets |
| **Compilers & reverse engineering** | The lifters in `tools/` and `consoles/*/tools/`, indirect calls, function discovery. Start with [GETTING_STARTED.md](docs/GETTING_STARTED.md) |
| **Graphics** | NV2A / D3D8 on GLES, N64 upscaling, PS1 GPU. [GPU back end](docs/technical/gpu-backend.md) |
| **Android / macOS apps** | Editable touch layouts, launcher polish. [App shell](docs/android/app-shell.md), [Mac launcher](docs/macos/launcher.md) |
| **Emulation accuracy** | Kernel and APU behaviour, Xbox 360 HLE and Xenos, test ROM coverage |
| **Windows** | Bring the Windows host up to par with Linux and macOS (console games, Xbox save states) |

Build and test locally:

```bash
cmake -S . -B build && cmake --build build                      # runtime libraries
python3 -m pytest tools/ consoles/                               # pipeline tests, no game files needed
docker build -f tools/docker/linux.Dockerfile --target test .    # exactly what CI runs
```

Then read [CONTRIBUTING.md](CONTRIBUTING.md) (« This fork » first) and open an
[issue](https://github.com/MisterAlex95/Xrecomp/issues) or a pull request. More on tests (conformance suite, arm64
qemu, Android build): [docs/upstream/README.md](docs/upstream/README.md#running-the-tests),
[docs/android/README.md](docs/android/README.md).

<details>
<summary><b>Repository map</b></summary>

| Path | What |
|---|---|
| `tools/` | Xbox pipeline: `xbe_parser`, `disasm`, `func_id`, `abi_analysis`, `recomp`, `prepare`, `compat`, … |
| `src/`, `include/` | Runtime: kernel, d3d, nv2a, apu, audio, input, usb, video, platform, host |
| `consoles/` | GBA, PS1, N64, GameCube, Xbox 360: runtime, recompiler pipeline and tests for each; DS, PSP, PS2, Dreamcast, 3DS: spikes (Linux, headless) |
| `tools/mods/` | The mod format, the per-game store and the patches applied before Prepare |
| `profiles/` | The optional-layer mechanism; no title layer ships (`tools/ci/layer_guard.py`) |
| `templates/new-game/` | The game project Prepare (or you) fills with generated C |
| `android/` | Android app (launcher, embedded Prepare) |
| `macos/` | macOS launcher (SwiftUI) |
| `tests/` | C tests, one CMake project each (exit 77 = skipped) |
| `docs/` | Everything else, with a by-symptom table: [docs/INDEX.md](docs/INDEX.md) |

</details>

## 💛 Standing on shoulders

XRecomp started as a fork of [**sp00nznet/xboxrecomp**](https://github.com/sp00nznet/xboxrecomp): the Xbox runtime
and recompilation pipeline are the work of sp00nz and its contributors ([CONTRIBUTORS.md](CONTRIBUTORS.md)). This
fork follows upstream (`tools/sync_upstream.sh`) and adds the Android host, the launchers, Prepare, the other consoles,
mods and the generic runtime work that lets titles run without per-game code. Please report problems with XRecomp here, not upstream. Upstream's own README, FAQ and
community ports: [docs/upstream/README.md](docs/upstream/README.md).

The APU and NV2A code derives from [xemu](https://xemu.app); the N64 RDP uses paraLLEl-RDP; the apps bundle SDL2,
CPython, capstone and LLVM; Xbox 360 XMA audio is decoded by FFmpeg's libavcodec (LGPL). `XBA-nn` references in commits are tickets of the maintainers' tracker; the reasoning is
always in the commit message and linked doc.

## ⚖️ Legal and licence

XRecomp is not affiliated with or endorsed by Microsoft, Nintendo, Sony, Sega or any game publisher; all trademarks belong
to their owners. Use it only with games you own. Issues or pull requests containing game code, executables, disc or
ROM images, BIOS dumps, game data or C generated from a game are deleted.

MIT ([LICENSE](LICENSE)). Third-party parts are listed in [NOTICE](NOTICE) and [LICENSES/](LICENSES/) (the
xemu-derived APU and NV2A code is LGPL-2.1+); the apps show them under About › Licences. Security issues:
[SECURITY.md](SECURITY.md).
