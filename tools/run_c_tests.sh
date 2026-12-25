#!/usr/bin/env bash
# Builds every self-contained C test project under tests/ and runs its ctest.
# The root build only lists a couple of them; this covers the whole directory,
# then consoles/<name>/tests (XBA-146) as console_<name>.
#
#   tools/run_c_tests.sh [build-dir] [report.md]
#
# XBR_CMAKE_ARGS adds configure arguments, e.g. a toolchain file:
#   XBR_CMAKE_ARGS="-DCMAKE_TOOLCHAIN_FILE=cmake/toolchains/linux-aarch64-cross.cmake" tools/run_c_tests.sh
#
# Each project is configured, built and tested on its own, so one broken
# project does not hide the others. A ctest skip (exit 77, SKIP_RETURN_CODE)
# counts as skipped. The report is a Markdown table: project, configure,
# build, tests passed / skipped / failed. Exit status: 0 when nothing failed.
#
# XBR_BUILD_ONLY=1 configures and builds each project and runs no test (the macOS build check: its jobs run in a
# desktop session and must not open a window). The report then shows "-" for the test columns.
#
# XBR_JUNIT_DIR=dir also writes ctest's JUnit file per project, dir/<project>.xml (ctest 3.21+), which
# tools/ci/check_expected.py reads (the arm64 job, XBA-53).
#
# XBR_PROJECTS="a b" runs these projects only (an unknown name is an error), and a skipped test then fails the run:
# the arm64 CI job names what it must see running.
#
# Runs on macOS's bash 3.2: an empty array is expanded as ${a[@]+"${a[@]}"}, since "${a[@]}" of an empty
# array is an unbound variable there under set -u. Tests that open an SDL audio device stay silent unless
# SDL_AUDIODRIVER says otherwise.
set -uo pipefail

# No core files: several tests fault on purpose in forked children (memory_layout_posix reads unmapped mirrors,
# mmio_fault_chain_posix, seh_dispatch, ...), and a child of a process holding the guest reservation dumps several
# GB to tens of GB each. With cores on (GitHub's runners), memory_layout_posix alone wrote 28 GB, filled the disk and
# every project after it failed to configure (2026-11-16).
ulimit -c 0 2>/dev/null || true

ROOT=$(cd "$(dirname "$0")/.." && pwd)
OUT=${1:-$ROOT/build/c-tests}
REPORT=${2:-$OUT/report.md}
JOBS=${JOBS:-$(nproc 2>/dev/null || sysctl -n hw.ncpu 2>/dev/null || echo 4)}
GEN=()
read -r -a EXTRA <<< "${XBR_CMAKE_ARGS:-}"
command -v ninja >/dev/null 2>&1 && GEN=(-G Ninja)
JUNIT_DIR=${XBR_JUNIT_DIR:-}
# XBR_SHARD=K/N: only every N-th project from the K-th (1-based), for parallel CI jobs; the N slices together are the
# whole run. Counted over every project folder, in the loop's order, so a slice does not depend on the host.
SHARD_K=1 SHARD_N=1
if [ -n "${XBR_SHARD:-}" ]; then
    SHARD_K=${XBR_SHARD%/*} SHARD_N=${XBR_SHARD#*/}
    case "$SHARD_K$SHARD_N" in *[!0-9]*|'') echo "XBR_SHARD: K/N, not $XBR_SHARD" >&2; exit 2 ;; esac
    [ "$SHARD_K" -ge 1 ] && [ "$SHARD_K" -le "$SHARD_N" ] || { echo "XBR_SHARD: 1 <= K <= N, not $XBR_SHARD" >&2; exit 2; }
fi
ONLY=" ${XBR_PROJECTS:-} "
for name in ${XBR_PROJECTS:-}; do
    [ -f "$ROOT/tests/$name/CMakeLists.txt" ] || { echo "XBR_PROJECTS: no project tests/$name" >&2; exit 2; }
done
export SDL_AUDIODRIVER=${SDL_AUDIODRIVER:-dummy}
# ccache when it is there (XBR_NO_CCACHE=1: never): most projects build the whole runtime again
# (add_subdirectory(../.. runtime)) with the same flags, so after the first one its objects are cache hits. Their
# build folders sit at the same depth, so with base_dir / and no cwd in the hash the paths match.
if [ -z "${XBR_NO_CCACHE:-}" ] && [ -z "${CMAKE_C_COMPILER_LAUNCHER:-}" ] && command -v ccache >/dev/null 2>&1; then
    export CMAKE_C_COMPILER_LAUNCHER=ccache CMAKE_CXX_COMPILER_LAUNCHER=ccache
    export CCACHE_BASEDIR=${CCACHE_BASEDIR:-/} CCACHE_NOHASHDIR=${CCACHE_NOHASHDIR:-1}
fi
[ -z "$JUNIT_DIR" ] || { mkdir -p "$JUNIT_DIR" && JUNIT_DIR=$(cd "$JUNIT_DIR" && pwd); }   # ctest: relative to the build dir

# Projects that only build for Windows (a FATAL_ERROR under if(NOT WIN32), or an unconditional <windows.h>).
# Listed by hand on purpose: a new Windows-only project fails the run until someone looks at it and adds it here.
WINDOWS_ONLY=" apu_vp fb_present idex_channel input_xinput_imports kernel_dispatch kernel_irql_abi
               kernel_physical_address kernel_regressions mmio_decode nv2a_pvideo xaudio2 "
case "$(uname -s)" in MINGW*|MSYS*|CYGWIN*) WINDOWS_ONLY="" ;; esac

# The console runtimes' test projects (consoles/<name>/tests, XBA-146), reported as console_<name>: POSIX hosts only,
# like the host layer they link (xbr_host).
CONSOLE_TESTS=()
case "$(uname -s)" in
    MINGW*|MSYS*|CYGWIN*) ;;
    *) for dir in "$ROOT"/consoles/*/tests/; do [ -f "$dir/CMakeLists.txt" ] && CONSOLE_TESTS+=("$dir"); done ;;
esac

mkdir -p "$OUT"
fail=0
{
    echo "| Project | Configure | Build | Passed | Skipped | Failed |"
    echo "|---|---|---|---|---|---|"
} > "$REPORT"

index=-1
for dir in "$ROOT"/tests/*/ ${CONSOLE_TESTS[@]+"${CONSOLE_TESTS[@]}"}; do
    name=$(basename "$dir")
    case "$dir" in "$ROOT"/consoles/*) name=console_$(basename "$(dirname "$dir")") ;; esac
    [ -f "$dir/CMakeLists.txt" ] || continue
    [ -z "${XBR_PROJECTS:-}" ] || [[ "$ONLY" == *" $name "* ]] || continue
    index=$((index + 1))
    [ $(( index % SHARD_N )) -eq $(( SHARD_K - 1 )) ] || continue
    bdir="$OUT/$name"
    log="$OUT/$name.log"
    conf=ok; build=ok; pass=0; skip=0; failed=0
    if [[ "$WINDOWS_ONLY" =~ [[:space:]]$name[[:space:]] ]]; then
        echo "| $name | windows | - | - | - | - |" >> "$REPORT"
        printf '%-32s windows only\n' "$name"
        continue
    fi
    if ! cmake -S "$dir" -B "$bdir" ${GEN[@]+"${GEN[@]}"} -DCMAKE_BUILD_TYPE=RelWithDebInfo ${EXTRA[@]+"${EXTRA[@]}"} >"$log" 2>&1; then
        conf=FAIL; build=-; fail=1
    elif ! cmake --build "$bdir" -j"$JOBS" >>"$log" 2>&1; then
        build=FAIL; fail=1
    elif [ -n "${XBR_BUILD_ONLY:-}" ]; then
        pass=-; skip=-; failed=-
    else
        junit=()
        [ -z "$JUNIT_DIR" ] || junit=(--output-junit "$JUNIT_DIR/$name.xml")
        ctest --test-dir "$bdir" --output-on-failure --timeout 300 -j"$JOBS" ${junit[@]+"${junit[@]}"} >>"$log" 2>&1
        # ctest's summary lines: "Test #n: name ...   Passed", "***Skipped", "***Failed", "***Timeout", "***Exception"
        pass=$(grep -cE 'Test +#[0-9]+: .* Passed' "$log")
        skip=$(grep -cE 'Test +#[0-9]+: .*\*\*\*(Skipped|Not Run)' "$log")
        failed=$(grep -cE 'Test +#[0-9]+: .*(\*\*\*Failed|\*\*\*Timeout|\*\*\*Exception|SEGFAULT|Child aborted)' "$log")
        [ "$failed" -eq 0 ] || fail=1
        if [ -n "${XBR_PROJECTS:-}" ] && { [ "$skip" -gt 0 ] || [ "$pass" -eq 0 ]; }; then
            echo "XBR-FAIL $name: named in XBR_PROJECTS, but $pass passed and $skip skipped"; fail=1
        fi
    fi
    echo "| $name | $conf | $build | $pass | $skip | $failed |" >> "$REPORT"
    printf '%-32s configure=%-4s build=%-4s pass=%-3s skip=%-3s fail=%s\n' "$name" "$conf" "$build" "$pass" "$skip" "$failed"
    # Failure details on lines starting "XBR-FAIL <project>: ", which .github/workflows/tests.yml turns into annotations:
    # GitHub serves annotations without a login, job logs only with one.
    if [ "$conf" = FAIL ] || [ "$build" = FAIL ] || { [ "$failed" != - ] && [ "$failed" -gt 0 ]; }; then
        { grep -E 'Test +#[0-9]+: .*(\*\*\*Failed|\*\*\*Timeout|\*\*\*Exception|SEGFAULT|Child aborted)' "$log" \
            || grep -iE 'error|fail' "$log" | head -n 15; } | tail -n 30 | sed "s|^|XBR-FAIL $name: |"
    fi
done

echo
echo "Report: $REPORT"
exit $fail
