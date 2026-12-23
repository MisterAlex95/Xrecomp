"""tools/compat/round.py and round.sh: the games chosen, the report, the update (no game, no Docker)."""

import json
import os
import shutil
import subprocess

import pytest

from tools.compat import round as rnd

DISCS = ["Crash Bandicoot - The Wrath of Cortex.iso", "Dead or Alive 3.iso", "DOOM 3 (USA).iso", "Max Payne.iso"]


@pytest.fixture
def place(tmp_path):
    (tmp_path / "dumps").mkdir()
    for d in DISCS + ["._Max Payne.iso", "notes.txt"]:
        (tmp_path / "dumps" / d).write_text("")
    (tmp_path / "out").mkdir()
    (tmp_path / "out" / "compat-results.jsonl").write_text(
        json.dumps({"source": "Max Payne.iso", "stage": "none"}) + "\n"
        + json.dumps({"source": "Max Payne.iso", "stage": "boots", "blocker": "hang", "runs": [{"flips": 2}]}) + "\n"
        + json.dumps({"source": "DOOM 3 (USA).iso", "stage": "renders", "title_layer": False}) + "\n")
    return tmp_path


def args(place, *more):
    return ["--dumps", str(place / "dumps"), "--out", str(place / "out"), "--commit", "abc123", *more]


def test_names_keep_their_order_and_ignore_punctuation():
    assert rnd.choose(DISCS, ["dead OR", "crash-bandicoot"], {}) == ([DISCS[1], DISCS[0]], [])
    assert rnd.choose(DISCS, ["Max Payne.iso", "payne"], {}) == ([DISCS[3]], [])
    assert rnd.choose(DISCS, ["halo", "!"], {}) == ([], ["halo", "!"])


def test_a_whole_name_takes_only_its_disc():
    discs = ["Burnout 2.iso", "Burnout.iso"]
    assert rnd.choose(discs, ["burnout"], {})[0] == ["Burnout.iso"]
    assert rnd.choose(discs, ["burn"], {})[0] == discs


def test_new_is_what_has_no_result():
    assert rnd.choose(DISCS, ["doom"], {DISCS[3]: {}}, new=True)[0] == [DISCS[2], DISCS[0], DISCS[1]]
    assert rnd.choose(DISCS, [], {DISCS[3]: {}}, everything=True)[0] == DISCS


def test_the_list(place, capsys):
    assert rnd.main(args(place)) == 0
    out = capsys.readouterr().out.splitlines()
    assert len(out) == 4 and "._" not in "".join(out)
    assert out[3].split() == ["Max", "Payne.iso", "boots", "2", "flips;", "hang"]
    assert out[2].rstrip().endswith("not run")       # the other variant does not count


def test_an_unknown_name_runs_nothing(place, monkeypatch, capsys):
    monkeypatch.setattr(rnd, "play", lambda *a: pytest.fail("played"))
    assert rnd.main(args(place, "payne", "halo")) == 2
    assert "halo" in capsys.readouterr().err


def test_one_report_stages_first_and_a_cut_round_keeps_its_games(place, monkeypatch):
    calls = []

    def play(disc, a, results, work):
        calls.append(disc)
        if len(calls) == 3:
            raise KeyboardInterrupt
        return {"source": disc, "stage": "boots", "blocker": "no flip", "runs": [{"flips": 0}]}
    monkeypatch.setattr(rnd, "play", play)
    monkeypatch.setattr(rnd, "left", lambda disc, work: "left by %s\n" % rnd.folder_of(disc))
    with pytest.raises(KeyboardInterrupt):
        rnd.main(args(place, "--new"))
    reports = list((place / "out").glob("report-*.txt"))
    assert len(reports) == 1
    text = reports[0].read_text()
    lines = text.splitlines()
    assert "abc123" in lines[0] and lines[2] == "== stages"
    assert lines[3].startswith(DISCS[0]) and "0 flips; no flip" in lines[3]
    assert lines[5].startswith(DISCS[2]) and lines[5].rstrip().endswith("not run")
    assert "left by Crash_Bandicoot_-_The_Wrath_of_Cortex.iso" in text and "left by DOOM" not in text


def test_the_runner_and_the_collector_are_called(place):
    """Through the real tools.compat run: an empty file is no disc, and that is what the report says."""
    assert rnd.main(args(place, "dead", "--seconds", "1")) == 0
    text = next((place / "out").glob("report-*.txt")).read_text()
    assert "Dead or Alive 3.iso" in text.splitlines()[3] and "none" in text.splitlines()[3]
    assert "prepare failed" in text.splitlines()[3]
    assert "== Dead_or_Alive_3.iso" in text and "== end of report" in text
    rows = [json.loads(l) for l in (place / "out" / "compat-results.jsonl").read_text().splitlines()]
    assert rows[-1]["source"] == "Dead or Alive 3.iso"


@pytest.mark.skipif(not shutil.which("git"), reason="git needed")
def test_the_script_updates_then_runs(tmp_path):
    here = os.path.dirname(rnd.__file__)
    env = dict(os.environ, HOME=str(tmp_path), GIT_CONFIG_GLOBAL="/dev/null", BRANCH="b",
               GIT_AUTHOR_NAME="t", GIT_AUTHOR_EMAIL="t@t", GIT_COMMITTER_NAME="t", GIT_COMMITTER_EMAIL="t@t")

    def git(cwd, *a):
        return subprocess.run(["git", *a], cwd=cwd, env=env, check=True, stdout=subprocess.PIPE).stdout.decode().strip()
    up, clone, bin_ = tmp_path / "up", tmp_path / "clone", tmp_path / "bin"
    (up / "tools" / "compat").mkdir(parents=True)
    bin_.mkdir()
    (tmp_path / "xbox-dumps").mkdir()
    (bin_ / "docker").write_text('#!/bin/sh\n[ "$1" = run ] && printf "%s\\n" "$@" > "$HOME/ran"\nexit 0\n')
    (bin_ / "docker").chmod(0o755)
    env["PATH"] = "%s:%s" % (bin_, env["PATH"])
    shutil.copy(os.path.join(here, "round.sh"), up / "tools" / "compat" / "round.sh")
    git(up, "init", "-q", "-b", "b")
    git(up, "add", "-A")
    git(up, "commit", "-qm", "1")
    git(tmp_path, "clone", "-q", str(up), str(clone))
    (up / "new").write_text("x")
    git(up, "add", "-A")
    git(up, "commit", "-qm", "2")
    script = str(clone / "tools" / "compat" / "round.sh")
    subprocess.run(["bash", script, "crash", "dead or"], env=env, check=True, stdout=subprocess.DEVNULL)
    ran = (tmp_path / "ran").read_text().splitlines()
    assert (clone / "new").exists()
    assert ran[-4:] == ["--commit", git(up, "rev-parse", "--short", "HEAD"), "crash", "dead or"]
    # A clone with changes of its own is left as it is.
    (clone / "new").write_text("mine")
    (tmp_path / "ran").unlink()
    r = subprocess.run(["bash", script, "--new"], env=env, stderr=subprocess.PIPE)
    assert r.returncode == 2 and b"changes of its own" in r.stderr and not (tmp_path / "ran").exists()
    subprocess.run(["bash", script, "--new"], env=dict(env, BRANCH=""), check=True, stdout=subprocess.DEVNULL)
    assert (tmp_path / "ran").exists() and (clone / "new").read_text() == "mine"
