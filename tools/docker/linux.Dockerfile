# syntax=docker/dockerfile:1
# Builds the toolkit and runs every upstream test (ctest + pytest) in a clean Debian container.
# This is the fork's Linux baseline (XBA-13): an Android change must keep it green.
# From the repo root:
#   docker build -f tools/docker/linux.Dockerfile --target test .
# Same packages as tools/linux/install_deps.sh (Debian branch), plus the Python side of CONTRIBUTING.md.
# libegl-mesa0 / libgles2 / libgl1-mesa-dri: a headless GLES 3 context on Mesa's llvmpipe for the GameCube GX tests
# (XBA-262, consoles/gc/tests/run_gx.sh; loaded at run time, nothing links them).
# libvulkan1 / mesa-vulkan-drivers / vulkan-validationlayers: Mesa's lavapipe, a Vulkan device on the CPU, and the
# checks of the Vulkan back end's test (tests/nv2a_vk_backend; loaded at run time too). XBR_NEED_VULKAN: that test fails
# instead of skipping when they do not work.
# The test stage runs ctest and pytest at build time: a red test fails the build.
FROM debian:trixie-slim AS deps
RUN apt-get update && apt-get install -y --no-install-recommends \
        ca-certificates cmake build-essential clang pkg-config ninja-build \
        libsdl2-dev libgl1-mesa-dev libepoxy-dev libssl-dev \
        libegl1 libegl-mesa0 libgles2 libgl1-mesa-dri \
        libvulkan1 mesa-vulkan-drivers vulkan-validationlayers \
        libavcodec-dev libavformat-dev libavutil-dev libswscale-dev \
        python3 python3-venv ccache \
    && rm -rf /var/lib/apt/lists/*
RUN python3 -m venv /opt/venv && /opt/venv/bin/pip install --quiet --no-cache-dir capstone pytest pytest-xdist==3.8.0 pefile numpy
ENV PATH=/opt/venv/bin:$PATH

FROM deps AS test
SHELL ["/bin/bash", "-o", "pipefail", "-c"]
# git for tools/test_sync_upstream.py (fixture repositories). Its own layer, so the deps layer above stays cached.
RUN apt-get update && apt-get install -y --no-install-recommends git && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY . .
# Headless: SDL picks its dummy drivers, the tests that need a real display or audio device skip (exit 77).
ARG JOBS=4
ENV SDL_VIDEODRIVER=dummy SDL_AUDIODRIVER=dummy JOBS=${JOBS} \
    XBA_E2E=1 XBR_NEED_VULKAN=1
# XBA_E2E=1: tools/compat/test_e2e.py builds a synthetic title against this tree and boots it through the compat
# runner (a few seconds): the profile layers, the template and the runtime linked together, run headless.
# Builds and temp files go to /work (and some tests write to /tmp directly), both emptied at the end of the same RUN:
# some tests write multi-GB sparse partition
# images to the temp dir (kernel_fd_limit), which would fill the disk once frozen into an image layer. Only the
# reports stay in the image. Not a tmpfs: on the CI host (shared with Gitea and Plane) a RAM tmpfs of several GB per
# job made it thrash on 2026-11-09. JOBS caps the parallel compiles for the same reason.
# 1. the toolkit itself, and the two tests the root build lists
# 2. every self-contained C test project under tests/ (report in /reports/c-tests.md)
# 3. the Python side (lifter unit tests, and the console pipelines' under consoles/, XBA-146), on pytest-xdist workers
# PART splits that for parallel CI jobs (.github/workflows/tests.yml): all (default, everything, as Gitea runs it),
# python (1 and 3), or c-K/N (the K-th of N slices of 2, tools/run_c_tests.sh XBR_SHARD).
# ccache (tools/run_c_tests.sh): the projects that rebuild the runtime share its objects within a run, and the cache
# mount keeps them between runs on the same host (BuildKit, capped at CCACHE_MAXSIZE; a fresh GitHub runner starts
# empty). The env makes every CMake configure here use it, the root build and pytest's builds included.
ENV CCACHE_DIR=/ccache CCACHE_MAXSIZE=2G CCACHE_BASEDIR=/ CCACHE_NOHASHDIR=1 \
    CMAKE_C_COMPILER_LAUNCHER=ccache CMAKE_CXX_COMPILER_LAUNCHER=ccache
# pytest runs on PYTEST_WORKERS pytest-xdist workers (default JOBS; 0 = serially, in one process). worksteal: the e2e
# tests (tools/compat/test_e2e.py, minutes together) sit side by side in the collection, and plain load scheduling
# leaves them queued on one worker. Each worker's CMake builds get JOBS / workers compiles, but at least 2
# (CMAKE_BUILD_PARALLEL_LEVEL; 1 if JOBS is 1): each e2e test builds the runtime, and with a cold ccache (a fresh
# GitHub runner) 4 workers at 1 compile each took 6:12 against 3:38 at 2. That is at most 2 x JOBS compiles, below the
# CPU count + 2 of Ninja's default those builds had before (measured 2026-11-17, 12 CPUs).
ARG PART=all
ARG PYTEST_WORKERS=
RUN --mount=type=cache,id=xba-ccache-linux,target=/ccache mkdir -p /work && trap 'rm -rf /work; find /tmp -mindepth 1 -delete' EXIT \
    && case "$PART" in all|python|c-[1-9]*/[1-9]*) ;; *) echo "PART: all, python or c-K/N, not $PART"; exit 2 ;; esac \
    && export TMPDIR=/work TMP=/work TEMP=/work \
    && mkdir -p /reports \
    && case "$PART" in all|python) \
         cmake -S . -B /work/build/root -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo -DXBOXRECOMP_BUILD_TESTS=ON \
         && cmake --build /work/build/root -j"$JOBS" \
         && (ulimit -c 0; ctest --test-dir /work/build/root --output-on-failure --timeout 300) ;; esac \
    && case "$PART" in all) tools/run_c_tests.sh /work/build/c-tests /reports/c-tests.md ;; \
         c-*) XBR_SHARD=${PART#c-} tools/run_c_tests.sh /work/build/c-tests /reports/c-tests.md ;; esac \
    && case "$PART" in all|python) w=${PYTEST_WORKERS:-$JOBS} && per=$(( JOBS / (w > 1 ? w : 1) )) && min=$(( JOBS > 1 ? 2 : 1 )) \
         && export CMAKE_BUILD_PARALLEL_LEVEL=$(( per > min ? per : min )) \
         && python3 -m pytest -q -p no:cacheprovider -n "$w" --dist worksteal tools/ consoles/ \
            | tee /reports/pytest.txt ;; esac \
    && ccache -s | tee /reports/ccache.txt
