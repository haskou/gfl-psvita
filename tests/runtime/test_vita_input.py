#!/usr/bin/env python3
"""Regression checks for Vita front/rear touch separation."""



from tests.support import ROOT
SOURCE = (ROOT / "runtime/main.cpp").read_text(encoding="utf-8")


def test_rear_touch_is_disabled_before_sdl_initializes():
    disable = 'SDL_setenv("VITA_DISABLE_TOUCH_BACK", "1", 1);'
    assert disable in SOURCE
    assert SOURCE.index(disable) < SOURCE.index("CHECK(SDL_Init(")


def test_touch_does_not_also_generate_mouse_clicks():
    assert 'SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");' in SOURCE


def test_only_the_front_touch_id_is_actionable():
    assert "event.tfinger.touchId == 1" in SOURCE
    # Flushing pending input is not an input handler.
    assert SOURCE.count("event.type != SDL_FINGERDOWN") == 1
    assert "if (canSkip && (isFrontFingerDown(event)" in SOURCE


def test_menu_dpad_navigates_without_opening_a_keyboard():
    menu = SOURCE.split("int Player::pickScene(", 1)[1].split("static std::pair<int, int>", 1)[0]
    assert "SDL_CONTROLLER_BUTTON_DPAD_UP) beginRepeat(-1)" in menu
    assert "SDL_CONTROLLER_BUTTON_DPAD_DOWN) beginRepeat(1)" in menu
    assert "SDL_CONTROLLER_BUTTON_Y" in menu
    assert "SDL_StartTextInput();" in menu
    assert SOURCE.index("sceAppUtilInit(") < SOURCE.index("CHECK(SDL_Init(")
    assert SOURCE.index("sceCommonDialogSetConfigParam(") < SOURCE.index("CHECK(SDL_Init(")


def test_story_circle_toggles_clean_view_and_square_opens_history():
    assert "storyUiHidden = !storyUiHidden;" in SOURCE
    assert "if (!storyUiHidden && sayEv" in SOURCE
    assert "if (!storyUiHidden && !showLog && !showScript) drawToolbar();" in SOURCE
    assert "e.cbutton.button == SDL_CONTROLLER_BUTTON_X ||" in SOURCE


def test_story_text_is_two_pixels_larger_without_growing_menu_text():
    assert "latinFonts.open(20)" in SOURCE
    assert "latinFonts.open(21)" in SOURCE
    assert "latinFonts.open(12)" in SOURCE
    assert "std::round(settings.fontSize * value / 50.0)" in SOURCE


if __name__ == "__main__":
    from tests.support import run_module_tests
    run_module_tests(globals())
