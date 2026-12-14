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
    assert 'parse' not in SOURCE.split('json Player::paginateDialogue(', 1)[1].split('int Player::utf8Length', 1)[0]


def test_choice_advances_sprite_entrance_without_input():
    choice = SOURCE.split("while (!chosen && running)", 1)[1].split("if (chosen) activeBranch", 1)[0]
    assert "stageMotionActive(now)" in choice
    assert "moving || wasStageMoving" in choice
    assert "drawAll(sayPage, sayEv)" in choice


def test_scene_loading_is_presented_before_io_and_skipped_for_auto_runs():
    load = SOURCE.split("bool loadScene(", 1)[1].split("bool chinese", 1)[0]
    assert load.index("if (!autoAdvance) drawSceneLoading();") < load.index("scene = loadJson(path);")
    assert "paginateDialogue(" not in load and "preparedDialogue.assign(" in load
    draw = SOURCE.split("void Player::drawSceneLoading()", 1)[1].split("void Player::drawAll(", 1)[0]
    assert "SDL_RenderClear(ren)" in draw
    assert 'tr("Loading story…", u8"正在加载剧情…")' in draw
    assert "SDL_RenderPresent(ren)" in draw
    assert "SDL_Delay" not in draw
    assert "IMG_Load" not in draw
    menu = SOURCE.split("int Player::pickScene(", 1)[1].split("static std::pair<int, int>", 1)[0]
    assert "drawSceneLoading" not in menu


def test_cjk_line_that_fits_is_measured_once_without_prefix_scans():
    wrap = SOURCE.split('std::vector<std::string> Player::wrapText(', 1)[1].split('const json* Player::dialoguePages', 1)[0]
    fast = wrap.index('TTF_SizeUTF8(face, text.c_str(), &fullWidth, nullptr)')
    assert fast < wrap.index('for (size_t at = 0;')
    assert 'return {text};' in wrap[fast:wrap.index('for (size_t at = 0;')]


def test_dialogue_is_prepared_only_at_its_story_event_and_script_cache_is_lazy():
    run = SOURCE.split('int Player::run()', 1)[1].split('bool Player::playStartup()', 1)[0]
    assert run.index('if (ev.contains("gate")') < run.index('prepareDialogueEvent(pc);')
    script = SOURCE.split('void Player::drawScript()', 1)[1].split('int Player::toolbarHit', 1)[0]
    assert 'if (!scriptLinesReady)' in script
    assert 'paginateDialogue(ev)' in script


def test_typewriter_measures_same_prefix_only_once_and_skips_unchanged_frames():
    prefix = SOURCE.split('void Player::drawTextPrefix(', 1)[1].split('void Player::drawDialog', 1)[0]
    assert 'if (revealFace != face || revealText != text || revealChars != visible)' in prefix
    assert 'nextVisible != visibleChars || (animatedScene && now - lastFrameAt >= 33)' in SOURCE


def test_all_dialogue_font_sizes_reuse_memory_backing():
    source = (ROOT / 'runtime/font_source.h').read_text(encoding='utf-8')
    assert 'SDL_RWFromConstMem' in source and 'TTF_OpenFontRW(rw, 1, pixels)' in source
    assert source.index('std::vector<unsigned char> bytes;') < source.index('std::map<int, Face> faces;')
    setup = SOURCE.split('void Player::setup(', 1)[1].split('int Player::run()', 1)[0]
    assert setup.index('cjkFonts.buffer();') < setup.index('cjkFont = cjkFonts.open(20);')
    assert '(cjk ? cjkFonts : latinFonts).open(px)' in SOURCE
    assert 'text-raster-slow' in SOURCE and 'dialogue-paginate-slow' in SOURCE


if __name__ == "__main__":
    from tests.support import run_module_tests
    run_module_tests(globals())
