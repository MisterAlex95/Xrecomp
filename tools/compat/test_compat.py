"""tools.compat: stages and blockers from a run's status lines (no title needed)."""

import json
import os
import sys

sys.path.insert(0, os.path.abspath(os.path.join(os.path.dirname(__file__), "..", "..")))

from tools.compat.__main__ import classify, report      # noqa: E402


def line(ms, flips=0, frames=0, lit=0, pad=0, threads=0, audio=0):
    return {"ms": ms, "flips": flips, "frames": frames, "lit": lit, "pad_reads": pad,
            "threads": threads, "audio_ms": audio, "discovered": 0}


def playing(seconds, start_ms=1000):
    """A title flipping at 60 Hz with a picture that keeps changing, reading the pad."""
    return [line(t, flips=t * 60 // 1000, frames=t // 500, lit=1, pad=t // 16, threads=4)
            for t in range(start_ms, seconds * 1000 + 1, 1000)]


def test_runtime_never_started():
    assert classify([], [], None, 180, 60)[:2] == ("prepares", "no status line: the runtime did not start")


def test_boots_but_no_flip_names_the_untranslated_instruction():
    st = [line(t, threads=2) for t in range(1000, 60001, 1000)]
    log = "[UNIMPL] untranslated instruction REACHED: `invlpg [eax]` at 0x00012345 (a no-op)"
    stage, blocker, summary = classify(st, [], None, 60, 60, log)
    assert stage == "boots" and blocker.startswith("no flip; first untranslated instruction reached: invlpg [eax]")
    stage, blocker, _ = classify(st, [], None, 60, 60, "", [{"t": "icall", "va": "0x00045678"}])
    assert blocker == "no flip; last discovery: icall 0x00045678"


def test_a_stack_switch_the_runtime_cannot_carry_is_named():
    st = [line(t, threads=1) for t in range(1000, 60001, 1000)]
    disc = [{"t": "stack_switch", "va": "0x00023454", "to": "0x00023481",
             "why": "resumes where no context is parked and no function starts"},
            {"t": "icall", "va": "0x00023481", "ret": "0x00023454"}]
    expect = ("; stack switch at 0x00023454 to 0x00023481: resumes where no context is parked and no function"
              " starts")
    assert classify(st, [], None, 60, 60, "", disc)[1] == "no flip" + expect
    assert classify(st, [], ("signal", 6), 20, 60, "", disc)[1] == "crash (signal 6)" + expect


def test_an_early_exit_says_why():
    """« exited with code 1 after 0 s » alone (Max Payne) named nothing: the log's reason goes with it."""
    def blocker(log, code=1, disc=()):
        return classify([line(0)], [], ("exit", code), 0, 60, log, disc)[1]
    said = "exited with code 1 after 0 s"
    assert blocker("Loading XBE...\n") == said
    disc = "  [DISC] /out/work/x/build/game: bad directory tree: corrupt image\nCannot open XBE: game/default.xbe\n[Recomp] Failed"
    assert blocker(disc) == said + ": bad directory tree: corrupt image"        # the first cause, no host path
    assert blocker("Cannot open XBE: game/default.xbe\n") == said + ": Cannot open XBE"
    assert blocker("xbox_MemoryLayoutInit: failed to map base view (65536 KB)\n") == \
        said + ": failed to map base view (65536 KB)"
    assert blocker("  ERROR: the title image ends at 0x03F00000; with\n").endswith("the title image ends at 0x03F00000; with")
    assert blocker("[EXIT] KeBugCheck 0x00000100\n[EXIT] the game stopped on a fatal error (bug check 0x00000100)\n") \
        == said + ": the game stopped on a fatal error (bug check 0x00000100)"
    exc = [{"t": "exception", "code": "0xC0000005", "va": "0x00012340", "why": "no guest handler took it"}]
    assert ": the game" not in blocker("[EXIT] the game stopped\n", disc=exc)  # the exception is the reason


def test_black_screen_is_boots():
    st = [line(t, flips=t // 16, frames=1, lit=0, threads=3) for t in range(1000, 30001, 1000)]
    assert classify(st, [8000], None, 30, 60)[:2] == ("boots", "nothing lit on screen")


def test_renders_without_response():
    # Lit and flipping, but the picture never changes after a press (a frozen logo).
    st = [line(t, flips=t // 16, frames=2, lit=1, pad=t // 16) for t in range(1000, 30001, 1000)]
    assert classify(st, [8000, 10000], None, 30, 60)[:2] == ("renders", "no response to the pad")


def test_sustained():
    st = playing(180)
    stage, blocker, summary = classify(st, [8000, 10000], None, 180, 60)
    assert (stage, blocker) == ("sustained", None) and summary["lit"] == 1


def test_responsive_but_too_short_to_be_sustained():
    st = playing(30)
    assert classify(st, [8000], None, 30, 60)[:2] == ("responsive", "not sustained")


def test_a_film_in_the_video_overlay_is_not_a_hang():
    st = playing(20) + [dict(line(t, flips=1200, frames=40, lit=1, pad=t // 16, threads=4), video=(t - 20000) // 66)
                        for t in range(21000, 100001, 1000)]
    assert "hang" not in (classify(st, [10000], None, 100, 60)[1] or "")
    st += [dict(st[-1], ms=t) for t in range(101000, 160001, 1000)]     # the film stops, nothing follows
    assert classify(st, [10000], None, 160, 60)[1].startswith("hang: no flip for the last 61 s")


def test_hang_after_rendering():
    st = playing(100) + [line(t, flips=6000, frames=200, lit=1, pad=t // 16) for t in range(101000, 180001, 1000)]
    stage, blocker, _ = classify(st, [8000], None, 180, 60)
    assert stage == "responsive" and blocker.startswith("hang: no flip for the last")


def test_crash_and_exit():
    st = playing(40)
    stage, blocker, _ = classify(st, [8000], ("signal", 11), 40, 60, "  [FAULT] write at 0x00000000 from sub_00012345")
    assert stage == "responsive" and blocker.startswith("crash (signal 11): [FAULT] write at 0x00000000")
    assert classify(st, [8000], ("exit", 0), 40, 60)[1] == "exited with code 0 after 40 s"


def test_a_called_stub_is_named_as_a_blocker():
    # XBA-115: the runtime records {"t":"stub","ord":N,...} the first time a
    # stub kernel route is called; the matrix names it instead of a bare hang.
    st = [line(t, threads=2) for t in range(1000, 60001, 1000)]
    disc = [{"t": "icall", "va": "0x00045678"},
            {"t": "stub", "ord": 136, "name": "KeRemoveQueue", "ret": "0x00012345"},
            {"t": "stub", "ord": 206, "name": "NtQueueApcThread", "ret": "0x00012399"}]
    stage, blocker, _ = classify(st, [], None, 60, 60, "", disc)
    assert stage == "boots"
    assert blocker == ("no flip; last discovery: icall 0x00045678; calls stub ordinal 136 (KeRemoveQueue),"
                       " ordinal 206 (NtQueueApcThread)")
    # Also beside a stage blocker, but not beside a crash, which has its own cause.
    st2 = [line(t, flips=t // 16, frames=1, lit=0, threads=3) for t in range(1000, 30001, 1000)]
    assert classify(st2, [8000], None, 30, 60, "", disc[1:2])[1] == \
        "nothing lit on screen; calls stub ordinal 136 (KeRemoveQueue)"
    assert "stub" not in classify(playing(40), [8000], ("signal", 11), 40, 60, "", disc)[1]
    # Only stubs: no "last discovery: stub None".
    assert classify(st, [], None, 60, 60, "", disc[1:2])[1] == "no flip; calls stub ordinal 136 (KeRemoveQueue)"


def test_code_written_or_run_at_run_time_is_named_and_counted():
    # XBA-118: {"t":"smc"} records, after the other causes, whatever the stage; the count in the summary.
    disc = [{"t": "icall", "va": "0x00045678"},
            {"t": "smc", "va": "0x00400000", "kind": "exec_outside_image", "ret": "0x00011234", "where": "heap",
             "bytes": "5589E583EC10C390"},
            {"t": "smc", "va": "0x00012000", "kind": "code_write", "at": "0x00012345", "section": ".text",
             "by": "a store"}]
    stage, blocker, summary = classify(playing(90), [8000], None, 90, 60, "", disc)
    assert stage == "sustained" and summary["smc"] == 2
    assert blocker == ("code written or run at run time x2: exec_outside_image 0x00400000 (heap, from 0x00011234),"
                       " code_write 0x00012345 (.text)")
    st = [line(t, threads=2) for t in range(1000, 60001, 1000)]
    assert classify(st, [], None, 60, 60, "", disc)[1] == \
        "no flip; last discovery: smc 0x00012000; " + blocker
    assert classify(st, [], None, 60, 60, "", disc[:1])[2]["smc"] == 0
    many = [dict(disc[2], at="0x0001%04X" % i) for i in range(5)]
    assert classify(playing(90), [8000], None, 90, 60, "", many)[1].endswith(", +2 more")
    # The matrix counts the titles that have any.
    from tools.compat.__main__ import matrix
    md = matrix([{"source": "A", "stage": "boots", "smc": 3}, {"source": "B", "stage": "boots"}])
    assert md.startswith("**2 titles.** boots: 2 (100 %); code written or run at run time (XBA-118): 1")


def test_what_the_renderer_could_not_draw_is_named():
    # XBA-120: the status file's "unsupported" (src/kernel/nv2a_coverage.h)
    # names what the renderer met and could not draw, most used first.
    st = [line(t, flips=t // 16, frames=1, lit=0, threads=3) for t in range(1000, 30001, 1000)]
    st[-1]["unsupported"] = {"points": 12, "texture format 0x26 LU_IMAGE_A8CR8CB8Y8": 40,
                             "volume texture": 3, "logic op": 1}
    stage, blocker, summary = classify(st, [8000], None, 30, 60)
    assert stage == "boots"
    assert blocker == ("nothing lit on screen; renderer lacks texture format 0x26 LU_IMAGE_A8CR8CB8Y8"
                       " (40 batches), points (12 batches), volume texture (3 batches), +1 more")
    assert summary["unsupported"]["points"] == 12
    # Kept in the summary of a sustained run (no blocker), not beside a crash.
    good = playing(40)
    good[-1]["unsupported"] = {"lines": 2}
    stage, blocker, summary = classify(good, [8000], None, 40, 30)
    assert stage == "sustained" and blocker is None and summary["unsupported"] == {"lines": 2}
    assert "renderer" not in classify(good, [8000], ("signal", 11), 40, 60)[1]


def test_a_launch_of_another_image_is_named():
    st = playing(20)
    log = "  [KERNEL] launch of 'd:\\game.xbe' is not this title (default.xbe): exiting"
    assert classify(st, [8000], ("exit", 0), 20, 60, log)[1] == \
        "launches another XBE: d:\\game.xbe (multi-XBE discs, XBA-82)"


def test_report_table():
    rows = [{"source": "a", "stage": "boots", "blocker": "no flip", "toolkit": "abc"},
            {"source": "b", "title_id": "4D5300D1", "stage": "sustained", "toolkit": "abc", "xdk": 5849},
            {"source": "a", "stage": "renders", "blocker": "x|y", "toolkit": "def"}]
    t = report(rows).splitlines()
    assert t[2].startswith("| b | sustained |") and "| a | renders | renders | x/y |" in t[3]


def test_a_network_stack_is_carried_to_the_summary_and_the_report():
    """XBA-117: the status file says "net" once the title touched the NIC;
    the run's summary keeps it and the report marks the title."""
    st = playing(10)
    assert "net" not in classify(st, [], None, 10, 60)[2]
    st[3]["net"] = "nic probed, link down"
    assert classify(st, [], None, 10, 60)[2]["net"] == "nic probed, link down"
    t = report([{"source": "a", "stage": "boots", "toolkit": "abc", "net": "nic probed, link down"}])
    assert t.splitlines()[2].startswith("| a (network stack) | boots |")


def test_dsp_use_reaches_the_report():
    # XBA-122: the status file's apu_dsp object (the runtime's view of what the title asked of the GP/EP)
    # rides on the run's summary, and the report says in a few words whether the title depends on the DSP.
    dsp = {"cmds": 13, "stalls": 1, "gp_image": "9cd378fca346977d", "gp_words": 1500, "gp_images": 2,
           "ep_words": 0, "i3dl2": 10, "fx": 0}
    st = playing(30)
    st[-1]["apu_dsp"] = dsp
    summary = classify(st, [8000], None, 30, 60)[2]
    assert summary["apu_dsp"] == dsp
    assert "apu_dsp" not in classify(playing(30), [8000], None, 30, 60)[2]
    rows = [{"source": "a", "stage": "renders", "toolkit": "x", "runs": [{"apu_dsp": dsp}]},
            {"source": "b", "stage": "boots", "toolkit": "x", "runs": [{}]}]
    t = report(rows).splitlines()
    assert t[0].endswith(" DSP |")
    assert t[2].endswith("| GP image 9cd378fc (1500 words, 2 images), 13 cmds, sends: reverb, 1 stall(s) |")
    assert t[3].endswith("|  |")
    assert " DSP |" not in report([rows[1]]).splitlines()[0]


FAKE_TITLE = r'''#!/usr/bin/env python3
# A stand-in for a title binary: writes the status file like the runtime and
# changes its picture when the runner presses (RECOMP_PAD_LIVE). MODE: play, hang, crash.
import json, os, signal, sys, time
st, live, mode = os.environ["RECOMP_STATUS"], os.environ["RECOMP_PAD_LIVE"], sys.argv[0].rsplit("-", 1)[-1]
t0, frames, pad, seen = time.time(), 1, 0, 0
while True:
    time.sleep(0.25)
    ms = int((time.time() - t0) * 1000)
    with open(live) as f:
        n = len(f.read().split())
    if n > seen:
        frames, seen = frames + (n - seen), n
    pad += 15
    flips = ms * 60 // 1000 if mode != "hang" or ms < 3000 else 180
    with open(st, "a") as f:
        f.write(json.dumps({"ms": ms, "flips": flips, "frames": frames, "lit": 1, "audio_ms": 0,
                            "pad_reads": pad, "threads": 3, "discovered": 0}) + "\n")
    if mode == "crash" and ms > 4000:
        # Die by SIGSEGV through a plain shell under the same PID: on macOS a Python that
        # kills itself is Python.app, and ReportCrash shows a "quit unexpectedly" dialog.
        os.execv("/bin/sh", ["sh", "-c", "kill -SEGV $$"])
'''


def _fake(tmp_path, mode):
    p = tmp_path / ("title-" + mode)
    p.write_text(FAKE_TITLE)
    p.chmod(0o755)
    return str(p)


def test_a_computer_that_slept_does_not_end_the_run(tmp_path, monkeypatch, capsys):
    """The wall clock jumps when a laptop wakes; Dead or Alive 3 then « ran 294 s » and had played 7."""
    import time as clock
    from types import SimpleNamespace
    from tools.compat import __main__ as cm
    monkeypatch.setenv("XDG_DATA_HOME", str(tmp_path / "home"))
    t0 = clock.monotonic()
    late = SimpleNamespace(monotonic=clock.monotonic, sleep=clock.sleep, strftime=clock.strftime, gmtime=clock.gmtime,
                           time=lambda: clock.time() + (900 if clock.monotonic() - t0 > 1 else 0))
    monkeypatch.setattr(cm, "time", late)
    _, _, exit_info, run_s, _ = cm.boot(_fake(tmp_path, "play"), str(tmp_path), 3)
    assert exit_info is None and 3 <= run_s < 10
    assert "jumped 900 s" in capsys.readouterr().err


def test_boot_presses_reads_and_kills(tmp_path, monkeypatch):
    import tools.compat.__main__ as cm
    if sys.platform == "win32":
        import pytest
        pytest.skip("POSIX process control")
    monkeypatch.setattr(cm, "PRESS_FIRST", 1.0)
    monkeypatch.setattr(cm, "PRESS_EVERY", 0.5)
    status, presses, exit_info, run_s, _ = cm.boot(_fake(tmp_path, "play"), str(tmp_path), 6)
    assert exit_info is None and 5.5 < run_s < 9 and len(presses) >= 8
    assert (tmp_path / "pad-live-0.txt").read_text().split()[:4] == ["start", "start", "start", "a"]
    stage, blocker, summary = classify(status, presses, exit_info, run_s, 3)
    assert stage == "sustained" and summary["frames"] > 5, (stage, blocker, status[-1])
    status, presses, exit_info, run_s, _ = cm.boot(_fake(tmp_path, "crash"), str(tmp_path), 10)
    assert exit_info == ("signal", 11) and run_s < 9
    assert classify(status, presses, exit_info, run_s, 3)[1].startswith("crash (signal 11)")


def test_matrix_and_regressions():
    from tools.compat.__main__ import matrix, plane_sync, regressions
    res = [{"source": "Fable", "title_id": "4D5300D1", "stage": "sustained", "toolkit": "aaa", "xdk": 5849},
           {"source": "Burnout 3", "title_id": "4541005B", "stage": "renders", "toolkit": "aaa",
            "layers": ["xdk/d3d8", "engines/renderware"]},
           {"source": "Fable", "title_id": "4D5300D1", "stage": "boots", "blocker": "hang: no flip", "toolkit": "bbb"},
           {"source": "Burnout 3", "title_id": "4541005B", "stage": "sustained", "toolkit": "bbb"}]
    reg = regressions(res)
    assert reg == [{"title": "4D5300D1", "source": "Fable", "from": "sustained", "to": "boots",
                    "blocker": "hang: no flip", "toolkit_from": "aaa", "toolkit_to": "bbb"}]
    md = matrix(res)
    assert md.startswith("**2 titles.** sustained: 1 (50 %); boots: 1 (50 %)")
    assert "| Burnout 3 | 4541005B | sustained | up from renders |" in md
    assert "| Fable | 4D5300D1 | boots | **down from sustained** | hang: no flip |  |" in md
    assert "**Regressions** (a Bug each): Fable sustained -> boots (aaa -> bbb)" in md
    calls = []

    class R:
        stdout = "Regression: Fable sustained -> boots (toolkit bbb)"

    def fake_run(cmd, **kw):
        calls.append(cmd)
        return R()
    # The page is written; the Bug is already open, so none is created.
    assert plane_sync(res, run=fake_run) == []
    assert calls[0][:3] == ["plane", "page", "write"]
    R.stdout = ""
    calls.clear()
    assert plane_sync(res, run=fake_run) == ["Regression: Fable sustained -> boots (toolkit bbb)"]
    assert any(c[:2] == ["plane", "create"] and "Bug" in c for c in calls)
    assert plane_sync(res, dry_run=True) == ["Regression: Fable sustained -> boots (toolkit bbb)"]


def test_the_last_screenshot_is_kept(tmp_path):
    from tools.compat.__main__ import keep_last_shot
    shots = tmp_path / "shots-0"
    assert keep_last_shot(str(shots), str(tmp_path / "shot-0.bmp")) is None      # no folder
    shots.mkdir()
    assert keep_last_shot(str(shots), str(tmp_path / "shot-0.bmp")) is None      # nothing dumped
    for n in range(3):
        (shots / ("f%05d.bmp" % n)).write_bytes(b"BM%d" % n)
    assert keep_last_shot(str(shots), str(tmp_path / "shot-0.bmp")) == str(tmp_path / "shot-0.bmp")
    assert (tmp_path / "shot-0.bmp").read_bytes() == b"BM2" and not shots.exists()


def test_guest_exceptions_are_named():
    """XBA-110 x XBA-112: a divide error no handler took (the runtime's [#DE]
    report, then bugcheck 0x1E) and an unhandled guest exception, in the
    blocker; the latter is not taken for the crash detail."""
    de = ("[#DE] integer divide error at 0x00012340: divide by zero (status 0xC0000094); eax=00000007 "
          "edx=00000000 divisor=00000000 esp=0017FF00 -- no guest handler took it, stopping\n"
          "[EXIT] KeBugCheckEx 0x0000001E\n")
    st = [{"ms": 1000, "flips": 0, "draws": 0, "pad_reads": 0}]
    blocker = classify(st, [], ("code", 30), 3, 60, de)[1]
    assert blocker == "exited with code 30 after 3 s; guest exception 0xC0000094 at 0x00012340: divide by zero", blocker
    seh = "  [SEH] unhandled exception 0xC0000005 at 0x00045678 (record 0x0017FE00); execution continues after the raise\n"
    assert classify(st, [], None, 60, 60, seh)[1] == \
        "no flip; guest exception 0xC0000005 at 0x00045678: no guest handler took it"
    crash = classify(st, [], ("signal", 11), 40, 60, seh + "SIGSEGV at 0x1234\n")[1]
    assert crash.startswith("crash (signal 11): SIGSEGV") and "guest exception" not in crash, crash
    # The discovery file's "exception" entries (XBA-129) win over the log, and name a crash too (a host
    # fault no guest handler took, XBA-132, ends in one).
    disc = [{"t": "exception", "va": "0x00040000", "code": "0xC0000005",
             "why": "host fault on a guest address no guest handler took"}]
    crash = classify(st, [], ("signal", 11), 40, 60, "SIGSEGV at 0x1234\n", disc)[1]
    assert crash.endswith("; guest exception 0xC0000005 at 0x00040000: host fault on a guest address no guest handler"
                          " took"), crash


def test_every_column_of_the_report_at_once():
    """Wave 4: the report's optional columns coexist -- Recall (XBA-129),
    Device (XBA-130), DSP (XBA-122) -- with the network stack mark (XBA-117),
    and the status line's fields all reach the summary together."""
    st = playing(30)
    st[-1].update({"seeds": 2, "net": "nic probed, link down", "unsupported": {"points": 4},
                   "apu_dsp": {"cmds": 3, "gp_words": 10, "gp_image": "abcdef0123456789"}})
    summary = classify(st, [8000], None, 30, 60)[2]
    assert summary["seeds"] == 2 and summary["net"] == "nic probed, link down"
    assert summary["unsupported"] == {"points": 4} and summary["apu_dsp"]["cmds"] == 3 and "smc" in summary
    row = {"source": "a", "stage": "renders", "toolkit": "x", "net": "nic probed, link down",
           "recall": {"summary": "12 of 13 known functions"}, "device": "AYN Thor", "android": 13,
           "runs": [{"apu_dsp": {"cmds": 3, "gp_words": 10, "gp_image": "abcdef0123456789"}}]}
    t = report([row]).splitlines()
    assert t[0] == "| Title | Stage | Best of runs | Blocker | XDK | Toolkit | Recall | Device | DSP |"
    assert t[1].count("|") == t[0].count("|")
    assert t[2].startswith("| a (network stack) | renders |")
    assert "| 12 of 13 known functions | AYN Thor, Android 13 | GP image abcdef01 (10 words), 3 cmds |" in t[2], t[2]


def test_a_run_has_its_own_data_home(tmp_path, monkeypatch):
    """Wave 4 (XBA-82's launch hand-over failed as a non-root uid): a run's
    saves and launch data go to <work>/data-<n>, made empty for each run, not
    to the user's ~/.local/share."""
    from tools.compat.__main__ import boot_env
    monkeypatch.setenv("HOME", "/nonexistent")
    monkeypatch.delenv("XDG_DATA_HOME", raising=False)
    old = tmp_path / "data-0" / "xboxrecomp"
    old.mkdir(parents=True)
    (old / "launch.bin").write_bytes(b"x")                     # a previous run's
    env = boot_env(str(tmp_path), 0, "s", "l", str(tmp_path))
    assert env["XDG_DATA_HOME"] == str(tmp_path / "data-0") and os.path.isdir(env["XDG_DATA_HOME"])
    assert not (old / "launch.bin").exists()
    assert boot_env(str(tmp_path), 1, "s", "l", str(tmp_path))["XDG_DATA_HOME"] == str(tmp_path / "data-1")


def test_runs_without_the_title_layer_are_a_column_and_no_regression():
    """Profile-free WP6: `run --no-title-layer` lines (title_layer false) are the « No title layer » column of the
    report, a lower stage there is marked, and in the matrix they are rows of their own, neither counted as more
    titles nor taken for a regression of the normal run."""
    from tools.compat.__main__ import matrix, regressions
    res = [{"source": "a", "title_id": "58424104", "stage": "sustained", "toolkit": "x"},
           {"source": "a", "title_id": "58424104", "stage": "renders", "blocker": "hang: no flip for the last 40 s",
            "toolkit": "x", "title_layer": False},
           {"source": "b", "title_id": "58424105", "stage": "renders", "toolkit": "x"},
           {"source": "b", "title_id": "58424105", "stage": "renders", "toolkit": "x", "title_layer": False}]
    t = report(res).splitlines()
    assert t[0] == "| Title | Stage | Best of runs | Blocker | XDK | Toolkit | No title layer |"
    assert t[1].count("|") == t[0].count("|") and len(t) == 4
    assert t[2] == "| a | sustained | sustained |  |  | x | **renders, lower**: hang: no flip for the last 40 s |"
    assert t[3] == "| b | renders | renders |  |  | x | renders |"
    assert regressions(res) == []
    md = matrix(res)
    assert md.startswith("**2 titles.** sustained: 1 (50 %); renders: 1 (50 %)")
    assert "| a (no title layer) | 58424104 | renders |  |" in md
    assert "No title layer" not in report(res[:1]) and len(report(res[1:2]).splitlines()) == 3


def test_the_no_title_layer_prepare_has_its_own_folder_and_variable(tmp_path, monkeypatch):
    from tools.compat import __main__ as cm
    calls = []

    def fake_call(cmd, cwd=None, stdout=None, stderr=None, preexec_fn=None, env=None):
        calls.append((cmd, env.get("XBA_NO_TITLE_LAYER")))
        return 1
    monkeypatch.setattr(cm.subprocess, "call", fake_call)
    monkeypatch.setenv("XBA_NO_TITLE_LAYER", "1")          # a caller's variable does not leak into a normal run

    class A:
        work_root, no_prepare, no_title_layer = str(tmp_path), False, False
    assert "title_layer" not in cm.run_one("/x/game", A)
    A.no_title_layer = True
    res = cm.run_one("/x/game", A)
    assert res["title_layer"] is False and res["stage"] == "none"
    assert [c[1] for c in calls] == [None, "1"]
    assert calls[0][0][-1] == str(tmp_path / "game") and calls[1][0][-1] == str(tmp_path / "game-no-title-layer")
