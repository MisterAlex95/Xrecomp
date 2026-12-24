# syntax=docker/dockerfile:1
# Linux arm64 baseline (XBA-14) without an arm64 host: cross-compiles the toolkit and every C test project for
# aarch64 (Debian multiarch) and runs the tests under qemu-aarch64 (user mode, no binfmt needed on the host).
#   docker build -f tools/docker/linux-arm64.Dockerfile --target test .
# qemu-user is not a real arm64 host: the trapped-MMIO tests (SIGSEGV on PROT_NONE pages, mmio_decode_a64) and the
# timing-sensitive ones can differ. A pass here is a good sign, a failure has to be confirmed on real hardware.
# The Python side does not depend on the host CPU: it is covered by linux.Dockerfile.
FROM debian:trixie-slim AS deps
RUN dpkg --add-architecture arm64 && apt-get update && apt-get install -y --no-install-recommends \
        ca-certificates cmake ninja-build pkg-config crossbuild-essential-arm64 qemu-user file ccache \
        libsdl2-dev:arm64 libgl1-mesa-dev:arm64 libepoxy-dev:arm64 libssl-dev:arm64 \
        libavcodec-dev:arm64 libavformat-dev:arm64 libavutil-dev:arm64 libswscale-dev:arm64 \
    && rm -rf /var/lib/apt/lists/*

# The CI's arm64 job (main only): what the Android app runs that only an arm64 CPU shows, 12 projects of the 'test' target
# below in a few minutes. A failed or a skipped test fails the build.
#   docker build -f tools/docker/linux-arm64.Dockerfile --target android-checks .
# In order: trapped MMIO (decoder, USB, network, audio), faults and SEH with the arm64 registers, NEON, LZ4 and SHA-256
# of the packs, one guest core and its memory ordering, stacks and save states, the guest memory layout.
FROM deps AS android-checks
SHELL ["/bin/bash", "-o", "pipefail", "-c"]
WORKDIR /src
COPY . .
ARG JOBS=4
ENV SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy JOBS=${JOBS} RECOMP_GUEST_WINDOW=1 \
    XBR_CMAKE_ARGS="-DCMAKE_TOOLCHAIN_FILE=/src/cmake/toolchains/linux-aarch64-cross.cmake" \
    XBR_PROJECTS="mmio_decode_a64 usb_ohci_posix nic_posix ac97_trap_posix seh_fault_regs seh_dispatch xmm_helpers \
recomp_pack kernel_guest_cpu park_resume memory_layout_posix kernel_memory_bridge_posix" \
    CCACHE_DIR=/ccache CCACHE_MAXSIZE=2G CCACHE_BASEDIR=/ CCACHE_NOHASHDIR=1
RUN --mount=type=cache,id=xba-ccache-arm64,target=/ccache mkdir -p /work /reports \
    && trap 'rm -rf /work; find /tmp -mindepth 1 -delete' EXIT && export TMPDIR=/work TMP=/work TEMP=/work \
    && { rc=0; tools/run_c_tests.sh /work/build/c-tests /reports/c-tests.md || rc=$?; cat /reports/c-tests.md; \
         [ "$rc" -eq 0 ] || for p in $XBR_PROJECTS; do echo "=== $p (log tail)"; tail -n 40 "/work/build/c-tests/$p.log"; done; \
         exit "$rc"; }

FROM deps AS test
SHELL ["/bin/bash", "-o", "pipefail", "-c"]
# The expected-failures checker (tools/ci/check_expected.py) and capstone for the lifter test below. Its own layer, so
# the deps layer above stays cached.
RUN apt-get update && apt-get install -y --no-install-recommends python3 python3-capstone && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . .
ARG JOBS=4
# RECOMP_GUEST_WINDOW=1: the memory layout Android uses by default (XBA-21); without it the contiguous window at
# base + 2 GB lands on a taken range under qemu-user, as it would in an app process.
# GALLIVM_PERF=nopt: Mesa's software renderer compiles every shader with LLVM, itself emulated here; without LLVM's
# optimisation passes the OpenGL tests take half the time (XBA-330). The checks are the same, and linux.Dockerfile
# runs them with the passes on.
ENV SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy JOBS=${JOBS} RECOMP_GUEST_WINDOW=1 GALLIVM_PERF=nopt \
    XBR_CMAKE_ARGS="-DCMAKE_TOOLCHAIN_FILE=/src/cmake/toolchains/linux-aarch64-cross.cmake" \
    XBR_JUNIT_DIR=/reports/junit
# The generated C meets the aarch64 glibc headers here only: the lifter's reserved identifiers, compiled (not run) with
# the cross GCC (XBA-138). A few seconds; a failure fails the build before the long one.
RUN CC=aarch64-linux-gnu-gcc python3 -B -m unittest -v tools.recomp.test_reserved_idents
# /work removed at the end of the RUN, as in linux.Dockerfile (multi-GB sparse images from kernel_fd_limit).
# A build break fails at once. The tests run to the end whatever fails (under qemu a failure is a lead, not a
# verdict), the report is printed, then tools/ci/check_expected.py fails the build on any failure that is not in
# tools/ci/arm64-expected.txt, and on any line there that no longer fails (XBA-53).
# ccache (tools/run_c_tests.sh): the projects that rebuild the runtime share its objects within a run, and the cache
# mount keeps them between runs on the same host (BuildKit, capped at CCACHE_MAXSIZE; a fresh GitHub runner starts
# empty). The env makes every CMake configure here use it, the root build and pytest's builds included.
ENV CCACHE_DIR=/ccache CCACHE_MAXSIZE=2G CCACHE_BASEDIR=/ CCACHE_NOHASHDIR=1 \
    CMAKE_C_COMPILER_LAUNCHER=ccache CMAKE_CXX_COMPILER_LAUNCHER=ccache
RUN --mount=type=cache,id=xba-ccache-arm64,target=/ccache mkdir -p /work && trap 'rm -rf /work; find /tmp -mindepth 1 -delete' EXIT \
    && export TMPDIR=/work TMP=/work TEMP=/work \
    && mkdir -p /reports/junit \
    && cmake -S . -B /work/build/root -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo $XBR_CMAKE_ARGS \
    && cmake --build /work/build/root -j"$JOBS" 2>&1 | tee /reports/build-root.log \
    && (ulimit -c 0; ctest --test-dir /work/build/root --output-on-failure --timeout 600 --output-junit /reports/junit/root.xml || true) \
    && (tools/run_c_tests.sh /work/build/c-tests /reports/c-tests.md || true) \
    && (file /work/build/c-tests/mmx_helpers/mmx_helpers_test* || true) | tee /reports/arch.txt \
    && awk -F'|' 'NR > 2 && ($3 ~ /FAIL/ || $4 ~ /FAIL/ || $7 + 0 > 0) { gsub(/ /, "", $2); print $2 }' /reports/c-tests.md \
         | while read -r p; do echo "=== $p (log tail)"; tail -n 60 "/work/build/c-tests/$p.log"; done \
    && echo "=== arm64 C test report" && cat /reports/c-tests.md \
    && echo "=== Against tools/ci/arm64-expected.txt" \
    && python3 tools/ci/check_expected.py ctest --expected tools/ci/arm64-expected.txt \
         --report /reports/c-tests.md --junit /reports/junit
