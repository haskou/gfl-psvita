"""Vita button hints follow the controls actually offered by each screen."""
from tests.support import ROOT

SOURCE = (ROOT / "runtime/main.cpp").read_text(encoding="utf-8")


def test_menu_hints_share_read_action_and_stay_out_of_cached_background():
    menu = SOURCE.split("int Player::pickScene(", 1)[1].split("static std::pair<int, int>", 1)[0]
    base, overlay = menu.split("const auto drawMenuSelectionOverlay", 1)
    overlay = overlay.split("while (true)", 1)[0]
    assert "drawButtonHints" not in base
    assert "Square: mark read" not in base
    assert "!descendants[rows[sel]].empty()" in base
    assert "if (canMarkRead())" in base and "if (canMarkRead())" in overlay
    assert "if (allowBack)" in overlay
    assert "if (count)" in overlay
    assert 'std::to_string(count)' in overlay
    assert "getTex(" not in overlay


def test_story_hints_prioritize_modal_and_choice_and_hide_in_clean_view():
    draw = SOURCE.split("void Player::drawAll(", 1)[1].split("void Player::drawChoices(", 1)[0]
    footer = draw.split("if (showScript) drawScript();", 1)[1].split("SDL_RenderPresent", 1)[0]
    assert "if (showLog || showScript)" in footer
    assert "else if (!storyUiHidden)" in footer
    assert "if (choiceEv)" in footer
    for key, label in (("Dpad", "Scroll"), ("Circle", "Close"), ("Cross", "Continue"),
                       ("Square", "History"), ("Triangle", "Auto"), ("Circle", "Hide UI"),
                       ("Start", "Menu"), ("Cross", "Confirm")):
        assert f'HintButton::{key}, tr("{label}",' in footer


def test_skip_hint_only_appears_during_op_frames():
    startup = SOURCE.split("bool Player::playStartup()", 1)[1].split("const Tex* Player::loadTitleArt", 1)[0]
    assert 'if (showSkipHint) drawButtonHints' in startup
    splash, op = startup.split("StartupVideo video;", 1)
    assert 'present(texture, nullptr, false)' in splash
    assert 'present(textures[0].get(), &screen, true)' in op
    assert 'present(textures[slot].get(), &screen, true)' in op
    assert 'HintButton::Touch, tr("Touch to skip",' in startup
    assert 'HintButton::Circle, tr("Skip",' in startup


if __name__ == "__main__":
    from tests.support import run_module_tests
    run_module_tests(globals())
