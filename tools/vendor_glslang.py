#!/usr/bin/env python3
"""Checks third_party/glslang against upstream's archive (third_party/glslang/README.md has its address).

    tools/vendor_glslang.py glslang.tar.gz

The archive must have the SHA-256 the README gives, and every file of the copy but ours must be the archive's."""
import hashlib
import pathlib
import re
import sys
import tarfile

HERE = pathlib.Path(__file__).resolve().parent.parent / "third_party" / "glslang"
OURS = {"CMakeLists.txt", "README.md", "glslang/build_info.h"}


def main():
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    data = pathlib.Path(sys.argv[1]).read_bytes()
    want = re.search(r"SHA-256\s+`([0-9a-f]{64})`", (HERE / "README.md").read_text()).group(1)
    got = hashlib.sha256(data).hexdigest()
    if got != want:
        sys.exit(f"{sys.argv[1]}: SHA-256 {got}, the README says {want}")
    bad = count = 0
    with tarfile.open(sys.argv[1]) as tar:
        root = tar.getnames()[0].split("/")[0]
        for path in sorted(p for p in HERE.rglob("*") if p.is_file()):
            name = path.relative_to(HERE).as_posix()
            if name in OURS:
                continue
            count += 1
            try:
                same = tar.extractfile(f"{root}/{name}").read() == path.read_bytes()
            except KeyError:
                same = False
            if not same:
                bad += 1
                print(f"differs from upstream: {name}")
    print(f"{count} files checked, {bad} differ")
    return bad != 0


if __name__ == "__main__":
    sys.exit(main())
