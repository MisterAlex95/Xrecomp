#!/usr/bin/env bash
# Builds bench.c with the toolkit's sources and runs its scenes; from the repository root:
#   docker run --rm -v "$PWD":/src:ro xba-linux-deps bash /src/tools/bench/nv2a/run.sh [SRC]
# SRC: another checkout to measure (default: this one). With valgrind on the PATH, also counts instructions a frame,
# the figure to compare: times move with the machine's load. Vulkan's too when SRC has it and there is a device (an image
# with mesa-vulkan-drivers); APIS="1" or "vulkan": that one only.
# EXTRA: more compiler flags; COUNT=0: no instruction count (profile.sh).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=${1:-$(cd "$HERE/../../.." && pwd)}
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
I="-I$SRC/src/gpu -I$SRC/src/kernel -I$SRC/src -I$SRC/src/platform"
F="-O3 -g -w -fno-pie -DNV2A_GL_FORCE_ES=1 ${EXTRA:-}"
sed "s#../../../src/#$SRC/src/#" "$HERE/bench.c" > "$O/bench.c"
pids=()
for f in gpu/nv2a_gl_context gpu/nv2a_gl_scale gpu/nv2a_gl_shader gpu/nv2a_gl_vsh platform/host_shader_progress platform/host_measure \
         kernel/nv2a_pb_exec kernel/nv2a_pb_scan kernel/guest_clock kernel/nv2a_coverage kernel/recomp_status kernel/recomp_discovery \
         platform/host_cpus kernel/nv2a_vsh_interp kernel/nv2a_combiner kernel/nv2a_flip_hold; do
    clang $F $I -c "$SRC/src/$f.c" -o "$O/$(basename $f).o" & pids+=($!)
done
L=
if [ -d "$SRC/src/vk" ]; then
    # src/vk and glslang, from the smallest project that has them
    cmake -S "$SRC/tests/host_vk" -B "$O/vk" -DCMAKE_BUILD_TYPE=Release -DCMAKE_C_COMPILER=clang -DCMAKE_C_FLAGS="${EXTRA:-}" >/dev/null
    cmake --build "$O/vk" -j "${JOBS:-4}" --target host_vk >/dev/null
    I="$I -I$SRC/third_party/parallel-rdp/vulkan-headers/include"; F="$F -DBENCH_VK -DXBR_NV2A_VULKAN=1"
    for f in gpu/nv2a_gpu gpu/nv2a_vk gpu/nv2a_vk_geom gpu/nv2a_vk_pipe gpu/nv2a_vk_tex; do
        clang $F $I -c "$SRC/src/$f.c" -o "$O/$(basename $f).o" & pids+=($!)
    done
    L="-Wl,--start-group $(find "$O/vk" -name '*.a' | tr '\n' ' ') -Wl,--end-group -lstdc++ -ldl"
fi
for p in "${pids[@]}"; do wait "$p"; done
clang $F -no-pie $I "$O/bench.c" "$O"/*.o $L -o "$O/bench" -lepoxy -lm -lpthread
export EGL_PLATFORM=surfaceless MESA_GLES_VERSION_OVERRIDE=3.0
for s in ${SCENES:-static small mixed dynamic walk}; do for RECOMP_GPU in ${APIS:-1 ${L:+vulkan}}; do export RECOMP_GPU
    "$O/bench" "$s" "${BATCHES:-1000}" "${FRAMES:-200}" 2>/dev/null
    if [ "${COUNT:-1}" = 1 ] && command -v valgrind >/dev/null; then
        # 20 warm-up frames and 5 counted ones: 25 calls of frame()
        valgrind --tool=callgrind --callgrind-out-file="$O/cg" --toggle-collect=frame "$O/bench" "$s" "${BATCHES:-1000}" 5 >/dev/null 2>&1
        awk '/^(summary|totals):/ { printf "         %.2f million instructions a frame\n", $2 / 25e6; exit }' "$O/cg"
    fi
done; done
