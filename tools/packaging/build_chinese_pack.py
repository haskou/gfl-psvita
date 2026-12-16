#!/usr/bin/env python3
"""Create a separate pack with Chinese IR, copying all original assets unchanged."""
from __future__ import annotations

import argparse
import json
import shutil
from pathlib import Path


def build(reference: Path, scenes_dir: Path, output: Path) -> None:
    reference, output = reference.resolve(), output.resolve()
    if output == reference or reference in output.parents:
        raise ValueError("output must not be inside the source package")
    manifest = json.loads((reference / "manifest.json").read_text(encoding="utf-8"))
    old_index = json.loads((reference / "pack_index.json").read_text(encoding="utf-8"))
    replacements = {}
    for scene_id in manifest["scenes"]:
        key = f"scenes/{scene_id}.ir.json"
        path = scenes_dir / f"{scene_id}.ir.json"
        if not path.is_file():
            raise FileNotFoundError(path)
        replacements[key] = path
    absent = replacements.keys() - old_index["files"].keys()
    if absent:
        raise ValueError(f"reference pack is missing {len(absent)} indexed scenes")
    output.mkdir(parents=True, exist_ok=True)
    temp_pack = output / "data.gfpak.tmp"
    new_files = {}
    offset = 0
    with (reference / "data.gfpak").open("rb") as src, temp_pack.open("wb") as dst:
        for key in sorted(old_index["files"]):
            new_files[key] = [offset, 0]
            if key in replacements:
                with replacements[key].open("rb") as replacement:
                    shutil.copyfileobj(replacement, dst, 1024 * 1024)
                size = replacements[key].stat().st_size
            else:
                old_offset, size = old_index["files"][key]
                src.seek(old_offset)
                remaining = size
                while remaining:
                    chunk = src.read(min(1024 * 1024, remaining))
                    if not chunk:
                        raise IOError(f"truncated source pack while copying {key}")
                    dst.write(chunk)
                    remaining -= len(chunk)
            new_files[key][1] = size
            offset += size
            if offset >= 2_000_000_000:
                raise ValueError("localized pack exceeds the Vita seek limit")
    temp_pack.replace(output / "data.gfpak")
    manifest["language"] = "zh-CN"
    (output / "manifest.json").write_text(json.dumps(manifest, ensure_ascii=False,
                                                     separators=(",", ":")), encoding="utf-8")
    local_tree = scenes_dir.parent / "chapters.json"
    if not local_tree.is_file():
        raise FileNotFoundError(local_tree)
    shutil.copyfile(local_tree, output / "chapters.json")
    (output / "pack_index.json").write_text(json.dumps(
        {"version": old_index["version"], "size": offset, "files": new_files},
        separators=(",", ":")), encoding="utf-8")
    print(f"localized pack: {len(replacements)} scenes, {offset} bytes -> {output}")


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", type=Path, default=Path("data/GFLVN0001"))
    parser.add_argument("--scenes", type=Path, default=Path("build/chinese/scenes"))
    parser.add_argument("--out", type=Path, default=Path("build/chinese/pack"))
    args = parser.parse_args()
    build(args.reference.resolve(), args.scenes.resolve(), args.out.resolve())
