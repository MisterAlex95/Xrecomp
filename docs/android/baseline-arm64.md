# Linux arm64 baseline

XBA-14, 2026-11-09, upstream v0.17.0 + our `main` at the time of writing. A later Android failure is compared to this.

## How it was made

There is no arm64 Linux host yet. The arm64 side is **cross-compiled** (Debian trixie multiarch, gcc 14
`aarch64-linux-gnu`) and **run under qemu-user** (`qemu-aarch64`, no binfmt on the host):

```bash
docker build -f tools/docker/linux-arm64.Dockerfile --target test .   # toolchain: cmake/toolchains/linux-aarch64-cross.cmake
docker build -f tools/docker/linux.Dockerfile --target test .         # the x86-64 side (CI)
```

qemu-user is not a real arm64 host. It runs the code on a real arm64 instruction set, but it manages the guest's
address space and signal frames itself. A pass is good evidence. A failure is a lead to confirm on hardware.

## Summary

| | x86-64 (native) | arm64 (cross + qemu-user) |
|---|---|---|
| Toolkit build | ok | ok, ELF aarch64 |
| Compiler warnings (toolkit, unique) | 94 | 94, the same list (no new warning) |
| C test projects | 80, 11 Windows-only | 80, 11 Windows-only |
| Tests | 99 pass, 1 skip, 0 fail (80 projects, 2026-11-09) | 98 pass, 3 skip, **1 fail** (82 projects, after XBA-21); 0 fail since XBA-189 |
| `pytest tools/` | 981 pass, 8 skip | n/a (host independent) |

The Python side is host independent, with one exception: `tools/recomp/test_reserved_idents` compiles lifted
identifiers against the target's C headers, so the arm64 job also runs it with `aarch64-linux-gnu-gcc` (XBA-138).

## The arm64 failures

By hand since 0.19.12: CI keeps 12 of the projects only (`arm64-checks`, target `android-checks` of the same
Dockerfile, no failure allowed). The list is in
[`tools/ci/arm64-expected.txt`](../../tools/ci/arm64-expected.txt) (XBA-53): the run is red on any other failure, and on
a listed test that no longer fails. Change the file and this table together. How it is checked: [toolchain.md « CI gating »](toolchain.md#ci-gating).

| Project | What fails | Reading | Next |
|---|---|---|---|
| (none) | | | |

**Fixed, the emulator's (XBA-366):** `x360_fault_chain` wanted the exact address of a fault on an unaligned word and
got it rounded down (3F800000 for 3F800002). With a CPU model that has LSE2 (`-cpu max`, the default) and a process in
parallel mode, qemu-user 10.0 reports an unaligned load's fault at an aligned address; a small program without our code
shows it, and `-cpu neoverse-n1` does not do it. The test now asks the host for the address of the same access and
wants the runtime to report that one, and adds an aligned word, exact on every host. A real arm64 kernel is expected
to give the exact address; not checked on a device.

**Fixed, too slow (XBA-330):** `nv2a-gl-coverage(-es)` and `xenos_draw` passed ctest's limit. Nearly all their time is
Mesa's LLVM compiling shaders, itself emulated. `xenos_draw` passed on its second run in the job only because the first
one had filled Mesa's shader cache. Each is now several tests (same cases, same random states), and the job sets
`GALLIVM_PERF=nopt`, which leaves out LLVM's optimisation passes: the x86-64 job keeps them.

**Fixed, ours (XBA-189):** `mmio_decode_a64` and `recomp_selftest` (`mmio_simd`) failed on trapped `ldr s/d/q` (got
0x2F2F2F2F, want 0x3FC00000): the decoder wrote the loaded value to the frame's `fpsimd_context` only. Once a thread has
run SVE code the frame also carries an `sve_context` with Z0..Z31, and qemu-user (`-cpu max`, its default) always
writes one and restores the whole of Zn from it, so the write was lost. A real kernel restores bits 127:0 of Zn from
`fpsimd_context` (Documentation/arch/arm64/sve.rst, « Signal return ») but the bits above from `sve_context`, so on
an SVE CPU (the Thor) Zn kept stale upper bits. `mmio_decode_a64.h` now writes Zn as well (value in 127:0, zero above,
following an `extra_context` for a long vector length). Both pass under `-cpu max` (VL 16, 64 and 256 bytes) and
`-cpu max,sve=off`.

**Fixed, not qemu after all (XBA-21):** `kernel_memory_bridge_posix` (2) and `memory_regressions` (4 of 5) crashed
because the contiguous window at base + 2 GB was mapped at a fixed address outside the reserved span, and Linux had
already put something there (top-down placement). The layout now holds the whole 4 GB guest window and carves every
view out of it: `RECOMP_GUEST_WINDOW`, on by default on Android (and on every 64-bit POSIX host since XBA-103). The arm64 image sets it, because an app process
crowded with libraries is in the same situation as qemu-user.

**Fixed, ours too (XBA-55):** `memory_layout_posix`, `recomp_selftest_no_simd` (its reinit check) and
`memory_regressions_ext_vma` crashed about 1 run in 10 after `xbox_MemoryLayoutShutdown`, and were listed `flaky`.
Shutdown unmapped each window inside the span, then the span: a 64 MB malloc heap that qemu created for the exiting
NV2A ack thread landed in one of those holes and was unmapped with the span (seen with `strace -f` on qemu itself).
Any thread of an app process can map in that window. The span now never has a hole: windows replace their slice of
the reservation in one `mmap`, shutdown unmaps the span in one call. 0 crashes in 200 runs of each under qemu (were
12/200 and 35/200 for the last two).

## Skips that are expected

- `mmio_decode_a64` on x86-64: arm64-only.
- `mmx_helpers`, `mmx_integer` on arm64: they compare the scalar fallback with the x86-64 intrinsics, so there is
  nothing to compare on arm64. They exit 77. `mmx_helpers` and `xmm_helpers` did not declare `SKIP_RETURN_CODE 77`
  and showed up as failures: fixed in this fork. The scalar fallback that arm64 uses is still checked, against the
  intrinsics, on x86-64. `xmm_helpers` runs on arm64 since XBA-238: it holds the NEON forms of the XMM helpers to the
  scalar reference.

## Per project

Windows-only projects are left out: apu_vp, fb_present, idex_channel, input_xinput_imports, kernel_dispatch,
kernel_irql_abi, kernel_physical_address, kernel_regressions, mmio_decode, nv2a_pvideo, xaudio2.
"build only" means the project registers no test (`d3d8_smoke`).

| Project | x86-64 (native) | arm64 (cross, qemu-user) |
|---|---|---|
| adpcm_decode | 1 pass | 1 pass |
| apu_dsp_ack | 1 pass | 1 pass |
| apu_irq | 1 pass | 1 pass |
| apu_lifecycle | 1 pass | 1 pass |
| apu_mixdown | 2 pass | 2 pass |
| apu_monitor | 3 pass | 3 pass |
| apu_phys | 1 pass | 1 pass |
| apu_wav | 8 pass | 8 pass |
| cmake_d3d8_consumer | build only | build only |
| d3d8_smoke | build only | build only |
| dpc_order | 1 pass | 1 pass |
| fist | 1 pass | 1 pass |
| flip_hold | 1 pass | 1 pass |
| fp_precision | 1 pass | 1 pass |
| guest_cpu | 1 pass | 1 pass |
| host_cpus | n/a (added later) | 1 pass |
| input_keyboard | 1 pass | 1 pass |
| input_keyboard_map | 1 pass | 1 pass |
| input_keyboard_sdl | 1 pass | 1 pass |
| input_map | 2 pass | 2 pass |
| input_sdl_hotplug | 1 pass | 1 pass |
| irq_progress | 1 pass | 1 pass |
| irq_safe_points | 1 pass | 1 pass |
| kernel_audio_setting | 1 pass | 1 pass |
| kernel_bare_cdrom0 | 1 pass | 1 pass |
| kernel_bridge | 1 pass | 1 pass |
| kernel_directory | 1 pass | 1 pass |
| kernel_directory_posix | 1 pass | 1 pass |
| kernel_dvd_scsi | 1 pass | 1 pass |
| kernel_eeprom_settings | 1 pass | 1 pass |
| kernel_events | 2 pass | 2 pass |
| kernel_fatx_overwrite | 1 pass | 1 pass |
| kernel_fd_limit | 1 pass | 1 pass |
| kernel_file_delete_log | 1 pass | 1 pass |
| kernel_file_relative | 1 pass | 1 pass |
| kernel_file_status | 1 pass | 1 pass |
| kernel_guest_cpu | 1 pass | 1 pass |
| kernel_io_apc | 1 pass | 1 pass |
| kernel_memory_bridge_posix | 2 pass | 2 pass |
| kernel_memory_posix | 1 pass | 1 pass |
| kernel_missing_report | 1 pass | 1 pass |
| kernel_object_paths | 1 pass | 1 pass |
| kernel_open_directory | 1 pass | 1 pass |
| kernel_path | 1 pass | 1 pass |
| kernel_wait_log | 2 pass | 2 pass |
| memory_layout_posix | 1 pass | 1 pass |
| memory_regressions | 5 pass | 5 pass |
| mmio_decode_a64 | 1 skip | **1 FAIL** |
| mmx_helpers | 1 pass | 1 skip |
| mmx_integer | 1 pass | 1 skip |
| mmx_pmaddwd | 1 pass | 1 pass |
| mmx_rounding | 1 pass | 1 pass |
| nv2a_combiner | 1 pass | 1 pass |
| nv2a_ffp_backend | 3 pass | 3 pass |
| nv2a_pb_constants | 1 pass | 1 pass |
| nv2a_pb_walk | 1 pass | 1 pass |
| nv2a_raster_batch | 1 pass | 1 pass |
| nv2a_tex_filter | 12 pass | 12 pass |
| nv2a_vsh | 2 pass | 2 pass |
| recomp_cfg | n/a (added later) | 1 pass |
| recomp_diff | 1 pass | 1 pass |
| stack_ops | 1 pass | 1 pass |
| usb_ohci_posix | 1 pass | 1 pass |
| vblank_ack | 1 pass | 1 pass |
| win32_compat_posix | 1 pass | 1 pass |
| win32_handles_posix | 1 pass | 1 pass |
| win32_thread_posix | 1 pass | 1 pass |
| win32_waitable_timer_posix | 1 pass | 1 pass |
| wma_decoder | 1 pass | 1 pass |
| x87_trig | 2 pass | 2 pass |
| xmm_helpers | 1 pass | 1 pass |
