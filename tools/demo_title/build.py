#!/usr/bin/env python3
"""Build the demo title: demo.c, an original program, as an Xbox executable.

    python3 tools/demo_title/build.py OUT.xbe [--name NAME] [--id HEX]

Needs a gcc that takes -m32 (no 32-bit library) and GNU ld / objcopy. The XBE has what the loader and tools/xbe_parser
read: headers, a certificate, two sections, a kernel thunk table, the retail address keys. It is not signed: it is for
XRecomp, not for a console. Nothing in it comes from a game or an SDK.
"""
import argparse
import os
import struct
import subprocess
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))
BASE, HEADERS, SECTION = 0x00010000, 0x1000, 0x00011000
ENTRY_KEY, THUNK_KEY = 0xA8FC57AB, 0x5B6D40B6
# AvSetDisplayMode, KeDelayExecutionThread, MmAllocateContiguousMemory, KeTickCount,
# PsCreateSystemThreadEx: demo.c's thunk[] order.
IMPORTS = (3, 99, 165, 156, 255)
DATA = 0x00019000          # code first, data on pages of its own: the disassembler reads a section as one or the other
LINK = """SECTIONS { . = 0x%X; .text : { *(.start) *(.text*) }
. = 0x%X; .data : { *(.thunk) *(.rodata*) *(.data*) *(.bss*) *(COMMON) . = ALIGN(4); }
/DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) } }""" % (SECTION, DATA)


def compile_demo(tmp):
    thunk = os.path.join(tmp, "thunk.s")
    with open(thunk, "w") as f:
        words = ", ".join("0x%08X" % (0x80000000 | i) for i in IMPORTS)
        f.write('.section .thunk,"aw"\n.globl thunk\nthunk: .long %s, 0\n.balign 16\n'
                '.section .start,"ax"\n.globl _entry\n_entry: .byte 0x55, 0x8b, 0xec\ncall start\npop %%ebp\nret\n.balign 16\n'
                '.section .note.GNU-stack,"",@progbits\n' % words)
    ld = os.path.join(tmp, "demo.ld")
    with open(ld, "w") as f:
        f.write(LINK)
    elf = os.path.join(tmp, "demo.elf")
    subprocess.run(["gcc", "-m32", "-march=pentium3", "-mfpmath=sse", "-O2", "-ffreestanding", "-fno-pic", "-no-pie",
                    "-fno-stack-protector", "-fno-asynchronous-unwind-tables", "-fno-tree-vectorize",
                    "-fcf-protection=none", "-fno-jump-tables", "-mno-sse2", "-nostdlib", "-static", "-Wall", "-Wextra",
                    "-Wl,-T," + ld, "-Wl,-e,_entry", "-Wl,--build-id=none", "-Wl,--no-warn-rwx-segments",
                    "-o", elf, thunk, os.path.join(HERE, "demo.c")], check=True)
    out = []
    for name in (".text", ".data"):
        raw = os.path.join(tmp, "demo.bin")
        subprocess.run(["objcopy", "-O", "binary", "-j", name, "--set-section-flags", ".data=alloc,load,contents",
                        elf, raw], check=True)
        with open(raw, "rb") as f:
            out.append(f.read())
    return out


def page(n):
    return (n + 0xFFF) & ~0xFFF


def xbe(parts, name, title_id):
    text, data = parts
    assert page(len(text)) <= DATA - SECTION
    end = DATA + page(len(data)) - BASE
    h = bytearray(HEADERS)

    def u32(at, v):
        struct.pack_into("<I", h, at, v)

    h[0:4] = b"XBEH"
    cert, sections, names, digest = 0x200, 0x400, 0x600, 0x700
    for at, v in ((0x104, BASE), (0x108, HEADERS), (0x10C, end), (0x110, 0x178), (0x118, BASE + cert),
                  (0x11C, 2), (0x120, BASE + sections), (0x128, SECTION ^ ENTRY_KEY), (0x130, 0x10000),
                  (0x134, 0x100000), (0x138, 0x1000), (0x13C, BASE), (0x140, end),
                  (0x158, DATA ^ THUNK_KEY)):
        u32(at, v)
    u32(cert, 0x1D0)
    u32(cert + 8, title_id)
    title = name.encode("utf-16-le")[:78]
    h[cert + 0x0C:cert + 0x0C + len(title)] = title
    u32(cert + 0x9C, 0x00000001)       # media: hard disk
    u32(cert + 0xA0, 0x00000007)       # every region
    # flags (writable 1, preload 2, executable 4), where and how large, in memory then in the file
    for k, (label, flags, va, at, b) in enumerate(((b".text", 6, SECTION, HEADERS, text),
                                                   (b".data", 3, DATA, HEADERS + page(len(text)), data))):
        for i, v in enumerate((flags, va, page(len(b)), at, len(b), BASE + names + 16 * k, 0, BASE + digest,
                               BASE + digest + 4)):
            u32(sections + 0x38 * k + 4 * i, v)
        h[names + 16 * k:names + 16 * k + 5] = label
    return bytes(h) + text.ljust(page(len(text)), b"\0") + data


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("out")
    ap.add_argument("--name", default="Lighthouse")
    ap.add_argument("--id", type=lambda v: int(v, 16), default=0x58420101)
    a = ap.parse_args()
    with tempfile.TemporaryDirectory() as tmp:
        parts = compile_demo(tmp)
    with open(a.out, "wb") as f:
        f.write(xbe(parts, a.name, a.id))
    print("%s: %d bytes of code, %d of data" % (a.out, len(parts[0]), len(parts[1])))


if __name__ == "__main__":
    main()
