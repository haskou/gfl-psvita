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


if __name__ == "__main__":
    from tests.support import run_module_tests
    run_module_tests(globals())
