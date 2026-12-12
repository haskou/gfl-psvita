#!/usr/bin/env python3
"""Build selected Vita BC1/BC3 textures from the user's installed asset pack."""
from __future__ import annotations

import argparse
import io
import json
import shutil
import struct
from pathlib import Path


def storage_dimension(value: int) -> int:
    if not 1 <= value <= 2048:
        raise ValueError("logical texture dimension must be 1..2048")
    return max(4, 1 << (value - 1).bit_length())


def swizzle(data: bytes, width: int, height: int, block_bytes: int) -> bytes:
    """Reorder whole BC blocks into Vita Morton order (Y in the low bit)."""
    if (min(width, height) < 1 or width & (width - 1) or height & (height - 1)
            or block_bytes not in {8, 16} or len(data) != width * height * block_bytes):
        raise ValueError("invalid swizzle dimensions or block data")
    tile = min(width, height)
    def spread(value: int) -> int:
        return sum(((value >> i) & 1) << (2 * i) for i in range(tile.bit_length() - 1))
    bits = [spread(i) for i in range(tile)]
    result = bytearray(len(data))
    for y in range(height):
        for x in range(width):
            tile_index = x // tile + y // tile
            dst = (tile_index * tile * tile + 2 * bits[x % tile] + bits[y % tile]) * block_bytes
            src = (y * width + x) * block_bytes
            result[dst:dst + block_bytes] = data[src:src + block_bytes]
    return bytes(result)


def make_texture(width: int, height: int, kind: int, blocks: bytes) -> bytes:
    bw, bh = storage_dimension(width) // 4, storage_dimension(height) // 4
    block_bytes = {1: 8, 3: 16}.get(kind, 0)
    return struct.pack("<4sIII", b"VBC1", width, height, kind) + swizzle(blocks, bw, bh, block_bytes)


def encode_image(data: bytes) -> bytes:
    from PIL import Image
    with Image.open(io.BytesIO(data)) as source:
        image = source.convert("RGBA")
    width, height = image.size
    w, h = storage_dimension(width), storage_dimension(height)
    alpha = image.getchannel("A").getextrema()[0] < 255
    kind, fourcc = (3, "DXT5") if alpha else (1, "DXT1")
    # Extend the last row/column to prevent sampling a black/transparent seam.
    padded = Image.new("RGBA", (w, h))
    padded.paste(image, (0, 0))
    if w > width:
        padded.paste(image.crop((width - 1, 0, width, height)).resize((w - width, height)), (width, 0))
    if h > height:
        padded.paste(padded.crop((0, height - 1, w, height)).resize((w, h - height)), (0, height))
    dds = io.BytesIO()
    padded.save(dds, format="DDS", pixel_format=fourcc)
    payload = dds.getvalue()
    if payload[:4] != b"DDS " or payload[84:88] != fourcc.encode("ascii"):
        raise ValueError("encoder did not emit expected BC format")
    return make_texture(width, height, kind, payload[128:])


def append_textures(pack: Path, output: Path, ids: list[str]) -> list[dict]:
    pack, output = pack.resolve(), output.resolve()
    if pack == output or pack in output.parents:
        raise ValueError("output must not be inside the source pack")
    manifest = json.loads((pack / "manifest.json").read_bytes())
    index = json.loads((pack / "pack_index.json").read_bytes())
    original = pack / "data.gfpak"
    if original.stat().st_size != index["size"]:
        raise ValueError("source pack size does not match its index")
    samples = []
    with original.open("rb") as src:
        for asset in dict.fromkeys(ids):
            rel = manifest["img"][asset].removeprefix("assets/")
            offset, size = index["files"][rel]
            if offset < 0 or size <= 0 or offset + size > index["size"]:
                raise ValueError(f"invalid packed image offset: {rel}")
            src.seek(offset)
            data = src.read(size)
            if len(data) != size:
                raise IOError(f"short image read: {rel}")
            texture = encode_image(data)
            samples.append((rel + ".vbc", texture, asset, size))
    if index["size"] + sum(len(x[1]) for x in samples) >= 2_000_000_000:
        raise ValueError("compressed variant exceeds Vita pack seek limit")
    output.mkdir(parents=True, exist_ok=True)
    tmp = output / "data.gfpak.tmp"
    report = []
    with original.open("rb") as src, tmp.open("wb") as dst:
        shutil.copyfileobj(src, dst, 1024 * 1024)
        for key, texture, asset, source_bytes in samples:
            index["files"][key] = [dst.tell(), len(texture)]
            dst.write(texture)
            _, w, h, kind = struct.unpack_from("<4sIII", texture)
            report.append({"asset": asset, "format": f"BC{kind}", "width": w, "height": h,
                           "data_bytes": len(texture) - 16, "original_file_bytes": source_bytes,
                           "rgba8888_bytes_unaligned": w * h * 4})
        index["size"] = dst.tell()
    tmp.replace(output / "data.gfpak")
    for filename in ("manifest.json", "chapters.json"):
        shutil.copyfile(pack / filename, output / filename)
    (output / "pack_index.json").write_text(json.dumps(index, separators=(",", ":")), encoding="utf-8")
    (output / "dxt-audit.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    return report


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pack", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("ids", nargs="+")
    args = parser.parse_args()
    print(json.dumps(append_textures(args.pack, args.out, args.ids), indent=2))
