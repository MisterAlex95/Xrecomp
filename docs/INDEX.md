# Documentation Index

Every document in the toolkit, in one place.
[Development](DEVELOPMENT.md) says where to start; this
page lists everything, and then the same pages again by the problem in front of
you — because a title under bring-up rarely announces which subsystem it is
stuck in.

## Start Here

- [Development](DEVELOPMENT.md) — How XRecomp works, the repository map, how to build and test, where to help
- [Demo title](../tools/demo_title/README.md) — Our own small Xbox program, to try the app without a game
- [Getting Started](GETTING_STARTED.md) — End-to-end walkthrough from XBE to a running title
- [Decompilation Guide](DECOMP.md) — Using the toolkit as a function splitter instead: one byte-exact `.s` per function, with signatures and the call graph
- [Runtime Implementation Guide](runtime/README.md) — The four pillars every title needs: memory layout, kernel, graphics, input
- [macOS Launcher](macos/launcher.md) — The XRecomp Mac app: library, prepare, play, settings; its prepare interface and Mac checklist
- [Desktop command line](desktop/cli.md) — `xrecomp prepare / play / list / settings`: the Linux (and any desktop) front end, its storage and states
- [Windows (experimental)](desktop/windows.md) — the Windows x86-64 zip: `xrecomp.cmd`, MSVC-built runtime, Xbox games only; what CI checks; the MinGW check from Linux
- [Environment Variables](runtime/environment-variables.md) — Every `RECOMP_*` switch: default, effect, and the source file that reads it
- [Feature matrix](runtime/feature-matrix.md) — Which feature each console has (states, rewind, cheats, upscaling, frame generation...) on each host, from the code (XBA-274)
- [XMV movies](runtime/xmv.md) — The runtime's portable XMV decoder (WMV2 + Xbox ADPCM) and the hook a title layer binds in place of the XDK's movie player
- [Xbox 360 GPU thread](runtime/x360-gpu-thread.md) — The GPU's post / run halves (WP-22 stage 1), every place the command processor meets guest-visible state, and the design of a GPU thread (stages 2-4) with its determinism trade-off
- [Contributing](../CONTRIBUTING.md) — Setup, where to focus, code style, how to submit
- [Upstream README](upstream/README.md) — xboxrecomp's own README: background, library table, FAQ, community ports, test notes
- [Releases](releases/README.md) — XRecomp releases: notes per version, how a release is made
- [Changelog](../CHANGELOG.md) — Upstream xboxrecomp releases, v0.1.0 to today (not XRecomp's)
- [Other consoles](../consoles/README.md) — GBA, PS1, N64 and GameCube (in the app), DS / PSP / PS2 / Dreamcast / 3DS / Xbox 360 (spikes): layout, cores, pipelines

## Pipeline Guides

One per stage, in the order you run them.

- [Step 1: Extracting and Parsing XBE Files](pipeline/01-xbe-parsing.md)
- [Step 2: Disassembly and Function Detection](pipeline/02-disassembly.md) — including the four ways the detector misses or merges functions
- [Step 3: Function Identification](pipeline/03-function-id.md)
- [Step 4: x86 to C Lifting](pipeline/04-lifting.md) — including jump tables the pattern match misses, and privileged registers
- [Step 5: Building the Runtime](pipeline/05-runtime.md) — manual overrides (replace, don't wrap), and `RECOMP_ABI_CHECK` wiring
- [Step 6: Iterative Debugging](pipeline/06-debugging.md) — including the ABI checker's standing reports, and guest registers in cdb

## Technical Deep Dives

### Recompiled code

- [The Register Model](technical/register-model.md) — Why global registers work and how the stack is simulated
- [Indirect Call Dispatch](technical/indirect-calls.md) — The RECOMP_ICALL problem and how to solve it
- [SEH and Exception Handling](technical/seh-handling.md) — Structured exception handling in recompiled code
- [Guest Stack Switching](technical/stack-switching.md) — Fibers and coroutines: one host stack per guest stack, and what a longjmp may not cross
- [The x86 Interpreter](technical/interpreter.md) — Code the analysis missed runs interpreted until it reaches lifted code; one Prepare round finds every miss (XBA-303)
- [Recovering a Split Function](technical/function-coalescence.md) — When the detector splits one function at an interior branch target: `--coalesce-functions`
- [MSVC RTTI Recovery](technical/rtti-recovery.md) — Class names, vtables and virtual methods from a title's RTTI, as seeds for disassembly
- [Conformance Testing](technical/conformance-testing.md) — Lifted C against the real CPU, the oracle that cannot be wrong

### Runtime

- [Memory Layout Reproduction](technical/memory-layout.md) — CreateFileMapping, mirror views, and address space tricks
- [Xbox Kernel Replacement](technical/kernel-replacement.md) — Mapping Xbox kernel ordinals to Win32, and the gotchas
- [Playing from the Disc Image](technical/disc-images.md) — D:\ served straight from an ISO, a split image or a CSO/ZSO/CCI: no extraction; prepare from the image; read speeds; device checks
- [Discs with Several XBEs](technical/multi-xbe.md) — A launcher image handing over to another XBE: one executable per image, the kernel execs the next
- [Saves](technical/saves.md) — The XDK save APIs on one host layout for every title: UDATA/TDATA per title in the save dir, no memory units, kept across prepares
- [Xbox Save States](technical/xbox-save-states.md) — Feasibility and design: safe-point freeze (park detector), in-session restore, resume entries; why process snapshots are out
- [Network: a Console with No Cable](technical/network.md) — The Ethernet controller model, what a title with Live or system link sees, and the device check list
- [APU DSP](technical/apu-dsp.md) — The GP/EP: what titles ask of them, handshakes, mixdown, native reverb; check list

### Graphics

- [D3D8 to D3D11 Translation](technical/d3d-translation.md) — Bridging Xbox's graphics API to modern DirectX
- [NV2A Shader Translation](technical/nv2a-shaders.md) — Register combiners and vertex microcode to HLSL
- [D3D8LTCG Device Context](technical/d3d8ltcg-device-context.md) — Device field map, PB ring management, stub calling conventions
- [Pushbuffer Executor](technical/pushbuffer-executor.md) — Executing a statically linked XDK D3D title's pushbuffer: DMA-engine walk, answering the title, fixed-function transform and lighting, anti-aliased surfaces, render back ends
- [GPU Back End](technical/gpu-backend.md) — The pushbuffer drawn with GL 3.3 / GLES 3.0: vertex programs and fixed function as shaders, render targets on the GPU, present, internal resolution, aspect modes, frame cap and pacing, the default on Android, device checks
- [Vulkan layer](technical/vulkan-layer.md) — `src/vk/`, what any console's Vulkan renderer stands on: device, memory, shaders and pipelines made in the background and kept on disk
- [Frame Generation](technical/framegen.md) — LSFG frame generation: Vulkan compute bridge, shader cache from the user's Lossless.dll (DXBC translation), pacing of generated and real frames, cap and present-mode rules, fallback, licences and legal rules

### Preparing and checking a title

- [Profiles in Layers](technical/profiles.md) — A title's switches and fixes in `profiles/`: XDK library, engine and title layers, picked from the XBE by `tools.prepare`; no per-title code outside `profiles/titles` (the CI guard)
- [Mods](technical/mods.md) — A player's own mods per title: mod.json, the store and load order, the mod-set hash in save states, patches before Prepare, the display hint
- [The Discovery File](technical/discovery.md) — What a run meets that the static analysis missed, recorded for the next prepare: the entry kinds, and who reads them
- [The Compat Runner](technical/compat-runner.md) — Prepare, boot headless with a pad script, and record the stage each title reaches; heal / recall; the library report

### Microsoft's own recompiler

- [Microsoft's Own Recompiler](technical/ms-fusion-recompiler.md) — White-room analysis of Ficl/Fission: pipeline, address map, HLE boundary
- [Ficl/Fission Codegen Teardown](technical/ms-fusion-codegen-teardown.md) — What both translators emit, and how it reframes the roadmap
- [Ficl/Fission Across Four Titles](technical/ms-fusion-corpus.md) — What the recompiler does, separated from what one title needed
- [Adopting the Crimson Skies Findings](technical/ms-fusion-adoption-plan.md) — Working plan and status
- [SVOD Extraction](technical/svod-extraction.md) — Getting the guest XBE out of a BC package, and the gate that catches a plausible-looking bad extraction

### Project

- [Lessons Learned](technical/lessons-learned.md) — What worked, what didn't, mistakes to avoid
- [Gap Analysis vs xemu](technical/gap-analysis.md) — What's implemented, what's missing, prioritized roadmap
- [Candidate Games](technical/candidate-games.md) — Choosing a target, tiered by difficulty
- [Burnout 3 Reunification](technical/burnout3-reunification.md) — Bringing the origin title back onto the extracted toolkit
- [Burnout 3 notes](technical/burnout3-notes.md) — Its former title profile's history: settings, addresses, runs
- [xemu GDB Debugging](technical/xemu-debugging.md) — xemu's GDB stub as a reference debugger for runtime state

## Android Port

- [Android Port](android/README.md) — What the fork adds: NDK build, GLES, the app shell, one pack per title
- [Devices](android/devices.md) — What each console needs (RAM, chip, GPU, disk) and Android handhelds, tested or estimated
- [Android Toolchain](android/toolchain.md) — The NDK build, the embedded Prepare toolchain, CI gating and the signed APK
- [Linux arm64 Baseline](android/baseline-arm64.md) — The toolkit on arm64 Linux first: what passes, what is expected to fail
- [Android App Shell](android/app-shell.md) — Launcher, library, Controls, settings, in-game menu, dual screen, library check; each feature's device check
- [Prepare on the Device](android/prepare.md) — The title pack, `pack.json`, the device log, resume after a kill, stale packs, self-healing, measurements
- [The Toolkit's Tests on a Device](android/device-tests.md) — The device test bundle and how to read its result

## Xbox Formats

- [XBE File Format](formats/xbe.md) — Xbox executable format reference
- [Xbox Kernel Exports](formats/kernel-exports.md) — Kernel functions, prototypes and Win32 equivalents
- [Xbox Disc Images](formats/disc-image.md) — Disc image formats and extracting game files

## Per-Module API Reference

- [Runtime Libraries](../src/README.md) — Architecture, build instructions, integration guide
- [xbox_kernel](../src/kernel/README.md) — Memory layout, file I/O, threading, sync, crypto, EEPROM, SMBus
- [xbox_d3d8](../src/d3d/README.md) — D3D8 interface, register combiners, vertex shaders, texture unswizzle
- [xbox_dsound](../src/audio/README.md) — DirectSound buffers, 3D audio, mixbins
- [xbox_apu](../src/apu/README.md) — MCPX APU voice processor, mixer, MMIO
- [xbox_nv2a](../src/nv2a/README.md) — NV2A GPU registers, push buffer, PGRAPH→D3D11
- [xbox_input](../src/input/README.md) — Gamepad state, vibration, button mapping

## Tools

- [Tools Reference](../tools/README.md) — Usage for every pipeline tool
- [Ghidra Naming](../tools/ghidra_naming/README.md) — Real names from Ghidra headless, and triage without the GUI
- [IDA Naming](../tools/ida_naming/README.md) — The same job through IDA
- [Debug Symbol Recovery](../tools/debug_symbols/README.md) — Which source file each function came from, from a debug build's assert strings
- [MSVC under Wine](../tools/conformance/msvc-wine/README.md) — The conformance suite's compiler on a non-Windows host

## By Symptom

Where to look when a title does something and says nothing about why.

| The title… | Look at |
|---|---|
| exits cleanly after two kernel calls | a thread start routine with no dispatch entry: `tools/seed_from_log`, [Functions the Detector Misses](pipeline/02-disassembly.md#functions-the-detector-misses) |
| logs `[ICALL] Failed to resolve VA` between two functions | [Reached only through a pointer](pipeline/02-disassembly.md#reached-only-through-a-pointer) |
| splits one function at an interior branch target | [Recovering a Split Function](technical/function-coalescence.md) |
| logs it for an address *inside* a function | [Back-to-back functions, merged](pipeline/02-disassembly.md#back-to-back-functions-merged), or a [jump table the lifter missed](pipeline/04-lifting.md#tables-the-pattern-match-misses) |
| starts no CRT thread at all | [A no-return call swallows the next function](pipeline/02-disassembly.md#a-no-return-call-swallows-the-next-function) |
| crashes on its first movie | [Library sections with no functions at all](pipeline/02-disassembly.md#library-sections-with-no-functions-at-all) |
| fails to build on `dr0`–`dr7` | [Privileged Registers](pipeline/04-lifting.md#privileged-registers) |
| ignores an override in `recomp_manual.c` | [Replace, Don't Wrap](pipeline/05-runtime.md#replace-dont-wrap), [Registers in recomp_manual.c](pipeline/05-runtime.md#registers-in-recomp_manualc) |
| duplicates `NtCurrentThread()` forever | [Pseudo-Handles Are Negative](technical/kernel-replacement.md#pseudo-handles-are-negative) |
| runs out of memory as the CRT heap grows | [The Heap Grows Only on 487](technical/kernel-replacement.md#the-heap-grows-only-on-487) |
| slows to 1 FPS some minutes into a level | [Counters Outlive 32 Bits](technical/kernel-replacement.md#counters-outlive-32-bits) |
| reports ABI violations in CRT helpers | [Reports RECOMP_ABI_CHECK Always Gives](pipeline/06-debugging.md#reports-recomp_abi_check-always-gives) |
