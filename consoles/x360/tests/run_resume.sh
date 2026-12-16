#!/bin/sh
# ctest helper (XRECOMP-15): run_resume.sh X360_RESUME_TEST WORKDIR -- the synthetic test title (make_hello.py) built
# twice, both lingering in main: dark (no frame swapped) and lit (--swap: one VdSwap through a ring of its own),
# recompiled and packed as run_play.sh does; then x360_resume_test plays them through x360_runtime headless and checks
# when the automatic slot is written. Exits 77 without python3 or cc.
test=$1
work=$2
here=$(cd "$(dirname "$0")" && pwd)
repo=$(cd "$here/../../.." && pwd)
py=${PYTHON:-python3}
command -v "$py" >/dev/null 2>&1 || { echo "skipped: no $py"; exit 77; }
cc=${CC:-cc}
command -v "$cc" >/dev/null 2>&1 || { echo "skipped: no C compiler"; exit 77; }
# a cross build: the packs would be built for this host by its cc (run_hello_arm64.sh covers arm64 packs)
[ -n "${XBR_TEST_EMULATOR:-}" ] && { echo "skipped: cross build"; exit 77; }
rm -rf "$work"
mkdir -p "$work"
export PYTHONPATH="$repo:$repo/consoles/x360/tools"
for t in dark lit; do
    flags="--linger 120000"
    [ "$t" = lit ] && flags="$flags --swap"
    "$py" "$here/make_hello.py" "$work/$t.xex" --compression basic $flags || exit 1
    timeout 300 "$py" -m x360_tools.recomp "$work/$t.xex" "$work/src-$t" --no-comments >"$work/recomp-$t.txt" || {
        cat "$work/recomp-$t.txt"; exit 1; }
    "$cc" -shared -fPIC -O1 -ffp-contract=off -DXE_RUNTIME=1 ${X360_HOST_PAGE:+-DXE_VIEW4K_DYNAMIC=1} \
        -I "$repo/consoles/x360/runtime" -I "$repo/consoles/gc/runtime" -o "$work/$t.so" "$work/src-$t"/*.c -lm ||
        exit 1
done
timeout 300 "$test" "$work"
