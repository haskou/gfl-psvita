"""Helpers for producing a local Chinese story pack from avgtxt scripts."""
from __future__ import annotations

from collections import defaultdict
from pathlib import Path, PurePosixPath
import re


def scene_id_from_path(path: str) -> str:
    """Map an asset/avgtxt relative path to the repository's stable scene ID."""
    rel = str(PurePosixPath(path).with_suffix(""))
    parts = rel.split("/")
    if len(parts) == 1:
        stem = parts[0].rstrip(".")
        return "neg__" + stem[1:] if stem.startswith("-") else "main__" + stem
    return "__".join(parts).rstrip(".")


def audit_scene(scene: dict, image_keys: set[str], audio_keys: set[str]) -> dict:
    """Report CN scene references absent from the supplied, unchanged assets."""
    missing_images: set[str] = set()
    missing_audio: set[str] = set()
    for event in scene.get("events", []):
        kind = event.get("t")
        if kind == "bg" and event.get("id") not in image_keys:
            missing_images.add(event["id"])
        if kind in {"say", "choice"}:
            sprites = ([(entry["char"], entry["expr"]) for entry in event["stage"]]
                       if "stage" in event else event.get("chars", []))
            for char, expr in sprites:
                key = f"spr_{char}_{expr}"
                if key not in image_keys:
                    missing_images.add(key)
        if kind == "music" and event.get("id") not in audio_keys:
            missing_audio.add(event["id"])
        if kind == "sfx" and event.get("id") not in audio_keys:
            missing_audio.add(event["id"])
    return {"images": sorted(missing_images), "audio": sorted(missing_audio)}


def event_shape(scene: dict) -> list[str]:
    """The event-type sequence is a useful guard against parser/source drift."""
    return [event.get("t", "") for event in scene.get("events", [])]


def shared_table_labels(english: Path, chinese: Path) -> dict[str, str]:
    """Only map labels with an unambiguous shared resource key."""
    def read(path: Path) -> dict[str, str]:
        if not path.is_file():
            return {}
        result = {}
        # Some EN tables have legacy bytes. Ignore those rows instead of
        # fabricating an English key or corrupting the Chinese label.
        for line in path.read_text(encoding="utf-8-sig", errors="surrogateescape").splitlines():
            if any(0xDC80 <= ord(c) <= 0xDCFF for c in line):
                continue
            key, sep, value = line.partition(",")
            if sep:
                result[key] = value.replace("//c", ",").strip()
        return result

    labels = defaultdict(set)
    for table in ("story_util", "story_playback", "mission", "gun", "npc", "sangvis", "skin"):
        en, zh = read(english / f"{table}.txt"), read(chinese / f"{table}.txt")
        for key in en.keys() & zh.keys():
            if en[key] and any("\u3400" <= c <= "\u9fff" for c in zh[key]):
                labels[en[key]].add(zh[key])
    return {key: next(iter(values)) for key, values in labels.items() if len(values) == 1}


def localize_chapters(tree: dict, labels: dict[str, str]) -> int:
    fixed = {
        "Main Story": "\u4e3b\u7ebf\u5267\u60c5", "Minor Events": "\u5c0f\u578b\u6d3b\u52a8",
        "Collab Events": "\u8054\u52a8\u6d3b\u52a8", "Griffin Memories": "\u683c\u91cc\u82ac\u56de\u5fc6",
        "Neural Upgrades": "\u5fc3\u667a\u5347\u7ea7", "Anniversary": "\u5468\u5e74\u5e86",
        "Skin Stories": "\u88c5\u626e\u5267\u60c5", "Additional Stories": "\u989d\u5916\u5267\u60c5",
        "Prologue": "\u5e8f\u7ae0", "Dolls": "\u4eba\u5f62", "Humans": "\u4eba\u7c7b",
        "Sangvis Ferri": "\u94c1\u8840", "Other": "\u5176\u4ed6", "Normal": "\u666e\u901a",
        "Emergency": "\u7d27\u6025", "Night": "\u591c\u6218",
    }
    changed = 0

    def translate(value: str) -> str:
        if value in fixed:
            return fixed[value]
        if value in labels:
            return labels[value]
        if match := re.fullmatch(r"(Part|Section) (\d+)", value):
            return f"\u7b2c {match[2]} \u8282"
        if match := re.fullmatch(r"((?:EP\.|C\.E\.)\s*[0-9.]+)\s+(.*)", value):
            if match[2] in labels:
                return f"{match[1]} {labels[match[2]]}"
        return value

    def visit(node: dict) -> None:
        nonlocal changed
        for key in ("name", "label", "description"):
            if key in node:
                value = translate(node[key])
                changed += value != node[key]
                node[key] = value
        for key in ("categories", "chapters", "stories", "files"):
            for child in node.get(key, []):
                visit(child)
    visit(tree)
    return changed
