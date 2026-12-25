"""
XDVDFS (Xbox DVD File System) reader.

Enough of the format to list a disc image and pull files out of it -- which for
this toolkit means `default.xbe` and the occasional companion executable. See
docs/formats/disc-image.md for the format notes this implements.

Why this exists when xdvdfs-cli and extract-xiso both do the job: the pipeline's
first step is "get me the XBE", and requiring a Rust toolchain or a prebuilt
binary for it turns a five-line quickstart into a paragraph of setup. Reading a
tree of fixed-size directory entries is not worth a dependency.

Deliberately not implemented: writing, the video partition, and file timestamps.
Nothing in the pipeline reads them.

The image may be split into parts or compressed (.cso, .zso, .cci): tools/xiso/source.py reads its bytes (XBA-126).
"""

import os
import struct

try:
    from .source import Source, SourceError
except ImportError:                     # loaded as a top-level module (tests/xiso/make_fixtures.py's sys.path)
    from source import Source, SourceError

SECTOR = 2048
MAGIC = b"MICROSOFT*XBOX*MEDIA"

# A disc image may be a bare game partition, or carry a video partition in front
# of it. Rather than guess from the file size, probe the descriptor at each known
# game-partition base and take the one that has the magic.
#
#   0x00000000  bare game partition (what most tools emit)
#   0x0000FD90  some cracked/rebuilt images
#   0x00030600  redump-style, video partition first
#   0x0FD90000  full "xbox disc" layout
#   0x18300000  redump full-disc dump: the game partition follows the ~387 MB
#               DVD-video partition (magic lands at 0x18310000). Confirmed on the
#               Blinx / Conker / Fuzion Frenzy redump images.
#   0x02080000  Xbox 360 XGD3 discs (XBA-270; XGD2 uses 0x0FD90000 above), the game
#   0x0000FB20  partition's offset in a full dump, and two offsets of rebuilt Xbox 360
#   0x00020600  images: the list Xenia's disc image device probes (disc_image_device.cc)
BASE_CANDIDATES = (0x00000000, 0x0000FD90, 0x00030600, 0x0FD90000, 0x18300000, 0x02080000, 0x0000FB20, 0x00020600)

ATTR_DIRECTORY = 0x10


class DirEntry:
    __slots__ = ("name", "sector", "size", "attributes")

    def __init__(self, name, sector, size, attributes):
        self.name = name
        self.sector = sector
        self.size = size
        self.attributes = attributes

    @property
    def is_dir(self):
        return bool(self.attributes & ATTR_DIRECTORY)

    def __repr__(self):
        return "<%s %s %d bytes>" % (
            "dir" if self.is_dir else "file", self.name, self.size)


class XisoError(Exception):
    pass


class _Reader:
    """seek/read over a Source, for the code below that reads like a file."""

    def __init__(self, src):
        self.src = src
        self.pos = 0

    def seek(self, pos):
        self.pos = pos

    def read(self, n):
        try:
            data = self.src.read_at(self.pos, n)
        except SourceError as e:
            raise XisoError(str(e))
        self.pos += len(data)
        return data

    def close(self):
        self.src.close()


class Xiso:
    def __init__(self, path):
        self.path = path
        try:
            self.source = Source(path)
        except SourceError as e:
            raise XisoError(str(e))
        self._f = _Reader(self.source)
        self.base = self._find_base()
        self._f.seek(self.base + 32 * SECTOR)
        desc = self._f.read(SECTOR)
        if not desc.startswith(MAGIC):
            raise XisoError("no XDVDFS descriptor at base 0x%X" % self.base)
        self.root_sector, self.root_size = struct.unpack_from("<II", desc, 0x14)

    def close(self):
        self._f.close()

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()

    def _find_base(self):
        for base in BASE_CANDIDATES:
            try:
                self._f.seek(base + 32 * SECTOR)
            except OSError:
                continue
            if self._f.read(len(MAGIC)) == MAGIC:
                return base
        raise XisoError(
            "%s is not an XDVDFS image (no %s at sector 32 of any known "
            "partition base)" % (os.path.basename(self.path), MAGIC.decode()))

    def _read_at(self, sector, size):
        self._f.seek(self.base + sector * SECTOR)
        return self._f.read(size)

    def _read_dir(self, sector, size):
        """Parse one directory's entries.

        Entries form a binary tree, but they are also laid out contiguously
        within each 2048-byte sector, so a linear walk with per-sector resync
        reads all of them without following left/right offsets. That matters
        because a malformed or padded tree link would otherwise drop whole
        subtrees silently -- and losing a file quietly is worse than being slow.
        """
        data = self._read_at(sector, size)
        entries = []
        base = 0
        while base < len(data):
            chunk = data[base:base + SECTOR]
            off, links = 0, set()
            while off + 0x0E <= len(chunk):
                l, r, sec, sz, attr, nlen = struct.unpack_from(
                    "<HHIIBB", chunk, off)
                # 0xFFFF/0xFFFF padding, or a zero-length name: end of this
                # sector's entries.
                if (l == 0xFFFF and r == 0xFFFF) or nlen == 0:
                    break
                name = chunk[off + 0x0E:off + 0x0E + nlen]
                if len(name) < nlen:
                    break
                try:
                    name = name.decode("ascii")
                except UnicodeDecodeError:
                    break
                entries.append(DirEntry(name, sec, sz, attr))
                links.update((l * 4, r * 4))
                off += (0x0E + nlen + 3) & ~3   # 4-byte aligned
            base += SECTOR
            # Some discs' tables hold one more sector than their size says: the
            # entry that did not fit in the last one went there, and the link to
            # it still names the padding left behind (src/xiso, link_target).
            rest = chunk[off:]
            if (base == len(data) and rest and rest.count(0xFF) == len(rest)
                    and base - SECTOR + off in links):
                data += self._read_at(sector + base // SECTOR, SECTOR)
        return entries

    def listdir(self, path=""):
        """Entries in a directory. Empty path is the root."""
        sector, size = self.root_sector, self.root_size
        if path:
            for part in path.replace("\\", "/").strip("/").split("/"):
                match = next((e for e in self._read_dir(sector, size)
                              if e.name.lower() == part.lower() and e.is_dir),
                             None)
                if match is None:
                    raise XisoError("no such directory: %s" % path)
                sector, size = match.sector, match.size
        return self._read_dir(sector, size)

    def find(self, name, path=""):
        """One entry by name, case-insensitively. None if absent."""
        return next((e for e in self.listdir(path)
                     if e.name.lower() == name.lower()), None)

    def why_no_xbe(self):
        """What to tell the user of an image without default.xbe. An Xbox 360
        disc has the same file system, and default.xex in its place."""
        if self.find("default.xex") is not None:
            return "an Xbox 360 disc (default.xex), not an original Xbox one"
        return "no default.xbe in the image"

    def read(self, entry):
        return self._read_at(entry.sector, entry.size)

    def extract(self, entry, dest_path):
        os.makedirs(os.path.dirname(os.path.abspath(dest_path)), exist_ok=True)
        with open(dest_path, "wb") as out:
            remaining = entry.size
            self._f.seek(self.base + entry.sector * SECTOR)
            while remaining > 0:
                chunk = self._f.read(min(1 << 20, remaining))
                if not chunk:
                    raise XisoError("image truncated reading %s" % entry.name)
                out.write(chunk)
                remaining -= len(chunk)
        return dest_path

    def walk(self, path=""):
        """Yield (dirpath, entry) for every file, recursively."""
        for e in self.listdir(path):
            sub = (path + "/" + e.name).lstrip("/")
            if e.is_dir:
                yield from self.walk(sub)
            else:
                yield path, e
