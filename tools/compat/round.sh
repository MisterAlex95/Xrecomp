#!/usr/bin/env bash
# A compat round on a computer with Docker (macOS or Linux), in one command:
# update the clone, prepare and play the chosen games, write one report.
#
#   tools/compat/round.sh --list              what is there, how far each got
#   tools/compat/round.sh crash "dead or"     these games, in this order
#   tools/compat/round.sh --new               the games never run
#
# Discs: ~/xbox-dumps/*.iso (DUMPS=...), only read. Builds, results and reports:
# ~/compat (OUT=...). Branch: Alex/compat-rerun (BRANCH=..., BRANCH= to stay on
# what is checked out). Every other option goes to tools/compat/round.py.
set -euo pipefail
cd "$(dirname "$0")/../.."

DUMPS=${DUMPS:-$HOME/xbox-dumps}
OUT=${OUT:-$HOME/compat}
BRANCH=${BRANCH-Alex/compat-rerun}
IMAGE=${IMAGE:-xba-linux-deps}

[ -d "$DUMPS" ] || { echo "no folder $DUMPS (DUMPS=... says where the discs are)" >&2; exit 2; }
docker info >/dev/null 2>&1 || { echo "Docker does not answer: start it first" >&2; exit 2; }

if [ -n "$BRANCH" ] && [ -z "${XBA_ROUND_UPDATED:-}" ]; then
    if [ -n "$(git status --porcelain --untracked-files=no)" ]; then
        echo "this clone has changes of its own: commit them, or BRANCH= to run it as it is" >&2
        exit 2
    fi
    git fetch -q origin "$BRANCH"
    git switch -q --detach FETCH_HEAD
    XBA_ROUND_UPDATED=1 exec bash tools/compat/round.sh "$@"    # the script itself may have changed
fi

docker image inspect "$IMAGE" >/dev/null 2>&1 ||
    docker build --target deps -t "$IMAGE" -f tools/docker/linux.Dockerfile .
mkdir -p "$OUT"
# A Mac left alone goes to sleep, and the games with it (closing the lid still does it).
if command -v caffeinate >/dev/null 2>&1; then caffeinate -i -w $$ & fi
# SYS_PTRACE: gdb reads where a stopped game's threads are.
docker run --rm --init --cap-add SYS_PTRACE -v "$PWD":/src -v "$DUMPS":/dumps:ro -v "$OUT":/out -w /src "$IMAGE" \
    python3 -m tools.compat.round --commit "$(git rev-parse --short HEAD)" "$@"
echo "in $OUT"
