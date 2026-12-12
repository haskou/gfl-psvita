#!/usr/bin/env python3
"""Compile the pinned/local Simplified Chinese avgtxt corpus into scene IR."""
from __future__ import annotations

import argparse
import json
import sys
import subprocess
from collections import Counter
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "src"))
from gflvn.assets import load_profiles
from gflvn.avgtxt import parse_script
from gflvn.ir import to_ir
from gflvn.localize import audit_scene, event_shape, localize_chapters, scene_id_from_path, shared_table_labels


def packed_json(package: Path, index: dict, key: str) -> dict:
    offset, size = index["files"][key]
    with (package / "data.gfpak").open("rb") as pack:
        pack.seek(offset)
        return json.loads(pack.read(size))


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--source", type=Path, default=ROOT / "research/gf-data-ch")
    parser.add_argument("--english", type=Path, default=ROOT / "research/gf-data-us")
    parser.add_argument("--package", type=Path, default=ROOT / "data/GFLVN0001")
    parser.add_argument("--out", type=Path, default=ROOT / "build/chinese")
    args = parser.parse_args()

    source_root = args.source.resolve()
    script_root = source_root / "asset/avgtxt"
    profiles_path = script_root / "profiles.txt"
    if not profiles_path.is_file():
        parser.error(f"missing Chinese profiles: {profiles_path}")
    package = args.package.resolve()
    manifest = json.loads((package / "manifest.json").read_text(encoding="utf-8"))
    index = json.loads((package / "pack_index.json").read_text(encoding="utf-8"))
    old_scene_ids = set(manifest["scenes"])
    mapped = {}
    duplicates = []
    for path in sorted(script_root.rglob("*.txt")):
        if path.name == "profiles.txt":
            continue
        scene_id = scene_id_from_path(path.relative_to(script_root).as_posix())
        if scene_id in mapped:
            duplicates.append(scene_id)
        mapped[scene_id] = path
    if duplicates:
        parser.error(f"duplicate Chinese scene IDs: {duplicates[:10]}")
    missing = sorted(old_scene_ids - mapped.keys())
    extra = sorted(mapped.keys() - old_scene_ids)
    if missing:
        parser.error(f"Chinese corpus is missing {len(missing)} package scenes: {missing[:12]}")

    output = args.out.resolve()
    if output == package or package in output.parents:
        parser.error("output must not be inside the source package")
    revision = subprocess.run(["git", "-C", str(source_root), "rev-parse", "HEAD"],
                              capture_output=True, text=True, check=False).stdout.strip() or None
    out_scenes = output / "scenes"
    out_scenes.mkdir(parents=True, exist_ok=True)
    profiles = load_profiles(profiles_path)
    image_keys = set(manifest["img"])
    audio_keys = set(manifest["aud"])
    reference_index = index
    shape_mismatches = []
    missing_images: Counter[str] = Counter()
    missing_audio: Counter[str] = Counter()
    warnings: Counter[str] = Counter()
    total_events = Counter()
    for scene_id in sorted(old_scene_ids):
        path = mapped[scene_id]
        text = path.read_text(encoding="utf-8-sig")
        document = parse_script(text, scene_id)
        scene = to_ir(document, profiles, language="zh-CN")
        scene["id"] = scene_id
        result = audit_scene(scene, image_keys, audio_keys)
        missing_images.update(result["images"])
        missing_audio.update(result["audio"])
        warnings.update(document["warnings"])
        total_events.update(event_shape(scene))
        old_key = f"scenes/{scene_id}.ir.json"
        old = packed_json(package, reference_index, old_key)
        if event_shape(scene) != event_shape(old):
            shape_mismatches.append({"id": scene_id,
                                     "zh": dict(Counter(event_shape(scene))),
                                     "reference": dict(Counter(event_shape(old)))})
        (out_scenes / f"{scene_id}.ir.json").write_text(
            json.dumps(scene, ensure_ascii=False, separators=(",", ":")), encoding="utf-8")

    tree = json.loads((package / "chapters.json").read_bytes())
    labels = shared_table_labels(args.english / "asset/table", source_root / "asset/table")
    localized_labels = localize_chapters(tree, labels)
    (output / "chapters.json").write_text(json.dumps(tree, ensure_ascii=False, separators=(",", ":")),
                                          encoding="utf-8")
    english_profile_file = args.english / "asset/avgtxt/profiles.txt"
    bg_index_differences = []
    if english_profile_file.is_file():
        en_profiles = load_profiles(english_profile_file)
        bg_index_differences = [f"bg_{i}" for i, (zh, en) in enumerate(zip(profiles, en_profiles))
                                if zh != en and f"bg_{i}" in image_keys]
    report = {
        "source": str(source_root),
        "source_revision": revision,
        "language": "zh-CN",
        "localized_menu_fields": localized_labels,
        "background_profile_name_differences": bg_index_differences,
        "package_scene_count": len(old_scene_ids),
        "compiled_scene_count": len(old_scene_ids),
        "extra_source_scene_count": len(extra),
        "extra_source_sample": extra[:40],
        "event_counts": dict(total_events),
        "event_shape_mismatch_count": len(shape_mismatches),
        "event_shape_mismatches": shape_mismatches,
        "missing_image_reference_counts": dict(missing_images.most_common()),
        "missing_audio_reference_counts": dict(missing_audio.most_common()),
        "parser_warning_count": sum(warnings.values()),
        "parser_warning_samples": warnings.most_common(40),
    }
    (args.out.resolve() / "localization-audit.json").write_text(
        json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({k: report[k] for k in (
        "source_revision", "package_scene_count", "compiled_scene_count",
        "extra_source_scene_count", "event_shape_mismatch_count",
        "parser_warning_count")}, ensure_ascii=False, indent=2))
    print(f"audit: {args.out.resolve() / 'localization-audit.json'}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
