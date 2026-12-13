"""Guard the runtime boundaries for stage fallback and dialogue pages."""
from tests.support import ROOT

SOURCE = (ROOT / "runtime/main.cpp").read_text(encoding="utf-8")


def test_empty_dialogue_does_not_skip_the_rest_of_a_frame():
    dialog = SOURCE.split("if (!storyUiHidden && sayEv", 1)[1].split("if (choiceEv) drawChoices();", 1)[0]
    assert "return;" not in dialog
    assert "dialoguePages(" in dialog


def test_missing_sprite_and_empty_say_log_failing_event():
    assert 'logStoryIssue("sprite fallback", eventIndex, detail)' in SOURCE
    assert 'logStoryIssue("empty dialogue", pc)' in SOURCE
    assert 'const auto* pages = dialoguePages(ev);' in SOURCE


def test_pagination_and_drawing_share_the_same_text_viewport():
    assert SOURCE.count("dialogueBodyLineCapacity(") >= 3
    assert 'const auto lines = wrapText(plain, dialogueBodyWidth, face);' in SOURCE
    assert 'parse' not in SOURCE.split('void Player::prepareDialogue()', 1)[1].split('int Player::utf8Length', 1)[0]


def test_choice_advances_sprite_entrance_without_input():
    choice = SOURCE.split("while (!chosen && running)", 1)[1].split("if (chosen) activeBranch", 1)[0]
    assert "stageMotionActive(now)" in choice
    assert "moving || wasStageMoving" in choice
    assert "drawAll(sayPage, sayEv)" in choice


def test_scene_loading_is_presented_before_io_and_skipped_for_auto_runs():
    load = SOURCE.split("bool loadScene(", 1)[1].split("bool chinese", 1)[0]
    assert load.index("if (!autoAdvance) drawSceneLoading();") < load.index("scene = loadJson(path);")
    assert load.index("drawSceneLoading();") < load.index("prepareDialogue();")
    draw = SOURCE.split("void Player::drawSceneLoading()", 1)[1].split("void Player::drawAll(", 1)[0]
    assert "SDL_RenderClear(ren)" in draw
    assert 'tr("Loading story…", u8"正在加载剧情…")' in draw
    assert "SDL_RenderPresent(ren)" in draw
    assert "SDL_Delay" not in draw
    assert "IMG_Load" not in draw
    menu = SOURCE.split("int Player::pickScene(", 1)[1].split("static std::pair<int, int>", 1)[0]
    assert "drawSceneLoading" not in menu


if __name__ == "__main__":
    from tests.support import run_module_tests
    run_module_tests(globals())
