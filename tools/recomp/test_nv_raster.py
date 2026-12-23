"""A read of the NV2A's scanline register is brought up to the moment (xbox_NvRasterAt); nothing else is."""

from tools.recomp.disasm import Instruction, Operand
from tools.recomp.lifter import Lifter


def lift(disp, base="eax", size=4, store=False):
    mem = Operand(type="mem", mem_base=base, mem_disp=disp, mem_size=size)
    reg = Operand(type="reg", reg="eax" if size == 4 else "al")
    i = Instruction(0, 6, "mov", "", "")
    i.operands = [mem, reg] if store else [reg, mem]
    return "".join(Lifter().lift_instruction(i))


def test_the_scanline_read_is_live():
    assert "MEM32(xbox_NvRasterAt(eax + 0x600808" in lift(0x600808)
    assert "MEM32(xbox_NvRasterAt(0xFD600808" in lift(0xFD600808, base=None)


def test_other_accesses_are_plain():
    for text in (lift(0x600800), lift(0x808), lift(0x600808, size=1), lift(0x600808, store=True)):
        assert "xbox_NvRasterAt" not in text and "MEM" in text
