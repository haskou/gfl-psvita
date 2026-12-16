"""Menu animation and original-data compatibility checks."""
from tests.support import ROOT

SOURCE = (ROOT / "runtime/main.cpp").read_text(encoding="utf-8")
MENU = SOURCE.split("int Player::pickScene(", 1)[1].split("static std::pair<int, int>", 1)[0]


def test_menu_interpolates_only_during_selection_changes():
    assert "selectionMotion.retarget(" in MENU
    assert "dirty || animating" in MENU
    assert "animating ? 16" in MENU


def test_activity_menu_uses_static_base_and_overlay_only_during_motion():
    assert "MenuTexture base(" in MENU
    assert "menuBaseDirty || baseFirst != first" in MENU
    assert "SDL_SetRenderTarget(ren, menuBaseTexture)" in MENU
    assert "SDL_RenderCopy(ren, menuBaseTexture" in MENU


def test_preview_art_is_not_loaded_by_the_animation_overlay():
    overlay = MENU.split("const auto drawMenuSelectionOverlay", 1)[1].split("while (true)", 1)[0]
    assert "getTex(" not in overlay
    assert "previewPending && !heldDirection && !dirty && !animating" in MENU


def test_menu_search_maps_results_to_original_rows():
    assert "const int index = rows.at(row)" in MENU
    assert "toggleRead(descendants[rows[sel]])" in MENU
    assert "SDL_PointInRect(&pointer, &searchBox)" in MENU
    assert "if (searchFocused && !SDL_IsScreenKeyboardShown(win)) closeSearch(false);" in MENU


def test_touch_uses_visible_row_bounds():
    assert "SDL_PointInRect(&pointer, &visibleList)" in MENU


def test_title_is_optional_loose_art_not_a_manifest_requirement():
    assert 'mediaRoot() + "/title.jpg"' in SOURCE
    assert "if (titlePage && !artTexture)" in MENU


if __name__ == "__main__":
    from tests.support import run_module_tests
    run_module_tests(globals())
