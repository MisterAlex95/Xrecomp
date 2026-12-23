"""
One round of the compat runner over a folder of discs, in one report: for each
chosen game, prepare + boot (tools.compat run), then what it left (collect.py).

    python3 -m tools.compat.round --dumps /dumps --out /out [--list | --new | --all | NAME ...]

tools/compat/round.sh runs it in Docker after updating the clone. The games:
NAME is a part of a file name, case, spaces and punctuation ignored, in the
order given; --new takes the discs the results file has no line for; --list
only says what is there and how far each got.

The report starts with one line per game (stage, flips, blocker), then holds
each game's collect.py text. It is written again after every game, so a round
cut short leaves the ones already done.
"""

import argparse
import os
import re
import subprocess
import sys
import time

from tools.compat import __main__ as compat

COLLECT = os.path.join(os.path.dirname(os.path.abspath(__file__)), "collect.py")


def discs_in(folder):
    """The disc images right in folder, sorted; macOS's "._" companions are not discs."""
    try:
        names = sorted(os.listdir(folder), key=str.lower)
    except OSError:
        return []
    return [n for n in names if n.lower().endswith(".iso") and not n.startswith(".")]


def plain(name):
    return re.sub(r"[^a-z0-9]", "", name.lower())


def choose(discs, names, tested, new=False, everything=False):
    """(chosen discs, names that match none). A name that is a whole file name takes only that disc."""
    chosen, missing = [], []
    for n in names:
        key = plain(n)
        hits = [d for d in discs if key and key in (plain(d), plain(d[:-4]))] or \
               [d for d in discs if key and key in plain(d)]
        if not hits:
            missing.append(n)
        chosen += [d for d in hits if d not in chosen]
    if new or everything:
        chosen += [d for d in discs if d not in chosen and (everything or d not in tested)]
    return chosen, missing


def last_lines(results):
    """{disc: its last result line}; runs without the title layer are another matter."""
    return {r["source"]: r for r in results if r.get("source") and r.get("title_layer") is not False}


def stage_line(disc, r):
    if not r:
        return "%-55s %-10s" % (disc, "not run")
    runs = r.get("runs") or [{}]
    flips = runs[0].get("flips")
    return ("%-55s %-10s %s%s" % (disc, r.get("stage") or "?", "" if flips is None else "%s flips; " % flips,
                                  r.get("blocker") or "")).rstrip()


def report_text(head, order, results, bodies):
    lines = [head, "", "== stages"] + [stage_line(d, results.get(d)) for d in order]
    return "\n".join(lines) + "\n" + "".join("\n" + bodies[d] for d in order if d in bodies)


def folder_of(disc):
    """The work folder tools.compat run gives this disc (run_one)."""
    return re.sub(r"[^A-Za-z0-9._-]", "_", disc)


def play(disc, a, results_file, work_root):
    """Prepare and boot one disc; its result line."""
    before = len(compat.read_jsonl(results_file))
    rc = subprocess.call([sys.executable, "-m", "tools.compat", "run", os.path.join(a.dumps, disc), "--work-root",
                          work_root, "--seconds", str(a.seconds), "--out", results_file],
                         cwd=compat.ROOT, stdout=subprocess.DEVNULL)
    new = compat.read_jsonl(results_file)[before:]
    return new[-1] if new else {"source": disc, "stage": "none", "blocker": "the runner itself failed (code %d)" % rc}


def left(disc, work_root, limit=1500):
    """collect.py's text for one disc."""
    try:
        p = subprocess.run([sys.executable, COLLECT, work_root, "--match", folder_of(disc)], stdout=subprocess.PIPE,
                           timeout=limit)
        return p.stdout.decode("utf-8", "replace")
    except subprocess.TimeoutExpired as e:
        return (e.stdout or b"").decode("utf-8", "replace") + "\ncollect.py stopped after %d s\n" % limit


def main(argv=None):
    ap = argparse.ArgumentParser(prog="round", description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("names", nargs="*", metavar="NAME", help="a part of the game's file name")
    ap.add_argument("--new", action="store_true", help="the games never run")
    ap.add_argument("--all", action="store_true", help="every game")
    ap.add_argument("--list", action="store_true", help="say what is there and stop")
    ap.add_argument("--seconds", type=int, default=180, help="how long each game runs (default 180)")
    ap.add_argument("--dumps", default="/dumps")
    ap.add_argument("--out", default="/out")
    ap.add_argument("--commit", default="", help="what the report says was tested")
    a = ap.parse_args(argv)
    discs = discs_in(a.dumps)
    results_file, work_root = os.path.join(a.out, "compat-results.jsonl"), os.path.join(a.out, "work")
    past = last_lines(compat.read_jsonl(results_file))
    if not discs:
        print("no .iso in the discs folder", file=sys.stderr)
        return 2
    if a.list or not (a.names or a.new or a.all):
        print("\n".join(stage_line(d, past.get(d)) for d in discs))
        return 0
    chosen, missing = choose(discs, a.names, past, a.new, a.all)
    if missing:
        print("no disc is called: %s\nthere are:\n  %s" % (", ".join(missing), "\n  ".join(discs)), file=sys.stderr)
        return 2
    if not chosen:
        print("every game was run already: name one to run it again")
        return 0
    os.makedirs(work_root, exist_ok=True)
    path = os.path.join(a.out, time.strftime("report-%Y%m%d-%H%M%S.txt"))
    head = "compat round; toolkit %s; %d s a game; %s" % (a.commit or compat.toolkit_commit(), a.seconds,
                                                         time.strftime("%Y-%m-%d %H:%M"))
    done, bodies = {}, {}
    for i, d in enumerate(chosen, 1):
        print("[%d/%d] %s: building, then playing ..." % (i, len(chosen), d), flush=True)
        done[d] = play(d, a, results_file, work_root)
        print("  " + stage_line(d, done[d]), flush=True)
        bodies[d] = left(d, work_root)
        with open(path, "w", encoding="utf-8") as f:
            f.write(report_text(head, chosen, done, bodies))
    print("\n" + "\n".join(stage_line(d, done[d]) for d in chosen))
    print("report: " + os.path.basename(path))
    return 0


if __name__ == "__main__":
    sys.exit(main())
