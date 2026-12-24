#!/usr/bin/env bash
# Makes src/gpu/nv2a.profdata, what the release build of libmain.so is optimised with (android/app/src/main/cpp): how often
# each branch of the pushbuffer executor and of the two renderers runs in bench.c's scenes. From the repository root:
#   docker run --rm -v "$PWD":/src -u "$(id -u)" IMAGE bash /src/tools/bench/nv2a/profile.sh [OUT]
# IMAGE: xba-linux-deps with mesa-vulkan-drivers, llvm-19 and libclang-rt-19-dev. clang must not be newer than the NDK's
# (19): a clang does not read a newer one's profile. TRAIN: the scenes (to measure a gain, leave the measured ones out).
# Run it again after a large change: a function whose branches changed is compiled as without a profile until then.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
SRC=$(cd "$HERE/../../.." && pwd)
OUT=${1:-$SRC/src/gpu/nv2a.profdata}
PROFDATA=$(command -v llvm-profdata llvm-profdata-19 /usr/lib/llvm-19/bin/llvm-profdata | head -1)
O=$(mktemp -d); trap 'rm -rf "$O"' EXIT
export LLVM_PROFILE_FILE="$O/%p.profraw"
EXTRA="-fprofile-instr-generate" SCENES="${TRAIN:-static small mixed dynamic walk}" FRAMES=30 COUNT=0 bash "$HERE/run.sh" >/dev/null
"$PROFDATA" merge -text -o "$O/all" "$O"/*.profraw
python3 - "$O/all" "$O/ran" <<'P'
# Only the functions that ran: one that did not would be compiled as never used, and a game may use it. bench.c
# includes nv2a_gl.c, so that file's own functions are under bench.c's name.
import sys
head, out, seen = [], [], 0
for block in open(sys.argv[1]).read().split("\n\n"):
    lines = [l for l in block.split("\n") if l]
    head += [l for l in lines if l.startswith(":")]
    lines = [l for l in lines if not l.startswith((":", "#"))]
    if not lines:
        continue
    seen += 1
    n = int(lines[2])
    if any(int(c) for c in lines[3:3 + n]):
        name = lines[0]
        if name.startswith("bench.c"):
            name = "nv2a_gl.c" + name[len("bench.c"):]
        out.append("\n".join([name] + lines[1:]))
open(sys.argv[2], "w").write("\n".join(head) + "\n" + "\n\n".join(out) + "\n")
print("%d functions, %d ran" % (seen, len(out)))
P
"$PROFDATA" merge -o "$OUT" "$O/ran"
ls -l "$OUT"
