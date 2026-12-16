#!/usr/bin/env python3
"""Validate and archive the four optional Vita startup assets."""

import argparse
import hashlib
import struct
from pathlib import Path
from zipfile import ZIP_STORED, ZipFile

NAMES = ("splash.png", "op.gfop", "op.ogg", "title.ogg")


def validate_op(path: Path) -> int:
    size = path.stat().st_size
    with path.open("rb") as stream:
        header = stream.read(16)
        if len(header) != 16:
            raise ValueError("truncated GFOP header")
        magic, numerator, denominator, count = struct.unpack("<4sIII", header)
        if (magic != b"GFOP" or not 1 <= denominator <= 1001
                or not denominator <= numerator <= 60 * denominator or not 1 <= count <= 10_000):
            raise ValueError("invalid GFOP header")
        header_end = 16 + 4 * (count + 1)
        table = stream.read(header_end - 16)
        if len(table) != header_end - 16 or not header_end < size < 2_000_000_000:
            raise ValueError("invalid GFOP offset table size")
        offsets = struct.unpack(f"<{count + 1}I", table)
        if offsets[0] != header_end or offsets[-1] != size:
            raise ValueError("invalid GFOP start or end offset")
        for start, end in zip(offsets, offsets[1:]):
            if not 4 <= end - start <= 512 * 1024:
                raise ValueError("invalid GFOP frame offset")
            stream.seek(start)
            if stream.read(2) != b"\xff\xd8":
                raise ValueError("missing JPEG start marker in GFOP frame")
            stream.seek(end - 2)
            if stream.read(2) != b"\xff\xd9":
                raise ValueError("missing JPEG end marker in GFOP frame")
    return count


def backup(source: Path, output: Path) -> None:
    files = [source / name for name in NAMES]
    for path in files:
        if path.is_symlink() or not path.is_file():
            raise ValueError(f"missing or invalid startup file: {path}")
    splash, op, op_sound, title_sound = files
    with splash.open("rb") as stream:
        if stream.read(24) != b"\x89PNG\r\n\x1a\n" + struct.pack(">I4sII", 13, b"IHDR", 960, 544):
            raise ValueError("splash.png must be a 960x544 PNG")
    frames = validate_op(op)
    for path in (op_sound, title_sound):
        with path.open("rb") as stream:
            if stream.read(5) != b"OggS\x00":
                raise ValueError(f"not an Ogg audio file: {path}")

    output.mkdir(parents=True, exist_ok=True)
    archive = output / "startup-backup.zip"
    checksums = []
    with ZipFile(archive, "w", compression=ZIP_STORED) as bundle:
        for path in files:
            name = f"startup/{path.name}"
            digest = hashlib.sha256()
            with path.open("rb") as stream, bundle.open(name, "w") as entry:
                for chunk in iter(lambda: stream.read(1024 * 1024), b""):
                    digest.update(chunk)
                    entry.write(chunk)
            checksums.append(f"{digest.hexdigest()}  {name}\n")
        bundle.writestr("SHA256SUMS", "".join(checksums))
    print(f"Archived {len(files)} startup files ({frames} OP frames) in {archive}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=Path("data/startup"))
    parser.add_argument("--out", type=Path, default=Path("build/startup-backup"))
    args = parser.parse_args()
    backup(args.source, args.out)
