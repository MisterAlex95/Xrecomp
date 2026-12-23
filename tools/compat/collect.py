#!/usr/bin/env python3
"""
What a stopped title left in its compat work folder, as one text report
(XBA-62's runner, seen from somewhere else): logs, addresses, stage data.

    python3 collect.py WORK_ROOT [--match gotham --match payne] [--seconds 40] [--no-run]

Reads only: every write of the short re-run it makes (a hang needs its
threads' positions, which no log holds) goes to a temporary folder, so the
work folders and the discs can be mounted read-only. Standard library only,
one file, so it can be piped into a container:

    python3 - /out/work < tools/compat/collect.py > report.txt

gdb gives the threads' call chains (installed in the container when missing:
docker run --cap-add SYS_PTRACE); without it the runtime's watchdog samples.

In the report: the title's library versions, the tails of the logs, the status
file thinned out, the discovery file, and for a title that hangs each thread's
call chain as sub_<guest address> names, with, for those functions, their
bounds, the kernel calls they make, the globals they read and what their short
loops wait on (addresses, offsets and constants), and D3D's device structure.
Never in it: the disc's files, the generated C, disassembly.
"""

import argparse
import glob
import json
import os
import re
import shutil
import signal
import struct
import subprocess
import sys
import tempfile
import time

HEAD, TAIL = 140, 80          # lines of run-0.log
KEY = re.compile(r"\[(EXIT|BUGCHECK|SEH|FAULT|UNIMPL|D3D|XDK|#DE|IRQ|WAIT|CRASH|BOOT|XBR|SMC|STACK)\]|ERROR|Cannot|"
                 r"cannot|failed|unhandled|not serviced|not handled", re.I)


def lines_of(path, cut=400):
    try:
        with open(path, encoding="utf-8", errors="replace") as f:
            return [l.rstrip("\n")[:cut] for l in f]
    except OSError:
        return None


def section(name):
    print("\n--- %s" % name)


def show_log(path, head=HEAD, tail=TAIL, key_max=60):
    """The start, the end, and between them the lines that name a problem, each kind once."""
    ls = lines_of(path)
    section("%s (%s lines)" % (os.path.basename(path), "no such file" if ls is None else len(ls)))
    if not ls:
        return
    if len(ls) <= head + tail:
        print("\n".join(ls))
        return
    print("\n".join(ls[:head]))
    seen, n = set(), 0
    print("... middle: the lines naming something, each shape once")
    for i, l in enumerate(ls[head:-tail], head + 1):
        if KEY.search(l):
            k = l if "software method" in l else re.sub(r"0x[0-9A-Fa-f]+|\d+", "#", l)   # each method, each payload
            if k not in seen and n < key_max:
                seen.add(k)
                n += 1
                print("%d: %s" % (i, l))
    print("... the end")
    print("\n".join(ls[-tail:]))


def show_status(path, limit=24):
    ls = lines_of(path)
    section("%s (%s lines, thinned)" % (os.path.basename(path), "no such file" if ls is None else len(ls)))
    if ls:
        step = max(1, len(ls) // limit)
        keep = sorted(set(range(0, len(ls), step)) | {len(ls) - 1})
        print("\n".join(ls[i] for i in keep))


def load(path):
    try:
        with open(path, encoding="utf-8") as f:
            return json.load(f)
    except (OSError, ValueError):
        return None


def exe_of(work):
    ls = lines_of(os.path.join(work, "project", "CMakeLists.txt")) or []
    m = next((m for m in (re.match(r"project\((\S+)", l) for l in ls) if m), None)
    p = os.path.join(work, "project", "build", m.group(1)) if m else ""
    return p if os.path.isfile(p) else None


def have_gdb():
    if shutil.which("gdb"):
        return True
    for c in (["apt-get", "update", "-qq"], ["apt-get", "install", "-y", "-qq", "--no-install-recommends", "gdb"]):
        try:
            subprocess.run(c, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, timeout=300)
        except (OSError, subprocess.TimeoutExpired):
            return False
    return bool(shutil.which("gdb"))


FRAME = re.compile(r"^#(\d+)\s+(?:0x[0-9a-f]+ in )?([A-Za-z_][\w.]*)")


def backtraces(pid):
    """[(thread line, [function names])], the frames of every thread."""
    out = subprocess.run(["gdb", "-p", str(pid), "-batch", "-nx", "-ex", "set pagination off",
                          "-ex", "set print frame-arguments none", "-ex", "thread apply all bt 24"],
                         stdout=subprocess.PIPE, stderr=subprocess.STDOUT, timeout=240).stdout.decode("utf-8", "replace")
    threads = []
    for l in out.splitlines():
        if l.startswith("Thread "):
            threads.append((re.sub(r"\(Thread 0x[0-9a-f]+ ", "(", l), []))
        m = FRAME.match(l)
        if m and threads:
            threads[-1][1].append(m.group(2))
    return threads, out


class Memory:
    """The stopped title's guest memory, read through /proc (guest address + the offset its log says)."""

    def __init__(self, pid, log):
        m = re.search(r"Xbox memory mapped. Offset: (0x[0-9A-Fa-f]+)", "\n".join(lines_of(log) or []))
        self.off = int(m.group(1), 16) if m else None
        self.path = "/proc/%d/mem" % pid

    def words(self, va, n):
        """n dwords at va, or None."""
        if self.off is None:
            return None
        try:
            with open(self.path, "rb", 0) as f:
                f.seek((va + self.off) & 0xFFFFFFFFFFFFFFFF)
                b = f.read(4 * n)
            return struct.unpack("<%dI" % (len(b) // 4), b[:len(b) // 4 * 4])
        except (OSError, ValueError, OverflowError):
            return None

    def row(self, va, n):
        w = self.words(va, n)
        return "0x%08X: %s" % (va, " ".join("%08X" % x for x in w) if w else "unreadable")


def contiguous(v):
    return 0x80000000 <= v < 0x84000000


def show_gpu(mem):
    """The pushbuffer pointers with the words the GPU stands at, and what in the image looks like D3D's ring."""
    regs = [(n, (mem.words(a, 1) or (None,))[0]) for n, a in (
        ("USER PUT", 0xFD800040), ("USER GET", 0xFD800044), ("USER REF", 0xFD800048), ("PFIFO PUT", 0xFD003240),
        ("PFIFO GET", 0xFD003244), ("PFIFO SUBR", 0xFD00324C), ("PCRTC START", 0xFD600800),
        ("PGRAPH 400B10", 0xFD400B10))]
    print("NV2A: " + ", ".join("%s=%s" % (n, "?" if v is None else "%08X" % v) for n, v in regs))
    get = dict(regs)["USER GET"]
    if get is not None and get < 0x04000000:
        print("pushbuffer at GET-0x40: " + mem.row(0x80000000 | max(0, get - 0x40), 32))
    head = mem.words(0x10000, 0x120 // 4)
    size = head[0x10C // 4] if head and head[0] == 0x48454258 else 0
    img = mem.words(0x10000, size // 4) if 0x1000 < size < 0x04000000 else None
    if not img:
        print("(the image could not be read)")
        return
    n, after = 0, 0
    for i in range(len(img) - 1):
        if i < after:           # not each pair of one table
            continue
        a, b = img[i], img[i + 1]
        if contiguous(a) and contiguous(b) and not (a | b) & 0xFFF and 0x4000 <= b - a <= 0x1000000 and n < 6:
            n, after = n + 1, i + 32
            print("two pointers like a ring, " + mem.row(0x10000 + 4 * i - 0x30, 32))


def describe(work, names, mem=None):
    """Bounds, callers, kernel calls and globals (with what they hold now) of the guest functions `names` (no code)."""
    dis = next((d for d in glob.glob(os.path.join(work, "**", "functions.json"), recursive=True)), None)
    if not dis:
        print("(no functions.json)")
        return
    fs = load(dis) or []
    xs = load(os.path.join(os.path.dirname(dis), "xrefs.json")) or []
    want = {}
    for f in fs:
        a = int(f["start"], 16)
        if a in names:
            want[a] = (int(f["end"], 16), f)
    refs = {a: [] for a in want}
    for x in xs:
        src = int(x["from"], 16)
        for a, (end, _) in want.items():
            if a <= src < end:
                refs[a].append(x)
    for a in sorted(want):
        end, f = want[a]
        print("0x%08X-0x%08X %s %s callers=%s" % (a, end, f.get("section"), f.get("detection_method"),
                                                 ",".join((f.get("called_by") or [])[:6])))
        print("   kernel: " + (", ".join(sorted({x.get("kernel_name") or x["to"] for x in refs[a]
                                                  if x["type"] == "kernel_call"})) or "none"))
        data = []
        for t, to in sorted({(x["type"], x["to"]) for x in refs[a] if x["type"].startswith("data")})[:24]:
            w = mem.words(int(to, 16), 1) if mem and t != "data_imm" else None
            data.append("%s@%s%s" % (t, to, "=%08X" % w[0] if w else ""))
        print("   data: " + (" ".join(data) or "none"))
        print("   calls: " + " ".join(sorted({x["to"] for x in refs[a] if x["type"] == "call"})[:16]))


def loops(mem, start, end):
    """What each short loop of the function start-end reads and compares, one line each. No code: a loop's bounds, its
    memory operands (register + offset, or a global with its value), the constants it tests and the calls it makes."""
    try:
        import capstone
    except ImportError:
        return ["(no capstone: the loops are not described)"]
    w = mem.words(start & ~3, (end - (start & ~3) + 3) // 4) if 0 < end - start < 0x4000 else None
    if not w:
        return []
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_32)
    ins = list(md.disasm(struct.pack("<%dI" % len(w), *w)[start & 3:end - (start & ~3)], start))
    out = []
    for i in ins:
        to = re.fullmatch(r"0x[0-9a-f]+", i.op_str) if i.mnemonic.startswith(("j", "loop")) else None
        if not to or not 0 <= i.address - int(to.group(0), 16) <= 0x90 or int(to.group(0), 16) < start:
            continue
        top, reads, tests, calls = int(to.group(0), 16), [], [], []
        for j in ins:
            if not top <= j.address <= i.address or j.mnemonic == "lea":
                continue
            for op in re.findall(r"\[([^\]]+)\]", j.op_str):
                a = re.fullmatch(r"0x[0-9a-f]+", op)
                v = mem.words(int(op, 16), 1) if a else None
                reads.append("[%s]%s" % (op, "=%08X" % v[0] if v else ""))
            if j.mnemonic in ("cmp", "test", "and"):
                tests += re.findall(r"(?:^|, )(0x[0-9a-f]+|\d+)$", j.op_str)
            if j.mnemonic == "call":
                calls.append(j.op_str)
        out.append("loop 0x%08X-0x%08X: reads %s; tests %s; calls %s" % (
            top, i.address, " ".join(dict.fromkeys(reads)) or "nothing", " ".join(dict.fromkeys(tests)) or "-",
            " ".join(dict.fromkeys(calls)) or "-"))
    return out


def show_loops(work, names, mem):
    """The loops of the D3D functions the threads stand in, and of what those call: what a thread without a kernel
    call waits for."""
    dis = next(iter(glob.glob(os.path.join(work, "**", "functions.json"), recursive=True)), None)
    ends = {int(f["start"], 16): (int(f["end"], 16), f.get("section")) for f in (load(dis) if dis else None) or []}
    todo = [a for a in sorted(names) if a in ends]
    d3d = [a for a in todo if ends[a][1] == "D3D"]
    for x in (load(os.path.join(os.path.dirname(dis), "xrefs.json")) if d3d else None) or []:
        if x["type"] == "call" and any(a <= int(x["from"], 16) < ends[a][0] for a in d3d):
            to = int(x["to"], 16)
            if to in ends and to not in todo and len(todo) < 60:
                todo.append(to)
    for a in todo:
        ls = loops(mem, a, ends[a][0])
        if ls:
            print("0x%08X-0x%08X %s\n   %s" % (a, ends[a][0], ends[a][1], "\n   ".join(ls[:12])))


def device_of(work, names, mem):
    """D3D's device: what the global read by the most D3D functions of those chains points to, inside the image."""
    dis = next(iter(glob.glob(os.path.join(work, "**", "functions.json"), recursive=True)), None)
    head = mem.words(0x10000, 0x120 // 4)
    if not dis or not head or head[0] != 0x48454258:
        return None
    own = [(int(f["start"], 16), int(f["end"], 16)) for f in load(dis) or [] if f.get("section") == "D3D"]
    own = [(a, e) for a, e in own if a in names]
    votes = {}
    for x in (load(os.path.join(os.path.dirname(dis), "xrefs.json")) if own else None) or []:
        if x["type"] == "data_read" and any(a <= int(x["from"], 16) < e for a, e in own):
            w = mem.words(int(x["to"], 16), 1)
            if w and not w[0] & 3 and 0x11000 <= w[0] < 0x10000 + head[0x10C // 4]:
                votes[w[0]] = votes.get(w[0], 0) + 1
    return max(votes, key=votes.get) if votes else None


def show_device(dev, now, before):
    """The device's words that are not 0 (first sample), then only those that moved."""
    if before is None:
        section("D3D device 0x%08X, words that are not 0" % dev)
        rows = [i for i in range(0, len(now), 8) if any(now[i:i + 8])]
        print("\n".join("+0x%04X: %s" % (4 * i, " ".join("%08X" % x for x in now[i:i + 8])) for i in rows))
    else:
        section("D3D device 0x%08X, words that moved since" % dev)
        print("\n".join("+0x%04X: %08X -> %08X" % (4 * i, b, n) for i, (b, n) in enumerate(zip(before, now))
                        if b != n) or "none")


def rerun(work, exe, seconds, gdb):
    """Boot it once more, writes in a temporary folder; its threads twice, 2 s apart, then stop it by PID."""
    section("diagnostic boot, %d s (writes go to a temporary folder)" % seconds)
    tmp = tempfile.mkdtemp(prefix="collect-")
    env = dict(os.environ, RECOMP_HEADLESS="1", RECOMP_STATUS=os.path.join(tmp, "status.jsonl"),
               RECOMP_STATUS_MS="1000", RECOMP_USB="1", XDG_DATA_HOME=tmp, HOME=tmp,
               RECOMP_DISCOVERY=os.path.join(tmp, "discovered.jsonl"), RECOMP_ICALL_DUMP="0",
               RECOMP_PAD_LIVE=os.path.join(tmp, "pad.txt"), RECOMP_KERNEL_LOG_BUDGET="300")
    if not gdb:                 # the runtime's own sampler, which ends the run: only when nothing better is there
        env["RECOMP_WATCHDOG_SECS"] = str(max(2, seconds - 6))
    open(env["RECOMP_PAD_LIVE"], "w").close()
    log = os.path.join(tmp, "diag-run.log")
    names = set()
    with open(log, "w") as out:
        p = subprocess.Popen([exe], cwd=os.path.dirname(exe), env=env, stdout=out, stderr=subprocess.STDOUT,
                             start_new_session=True)
    t0, press, n = time.monotonic(), 8.0, 0
    try:
        while p.poll() is None and time.monotonic() - t0 < seconds:
            if time.monotonic() - t0 >= press:       # the runner's own pad script
                with open(env["RECOMP_PAD_LIVE"], "a") as f:
                    f.write(("start" if n < 3 else "a") + "\n")
                n, press = n + 1, press + 2.0
            time.sleep(0.2)
        if p.poll() is not None:
            print("it ended by itself after %.1f s, code %s" % (time.monotonic() - t0, p.returncode))
        elif gdb:
            dev, before = None, None
            for i in (1, 2):
                section("threads, sample %d" % i)
                threads, raw = backtraces(p.pid)
                if not threads:
                    print("gdb could not attach: " + " / ".join(raw.splitlines()[-4:])[:600])
                    break
                for t, fr in threads:
                    if any(x.startswith("sub_") for x in fr) or (i == 1 and "raster_worker" not in fr):
                        print("%s\n    %s" % (t, " < ".join(fr)))
                    names |= {int(m.group(1), 16) for m in (re.match(r"sub_([0-9A-Fa-f]{8})", x) for x in fr[:12]) if m}
                mem = Memory(p.pid, log)
                show_gpu(mem)
                dev = dev or device_of(work, names, mem)
                now = mem.words(dev, 0x2800 // 4) if dev else None
                if now:
                    show_device(dev, now, before)
                    before = now
                if i == 2 and names:
                    section("the guest functions in those chains")
                    describe(work, names, mem)
                    section("what their loops wait on")
                    show_loops(work, names, mem)
                time.sleep(2)
        else:
            print("(no gdb: the [WATCHDOG] lines below only)")
    finally:
        for s in (signal.SIGCONT, signal.SIGTERM, signal.SIGKILL):
            if p.poll() is None:
                os.kill(p.pid, s)
                if s != signal.SIGCONT:
                    try:
                        p.wait(5)
                    except subprocess.TimeoutExpired:
                        pass
    show_log(log)
    show_status(env["RECOMP_STATUS"], 8)
    shutil.rmtree(tmp, ignore_errors=True)


def collect(work, a, gdb):
    print("\n" + "=" * 100 + "\n== %s" % os.path.basename(work))
    ident = load(os.path.join(work, "ident.json")) or {}
    print(json.dumps({k: ident.get(k) for k in ("title", "title_id", "xdk", "engines", "layers", "sections_count")}))
    print("in the work folder: " + ", ".join(sorted(os.listdir(work))))
    prep = lines_of(os.path.join(work, "compat-prepare.log")) or []
    section("compat-prepare.log (%d lines): the end" % len(prep))
    print("\n".join(prep[-45:]))
    show_log(os.path.join(work, "run-0.log"))
    show_status(os.path.join(work, "status-0.jsonl"))
    disc = lines_of(os.path.join(work, "discovered.jsonl")) or []
    section("discovered.jsonl (%d lines)" % len(disc))
    print("\n".join(disc[-60:]))
    exe = exe_of(work)
    print("\nexecutable: %s, game link: %s" % (exe, os.path.realpath(os.path.join(os.path.dirname(exe), "game"))
                                               if exe else None))
    if exe and not a.no_run:
        st = lines_of(os.path.join(work, "status-0.jsonl"), None) or []     # whole lines: they are parsed
        secs = a.seconds
        try:                    # a late hang: go as far as the run that met it, 15 s past its last flip
            rows = [json.loads(l) for l in st if l.endswith("}")]
            last = rows[-1]["flips"]
            if last:
                secs = max(secs, min(a.max_seconds, next(r["ms"] for r in rows if r["flips"] == last) // 1000 + 15))
        except (ValueError, KeyError, IndexError, StopIteration):
            pass
        rerun(work, exe, secs, gdb)


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("root", help="the compat runner's --work-root")
    ap.add_argument("--match", action="append", default=[], help="only work folders whose name holds this (repeatable)")
    ap.add_argument("--seconds", type=int, default=40, help="the diagnostic boot (longer for a late hang)")
    ap.add_argument("--max-seconds", type=int, default=200)
    ap.add_argument("--no-run", action="store_true", help="read what is there only")
    a = ap.parse_args(argv)
    there = sorted(d for d in glob.glob(os.path.join(a.root, "*")) if os.path.isdir(d))
    dirs = [d for d in there if not a.match or any(m.lower() in os.path.basename(d).lower() for m in a.match)]
    print("compat collect; %s; %d of %d work folders: %s" % (" ".join(os.uname()[i] for i in (0, 2, 4)), len(dirs),
                                                             len(there), [os.path.basename(d) for d in dirs]))
    if not dirs:
        print("NO work folder matches %s" % a.match)
    gdb = bool(dirs) and not a.no_run and have_gdb()
    for d in dirs:
        print("collecting %s ..." % os.path.basename(d), file=sys.stderr, flush=True)
        try:
            collect(d, a, gdb)
        except Exception as e:                  # one title must not lose the others
            print("collect failed here: %s: %s" % (type(e).__name__, e))
    print("\n== end of report")
    return 0


if __name__ == "__main__":
    sys.exit(main())
