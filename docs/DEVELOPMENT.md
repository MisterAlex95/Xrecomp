# Development

> Part of the [Documentation Index](INDEX.md). For players: the [README](../README.md).

How XRecomp works, where things are, how to build and test it.

## How it works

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
  ([tools/README.md](../tools/README.md)). The Android app carries it whole: CPython, capstone, clang and lld
  ([android/prepare.md](android/prepare.md)).
- **Runtime** (`src/`, `consoles/*/runtime/`): static C libraries that replace the console's kernel, GPU, audio and
  input, on one host layer for Android, POSIX and Windows ([src/README.md](../src/README.md)).
- **When the static pass misses code**, an interpreter takes over and records the address, so that the next Prepare
  compiles it too ([technical/interpreter.md](technical/interpreter.md)).
- **No per-game code.** Every title goes through the same pipeline and runtime; a CI guard
  (`tools/ci/layer_guard.py`) keeps it that way ([technical/profiles.md](technical/profiles.md)). A player's own
  patches for one game are **mods**, applied to a copy of the executable before Prepare
  ([technical/mods.md](technical/mods.md)).

The deep end: [register model](technical/register-model.md) · [indirect calls](technical/indirect-calls.md) ·
[GPU back end](technical/gpu-backend.md) · [pushbuffer executor](technical/pushbuffer-executor.md) ·
[kernel replacement](technical/kernel-replacement.md) · [save states](technical/xbox-save-states.md) ·
[other consoles](../consoles/README.md). What each console has, feature by feature, from the code:
[feature matrix](runtime/feature-matrix.md).

## Repository map

| Path | What |
|---|---|
| `tools/` | Xbox pipeline: `xbe_parser`, `disasm`, `func_id`, `abi_analysis`, `recomp`, `prepare`, `compat`, … |
| `src/`, `include/` | Runtime: kernel, d3d, nv2a, apu, audio, input, usb, video, platform, host |
| `consoles/` | The other consoles: runtime, pipeline and tests for each, at various stages ([README](../consoles/README.md)) |
| `tools/mods/` | The mod format, the per-game store and the patches applied before Prepare |
| `tools/demo_title/` | [Our own small Xbox program](../tools/demo_title/README.md), to try the app without a game |
| `profiles/` | The optional-layer mechanism; no title layer ships |
| `templates/new-game/` | The game project Prepare (or you) fills with generated C |
| `android/` | Android app (launcher, embedded Prepare) |
| `macos/` | macOS launcher (SwiftUI) |
| `tests/` | C tests, one CMake project each (exit 77 = skipped) |
| `docs/` | Everything else, with a by-symptom table: [INDEX.md](INDEX.md) |

## Build and test

No game file is needed for any of this. The Python side needs `pip install capstone pytest pefile numpy`.

```bash
cmake -S . -B build && cmake --build build                      # runtime libraries
python3 -m pytest tools/ consoles/                               # pipeline tests
docker build -f tools/docker/linux.Dockerfile --target test .    # what CI runs on Linux
```

- The tests one by one, the conformance suite: [upstream/README.md](upstream/README.md#running-the-tests),
  [technical/conformance-testing.md](technical/conformance-testing.md).
- The Android app, its toolchain and its unit tests: [android/README.md](android/README.md),
  [android/toolchain.md](android/toolchain.md). Its screens: [android/app-shell.md](android/app-shell.md).
- A title from its executable to a running game, step by step: [GETTING_STARTED.md](GETTING_STARTED.md).

## On a computer

From 0.19.12 on, the releases carry the Android app only. The desktop code stays in the repository, built from a checkout;
the downloads of 0.19.11 and older stay on their release pages.

| Host | State | Guide |
|---|---|---|
| macOS | app and command line | [macos/launcher.md](macos/launcher.md#install) |
| Linux x86-64 / arm64 | command line | [desktop/cli.md](desktop/cli.md#install) |
| Windows x86-64 | experimental, original Xbox only | [desktop/windows.md](desktop/windows.md) |

## Contribute

Read [CONTRIBUTING.md](../CONTRIBUTING.md) (« This fork » first), then open an
[issue](https://github.com/MisterAlex95/Xrecomp/issues) or a pull request. Never attach game code, game data or C
generated from a game.

| If you like… | Good places to start |
|---|---|
| **Trying games** | A game you own, how far it gets, in a [game report](https://github.com/MisterAlex95/Xrecomp/issues/new?template=game-report.yml) (device, version from About, log) |
| **Compilers, reverse engineering** | The lifters, indirect calls, function discovery: [GETTING_STARTED.md](GETTING_STARTED.md) |
| **Graphics** | NV2A / D3D8 on OpenGL ES and Vulkan: [GPU back end](technical/gpu-backend.md) |
| **Android** | The launcher and the touch controls: [app shell](android/app-shell.md) |
| **Accuracy** | Kernel and APU behaviour: [gap analysis](technical/gap-analysis.md) |

`XBA-nn` in commits and documents are tickets of the maintainers' tracker; the reasoning is always in the commit message
and the linked document.
