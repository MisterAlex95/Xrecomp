"""
DisasmEngine.decode_stream: long runs of code are decoded in bounded batches.

Capstone decodes all it is given before it returns, holding one malloc'd
detail per instruction. Handed a whole section (linear_sweep) or the rest of
one (decode_at), that ran an Android process out of mappings, and tools.disasm
died with SIGSEGV or SIGABRT (XRECOMP-14). A desktop's allocator does not, so
these tests check the bound itself, and that batches change nothing else.
"""

import os
import sys

import pytest

sys.path.insert(0, os.path.join(os.path.dirname(__file__), "..", ".."))

from tools.disasm import engine as engine_mod  # noqa: E402
from tools.disasm.engine import DECODE_BATCH, DisasmEngine  # noqa: E402
from tools.disasm.loader import MAX_INSN_LEN  # noqa: E402

BASE = 0x00010000
# 1 to 11 bytes long, so that batch edges fall at every alignment.
MIX = bytes.fromhex("558bec" "8b4508" "0fb611" "c7840510000000" "78563412"
                    "83c101" "b978563412" "5d")


class _Section:
    def __init__(self, data, raw_size=None):
        self.virtual_addr = BASE
        self.virtual_size = len(data)
        self.raw_size = len(data) if raw_size is None else raw_size
        self.executable = True
        self.name = ".text"
        self.data = data


class _Image:
    def __init__(self, section):
        self.section = section
        self.base_address = BASE
        self.image_size = section.virtual_size

    def get_section_at_va(self, va):
        s = self.section
        return s if s.virtual_addr <= va < s.virtual_addr + s.virtual_size else None

    def get_section_data(self, section):
        return section.data


class _Counting:
    """The engine's Capstone, noting how many instructions each call may decode."""

    def __init__(self, cs):
        self.cs = cs
        self.most = 0

    def disasm(self, code, addr, count=0):
        self.most = max(self.most, count or len(code))
        return self.cs.disasm(code, addr, count)


def _engine(data, raw_size=None):
    section = _Section(data, raw_size)
    eng = DisasmEngine(_Image(section))
    eng._cs = _Counting(eng._cs)
    return eng, section


def _plain(insns):
    return [(i.address, i.size, i.mnemonic, i.op_str, bytes(i.bytes),
             [o.type for o in i.operands]) for i in insns]


LONG = MIX * (3 * DECODE_BATCH // 7)


def test_the_sweep_decodes_a_long_section_in_bounded_calls():
    eng, section = _engine(LONG)
    n = eng.linear_sweep(section)
    assert n > 2 * DECODE_BATCH
    assert eng._cs.most <= DECODE_BATCH


def test_decode_at_does_not_decode_the_rest_of_the_section():
    eng, _ = _engine(LONG)
    assert eng.decode_at(BASE, max_insns=10) == 10
    assert eng._cs.most <= DECODE_BATCH


@pytest.mark.parametrize("tail", [
    b"",                        # ends on an instruction
    b"\xb9\x78\x56",            # ends inside one
    b"\x0f\xff" + MIX * 40,     # does not decode, with code after it
])
@pytest.mark.parametrize("offset", [0, 1, len(MIX) * 5])
def test_batches_yield_what_one_call_does(tail, offset):
    data = LONG + tail
    eng, _ = _engine(data)
    want = _plain(eng._cs.cs.disasm(data[offset:], BASE + offset))
    assert len(want) > DECODE_BATCH
    assert _plain(eng.decode_stream(data, BASE + offset, offset)) == want


def test_longest_instructions_fit_the_window(monkeypatch):
    # 15 bytes: lock add dword ptr fs:[eax+ecx*4+disp32], imm32 under padding prefixes
    insn = bytes.fromhex("3e3e" "64" "f0" "818488" "10000000" "78563412")
    data = insn * 200
    eng, _ = _engine(data)
    want = _plain(eng._cs.cs.disasm(data, BASE))
    assert len(insn) == MAX_INSN_LEN and len(want) == 200
    monkeypatch.setattr(engine_mod, "DECODE_BATCH", 32)
    assert _plain(eng.decode_stream(data, BASE)) == want


def test_the_sweep_still_steps_over_bad_bytes_and_stops_at_the_file_end():
    data = LONG + b"\x0f\xff" + LONG
    fill = 14
    eng, section = _engine(data + bytes(fill), raw_size=len(data))
    eng.linear_sweep(section)
    after = BASE + len(LONG) + 2
    assert after + len(MIX) in eng.instructions
    assert max(eng.instructions) < BASE + len(data)
