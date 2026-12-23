#!/usr/bin/env python3
"""Fixtures for tests/kernel_disc (XBA-126), run by CMake at configure time:

    python3 make_fixtures.py OUT_DIR

OUT_DIR/game/ is a synthetic game folder (tools/conformance/mkxbe.py's XBE, every other file a pseudo-random
stream, as tests/xiso/make_fixtures.py makes them); the same tree as disc images: game.iso (bare), game_redump.iso
(the game partition at 0x18300000, sparse), game_v2.cso (the Xbox tools' LZ4 CSO), game_v1.cso (deflate),
game_split.1.iso .. (1 MB parts) and game_cs.1.cso .. (a split CSO). damaged_*.iso: the same tree with one thing
wrong, which Prepare's reader reads past (checked here: it finds default.xbe in each). Nothing from a real disc.
"""
import os
import shutil
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
sys.path.insert(0, os.path.join(ROOT, "tools", "xiso"))
sys.path.insert(0, os.path.join(ROOT, "tools", "conformance"))
import mkcso   # noqa: E402
import mkxbe   # noqa: E402
import mkxiso  # noqa: E402
import xdvdfs  # noqa: E402


def stream(path, size):
    x = 0x811C9DC5
    for b in path.encode("latin-1"):
        x = ((x ^ b) * 0x01000193) & 0xFFFFFFFF
    x = x or 1
    words = []
    for _ in range((size + 3) // 4):
        x ^= (x << 13) & 0xFFFFFFFF
        x ^= x >> 17
        x ^= (x << 5) & 0xFFFFFFFF
        words.append(x)
    return struct.pack("<%dI" % len(words), *words)[:size]


TREE = [("default.xbe", None), ("media/Intro.bik", 300 * 1024 + 5), ("media/outro.bik", 4096),
        ("media/sub/leaf.txt", 3), ("media/empty.bin", 0), ("Data/big.pak", 3 * 1024 * 1024 + 777),
        ("Data/levels/l1.lvl", 9000), ("Data/levels/l2.lvl", 9001), ("game2.xbe", None), ("emptydir/", None)]


def damaged(good, out):
    """One bad thing each: a link to nowhere in media/, the root's first link (half the disc hangs from it), a name in
    media/ no path can hold, a root entry whose left child is itself, Data/ listing the root again,
    the root's declared size past the image's end or inside its last entry, the image cut inside the last file."""
    with xdvdfs.Xiso(good) as iso:
        table = lambda e: iso.base + e.sector * 2048                       # noqa: E731
        media, data = table(iso.find("media")), table(iso.find("Data"))
        root = iso.base + iso.root_sector * 2048
        root_ref = struct.pack("<II", iso.root_sector, iso.root_size)
    with open(good, "rb") as f:
        img = f.read()

    def entries(t):                 # (offset, left, right, name) of each entry of a one-sector table
        off = 0
        while img[t + off:t + off + 4] != b"\xff" * 4 and off < 2048:
            left, right, n = struct.unpack_from("<HH", img, t + off) + (img[t + off + 13],)
            yield t + off, left, right, img[t + off + 14:t + off + 14 + n]
            off += (14 + n + 3) & ~3

    leaf = next(o for o, left, right, _ in entries(media) if not left and not right)
    name = next(o for o, _, _, n in entries(media) if n == b"outro.bik")
    loop = next(o for o, left, right, _ in entries(root) if not left and not right)
    size_at = iso.base + 32 * 2048 + 0x18                      # the volume descriptor's root size
    last = max(o for o, _, _, _ in entries(root))
    levels = next(o for o, _, _, n in entries(data) if n == b"levels")
    for kind, at, new in (("link", leaf, b"\xff\xff"), ("branch", root, b"\xff\xff"), ("name", name + 14 + 2, b"/"),
                          ("loop", loop, struct.pack("<H", (loop - root) // 4)), ("cycle", levels + 4, root_ref),
                          ("rootsize", size_at, struct.pack("<I", 8 << 20)),
                          ("short", size_at, struct.pack("<I", last - root + 6)), ("cut", None, None)):
        bad = bytearray(img[:-2048] if at is None else img)
        if at is not None:
            bad[at:at + len(new)] = new
        path = os.path.join(out, "damaged_%s.iso" % kind)
        with open(path, "wb") as f:
            f.write(bad)
        if kind != "short":     # that reader stops at the declared size
            with xdvdfs.Xiso(path) as iso:
                assert iso.read(iso.find("default.xbe"))[:4] == b"XBEH", kind


def main():
    out = os.path.abspath(sys.argv[1])
    game = os.path.join(out, "game")
    shutil.rmtree(game, ignore_errors=True)
    os.makedirs(game)
    for rel, size in TREE:
        p = os.path.join(game, *rel.strip("/").split("/"))
        if rel.endswith("/"):
            os.makedirs(p, exist_ok=True)
            continue
        os.makedirs(os.path.dirname(p), exist_ok=True)
        data = mkxbe.build() if rel.endswith(".xbe") else stream(rel, size)
        with open(p, "wb") as f:
            f.write(data)
    img = lambda n: os.path.join(out, n)                                   # noqa: E731
    mkxiso.build(game, img("game.iso"))
    mkxiso.build(game, img("game_redump.iso"), base=0x18300000)
    with open(img("game.iso"), "rb") as f:
        data = f.read()
    cso2 = mkcso.compress(data, "cso2")
    with open(img("game_v2.cso"), "wb") as f:
        f.write(cso2)
    with open(img("game_v1.cso"), "wb") as f:
        f.write(mkcso.compress(data, "cso1"))
    mkcso.write_split(data, img("game_split.iso"), 1024 * 1024, "dot")
    mkcso.write_split(cso2, img("game_cs.cso"), 1500 * 1024, "dot")
    damaged(img("game.iso"), out)


if __name__ == "__main__":
    main()
