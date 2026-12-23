"""tools/compat/collect.py: the report of a stopped title's work folder (no game, no gdb needed)."""

import ctypes
import json
import os
import re
import stat

from tools.compat import collect


def work_folder(root, name, script, status):
    w = root / name
    (w / "project" / "build").mkdir(parents=True)
    (w / "analysis" / "disasm").mkdir(parents=True)
    (w / "project" / "CMakeLists.txt").write_text("cmake_minimum_required(VERSION 3.16)\nproject(title_x C)\n")
    exe = w / "project" / "build" / "title_x"
    exe.write_text("#!/bin/sh\n" + script)
    exe.chmod(exe.stat().st_mode | stat.S_IXUSR)
    (w / "ident.json").write_text(json.dumps({"title": name, "xdk": {"build": 3911, "mixed": True}}))
    (w / "compat-prepare.log").write_text("[1/5] identify\nReady: exe\n")
    (w / "run-0.log").write_text("line\n" * 400 + "[D3D] no D3D device found after 10 s\n" * 3
                                   + "[GPU] software method 0 not serviced, payload 0x0000019\n"
                                   + "[GPU] software method 28 not serviced, payload 0x0000018\n" * 2 + "tail\n" * 400)
    (w / "status-0.jsonl").write_text("".join(json.dumps(s) + "\n" for s in status))
    (w / "discovered.jsonl").write_text('{"t":"icall","va":"0x00012340"}\n')
    return w


def tree(root):
    return sorted((str(p.relative_to(root)), p.stat().st_mtime_ns) for p in root.rglob("*"))


def test_a_report_reads_the_folder_and_writes_nothing_in_it(tmp_path, capsys, monkeypatch):
    monkeypatch.setattr(collect, "have_gdb", lambda: False)
    work_folder(tmp_path, "Racer.iso", 'echo "$RECOMP_STATUS"; echo "Cannot open XBE"; exit 1\n', [{"ms": 1000, "flips": 0}])
    work_folder(tmp_path, "Other.iso", "exit 0\n", [])
    before = tree(tmp_path)
    assert collect.main([str(tmp_path), "--match", "RACER", "--seconds", "5"]) == 0
    out = capsys.readouterr().out
    assert tree(tmp_path) == before
    assert "== Racer.iso" in out and "== Other.iso" not in out
    assert '"build": 3911' in out and "0x00012340" in out and "Ready: exe" in out
    assert out.count("no D3D device found") == 1            # one line per shape in the middle of a log
    assert "method 0 not serviced" in out and out.count("method 28 not serviced") == 1     # but each method
    assert re.search(r"it ended by itself after \d\.\d s, code 1", out) and "Cannot open XBE" in out
    assert str(tmp_path / "Racer.iso" / "status") not in out     # the re-run's files are elsewhere
    assert out.rstrip().endswith("== end of report")


def test_no_folder_is_said(tmp_path, capsys):
    assert collect.main([str(tmp_path), "--match", "x", "--no-run"]) == 0
    assert "NO work folder matches" in capsys.readouterr().out


def test_functions_are_described_without_code(tmp_path, capsys):
    d = tmp_path / "analysis"
    d.mkdir()
    (d / "functions.json").write_text(json.dumps([
        {"start": "0x00011000", "end": "0x00011040", "section": ".text", "detection_method": "prologue",
         "called_by": ["0x00012000"]}, {"start": "0x00012000", "end": "0x00012040"}]))
    (d / "xrefs.json").write_text(json.dumps([
        {"from": "0x00011004", "to": "0x00240000", "type": "kernel_call", "kernel_name": "KeTickCount"},
        {"from": "0x00011008", "to": "0x00300000", "type": "data_read"},
        {"from": "0x00011010", "to": "0x00012000", "type": "call"},
        {"from": "0x00012010", "to": "0x00400000", "type": "data_read"}]))
    collect.describe(str(tmp_path), {0x11000})
    out = capsys.readouterr().out
    assert "0x00011000-0x00011040 .text prologue callers=0x00012000" in out
    assert "KeTickCount" in out and "data_read@0x00300000" in out and "calls: 0x00012000" in out
    assert "0x00400000" not in out


def test_guest_memory_is_read_through_the_offset_the_log_says(tmp_path):
    buf = (ctypes.c_uint32 * 4)(0x11111111, 0x80100000, 0x80180000, 0x44444444)
    log = tmp_path / "log"
    log.write_text("Xbox memory mapped. Offset: 0x%X\n" % (ctypes.addressof(buf) - 0x1000))
    m = collect.Memory(os.getpid(), str(log))
    assert m.words(0x1000, 4) == (0x11111111, 0x80100000, 0x80180000, 0x44444444)
    assert m.row(0x1004, 1) == "0x00001004: 80100000"
    log.write_text("nothing\n")
    assert collect.Memory(os.getpid(), str(log)).words(0x1000, 1) is None


def test_a_late_hang_is_run_as_far_as_its_last_flip(tmp_path, monkeypatch):
    """The status lines are long: cut, they do not parse and the second boot stops too early to see the hang."""
    seen = []
    monkeypatch.setattr(collect, "have_gdb", lambda: False)
    monkeypatch.setattr(collect, "rerun", lambda work, exe, seconds, gdb: seen.append(seconds))
    rows = [{"ms": 1000 * i, "flips": min(i, 144), "pad": "x" * 600} for i in range(1, 180)]
    work_folder(tmp_path, "Late.iso", "exit 0\n", rows)
    assert collect.main([str(tmp_path)]) == 0
    assert seen == [144 + 15]


def test_a_loop_is_told_by_what_it_reads(tmp_path):
    """mov eax,[ecx+0x1bc] / test eax,1 / jne: back to the mov; cmp dword [global],5 / je the same way."""
    import pytest
    pytest.importorskip("capstone")
    code = bytearray(b"\x90" * 0x40)
    code[0x00:0x0d] = b"\x8b\x81\xbc\x01\x00\x00\xa9\x01\x00\x00\x00\x75\xf3"
    code[0x10:0x19] = b"\x83\x3d\x20\x10\x00\x00\x05\x74\xf7"
    code[0x20:0x24] = b"\x2a\x00\x00\x00"
    buf = (ctypes.c_uint8 * 0x40).from_buffer(code)
    log = tmp_path / "log"
    log.write_text("Xbox memory mapped. Offset: 0x%X\n" % (ctypes.addressof(buf) - 0x1000))
    m = collect.Memory(os.getpid(), str(log))
    assert collect.loops(m, 0x1000, 0x1019) == [
        "loop 0x00001000-0x0000100B: reads [ecx + 0x1bc]; tests 1; calls -",
        "loop 0x00001010-0x00001017: reads [0x1020]=0000002A; tests 5; calls -"]


def test_the_device_is_shown_whole_then_by_what_moved(capsys):
    collect.show_device(0x2000, (0,) * 8 + (1,) + (0,) * 7, None)
    collect.show_device(0x2000, (0,) * 8 + (2,) + (0,) * 7, (0,) * 8 + (1,) + (0,) * 7)
    out = capsys.readouterr().out
    assert "+0x0020: 00000001 0" in out and "+0x0000" not in out and "+0x0020: 00000001 -> 00000002" in out


def test_the_header_names_what_it_reports_on(tmp_path, capsys):
    """It listed every folder there, which read as a game missing from a report on one."""
    for name in ("One.iso", "Two.iso"):
        work_folder(tmp_path, name, "exit 0\n", [{"ms": 1000, "flips": 0}])
    assert collect.main([str(tmp_path), "--match", "two", "--no-run"]) == 0
    assert capsys.readouterr().out.splitlines()[0].endswith("; 1 of 2 work folders: ['Two.iso']")
