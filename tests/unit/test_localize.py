#!/usr/bin/env python3
"""Tests for localized scene identity and reference auditing."""

import sys

from tests.support import ROOT

sys.path.insert(0, str(ROOT / "src"))
from gflvn.localize import audit_scene, event_shape, scene_id_from_path


def test_scene_ids_preserve_negative_campaigns_and_directories():
    assert scene_id_from_path("-1-2-3.txt") == "neg__1-2-3"
    assert scene_id_from_path("anniversary/-2.txt") == "anniversary__-2"
    assert scene_id_from_path("startavg/start0.txt") == "startavg__start0"


def test_asset_audit_checks_background_sprite_music_and_sfx():
    scene = {"events": [
        {"t": "bg", "id": "bg_1"},
        {"t": "say", "chars": [["m4a1", 0]]},
        {"t": "music", "id": "bgm_theme"},
        {"t": "sfx", "id": "se_click"},
    ]}
    assert audit_scene(scene, {"bg_1", "spr_m4a1_0", "bgm_theme"}, {"bgm_theme"}) == {
        "images": [], "audio": ["se_click"]
    }


def test_event_shape_exposes_parser_semantic_drift():
    assert event_shape({"events": [{"t": "bg"}, {"t": "say"}]}) == ["bg", "say"]


if __name__ == "__main__":
    from tests.support import run_module_tests
    run_module_tests(globals())
