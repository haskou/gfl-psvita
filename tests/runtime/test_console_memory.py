"""Guard the VitaDeck console route and the enlarged-memory package contract."""
from tests.support import ROOT

SOURCE = (ROOT / "runtime/main.cpp").read_text(encoding="utf-8")


def test_both_vita_packagers_request_plus_109_mib():
    for name in ("build_vita.sh", "build_vita_test.sh"):
        script = (ROOT / "tools/vita" / name).read_text(encoding="utf-8")
        assert "-d ATTRIBUTE2=12" in script, name


def test_vita_heap_is_a_real_strong_global_with_native_headroom():
    source = (ROOT / "runtime/vita_memory.cpp").read_text(encoding="utf-8")
    assert 'extern "C"' in source
    assert "_newlib_heap_size_user = 320u * 1024u * 1024u" in source
    assert "sceLibcHeapSize = 4u * 1024u * 1024u" in source
    assert "sceUserMainThreadStackSize = 2u * 1024u * 1024u" in source
    assert "sceKernelGetFreeMemorySize" in source
    assert "__attribute__((used))" in source


def test_console_starts_before_clocks_and_data_check():
    main = SOURCE.split("int main(int argc", 1)[1]
    assert main.index("gflvnlog::Session logs;") < main.index("configureVitaClocks();")
    assert "std::cerr" not in SOURCE and "std::cout" not in SOURCE
    assert "scene-read" in SOURCE and "scene-prepare" in SOURCE and "first-story-frame" in SOURCE


def test_console_bridge_has_no_network_or_file_transport():
    source = (ROOT / "runtime/runtime_log.cpp").read_text(encoding="utf-8")
    assert 'sceClibPrintf("%s", line)' in source
    assert "SDL_LogSetOutputFunction" in source
    assert "SDL_LOG_PRIORITY_INFO" in source
    for forbidden in ("fopen(", "std::ofstream", "sceNet", "socket(", "sendto("):
        assert forbidden not in source


def test_menu_logs_load_and_first_present_once_per_open():
    menu = SOURCE.split("int Player::pickScene(", 1)[1].split("static std::pair<int, int>", 1)[0]
    assert menu.index('"menu-open page="') < menu.index('startTitleMusic();') < menu.index('loadTitleArt()')
    assert menu.index('bool firstMenuFramePending = true;') < menu.index('while (true)')
    frame = menu.split('SDL_RenderPresent(ren);', 1)[1].split('if (rebuiltBase)', 1)[0]
    assert 'if (firstMenuFramePending)' in frame
    assert 'firstMenuFramePending = false;' in frame
    assert '"menu-first-frame page="' in frame and '" ms="' in frame
    assert menu.count('"menu-first-frame page="') == 1


def test_menu_confirms_use_one_log_for_keyboard_controller_and_touch():
    menu = SOURCE.split("int Player::pickScene(", 1)[1].split("static std::pair<int, int>", 1)[0]
    assert menu.count('"menu-select page="') == 1
    assert menu.count('return confirm(sel);') == 2
    assert 'return confirm(first + (pointerY - y0) / rowH);' in menu
    move = menu.split('const auto moveSelection', 1)[1].split('const auto beginRepeat', 1)[0]
    assert 'gflvnlog' not in move


def test_startup_and_scene_exit_report_outcome_and_time():
    main = SOURCE.split('int main(int argc', 1)[1]
    assert main.index('"startup-begin"') < main.index('!p.playStartup()') < main.index('"startup-end result=ready ms="')
    story = SOURCE.split('int Player::run()', 1)[1].split('bool Player::playStartup()', 1)[0]
    assert '"scene-end scene="' in story and '" outcome="' in story and '" play_ms="' in story


def test_vita_logging_is_console_only():
    for path in ('runtime/main.cpp', 'runtime/runtime_log.cpp', 'runtime/CMakeLists.txt',
                 'tools/vita/build_vita_test.sh'):
        text = (ROOT / path).read_text(encoding='utf-8')
        for marker in ('asset-timings.tsv', 'story-issues.tsv', 'GFLVN_VITA_CONSOLE_DIAG', 'GFLDG0001'):
            assert marker not in text, (path, marker)
    assert not (ROOT / 'runtime/console_diag.cpp').exists()
    assert 'SDL_Log("%s %s: read=' in SOURCE
    assert 'gflvn::replaceSave(progressPath, data.dump())' in SOURCE  # saves are not logs


def test_slow_story_samples_exclude_dialogue_input_wait():
    story = SOURCE.split('int Player::run()', 1)[1].split('bool Player::playStartup()', 1)[0]
    assert story.index('"story-slow-event scene="') < story.index('while (!chosen && running)')
    assert '"story-slow-frame scene="' in SOURCE and '" present_ms="' in SOURCE
    assert 'now - lastReport < 500' in SOURCE


if __name__ == "__main__":
    from tests.support import run_module_tests
    run_module_tests(globals())
