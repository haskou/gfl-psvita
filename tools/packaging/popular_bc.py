"""Select recurrent artwork for a bounded BC supplement to an existing pack."""
from __future__ import annotations

import argparse
from collections import Counter
import io
import json
from pathlib import Path

from tools.packaging.vita_bc import append_textures, storage_dimension


def scene_art(events: list[dict]) -> set[str]:
    """Count each image once per scene, even for long sequences of dialogue."""
    ids = {ev["id"] for ev in events if ev["t"] == "bg"}
    for event in events:
        for sprite in event.get("stage", []):
            ids.add(f"spr_{sprite['char']}_{sprite.get('expr', 0)}")
    return ids


def select(pack: Path, budget: int) -> list[str]:
    from PIL import Image

    index = json.loads((pack / "pack_index.json").read_bytes())
    files = index["files"]
    images = json.loads((pack / "manifest.json").read_bytes())["img"]
    usage = Counter()
    selected = []
    with (pack / "data.gfpak").open("rb") as source:
        def read(name):
            offset, length = files[name]
            source.seek(offset)
            return source.read(length)

        for name in files:
            if name.endswith(".ir.json"):
                usage.update(scene_art(json.loads(read(name))["events"]))
        room = 1_999_999_999 - index["size"]
        for key in sorted(usage, key=lambda item: (-usage[item], item)):
            if key not in images:
                continue
            path = images[key].removeprefix("assets/")
            if path + ".vbc" in files:
                continue
            with Image.open(io.BytesIO(read(path))) as image:
                if max(image.size) > 2048 or min(image.size) < 128:
                    continue
                alpha = image.convert("RGBA").getchannel("A").getextrema()[0] < 255
                size = storage_dimension(image.width) * storage_dimension(image.height)
                if not alpha:
                    size //= 2
            # Keep the original when padding or compression would make a
            # native upload disproportionately expensive to read from storage.
            if size > budget or size + 16 > room or size > files[path][1] * 8:
                continue
            selected.append(key)
            budget -= size
            room -= size + 16
            if budget < 65536:
                break
    return selected


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--pack", type=Path, required=True)
    parser.add_argument("--out", type=Path, required=True)
    parser.add_argument("--mib", type=int, default=240, help="BC block budget in MiB")
    args = parser.parse_args()
    if args.mib <= 0:
        parser.error("--mib must be positive")
    ids = select(args.pack, args.mib * 1024**2)
    report = append_textures(args.pack, args.out, ids)
    print(f"Added {len(report)} native textures in {args.out}")
