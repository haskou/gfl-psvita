"""Checks for the startup asset contract and Vita package identity."""
import io
import struct
from pathlib import Path
from tempfile import TemporaryDirectory

from tests.support import ROOT


def test_vita_data_folder_is_independent_of_the_install_title_id():
    source = (ROOT / "runtime/main.cpp").read_text(encoding="utf-8")
    assert 'static constexpr const char* vitaData = "ux0:data/GirlsFrontline";' in source
    assert 'static constexpr const char* vitaData = "ux0:data/GFLVN0001";' in source
    assert 'std::string root = vitaData;' in source
    assert 'const std::string saveDir = vitaData;' in source


def test_data_check_runs_before_player_and_packages_the_bilingual_screen():
    source = (ROOT / "runtime/main.cpp").read_text(encoding="utf-8")
    main = source.split("int main(int argc", 1)[1]
    assert main.index("validateDataPack(root, startupData)") < main.index("Player p(root")
    assert main.index("showDataPackWarning(") < main.index("Player p(root")
    assert 'app0:/ui/data-pack-required.png' in source
    script = (ROOT / "tools/vita/build_vita_test.sh").read_text(encoding="utf-8")
    assert '"$ROOT/runtime/ui/data-pack-required.png=ui/data-pack-required.png"' in script
    art = (ROOT / "runtime/ui/data-pack-required.png").read_bytes()
    assert art[:8] == b"\x89PNG\r\n\x1a\n"
    assert struct.unpack_from(">II", art, 16) == (960, 544)


def test_frame_index_has_absolute_offsets_and_length():
    from tools.packaging.prepare_startup import write_video
    stream = io.BytesIO()
    write_video(stream, [b"abc", b"12345"], 24, 1)
    data = stream.getvalue()
    assert struct.unpack_from("<4sIII", data) == (b"GFOP", 24, 1, 2)
    assert struct.unpack_from("<3I", data, 16) == (28, 31, 36)
    assert data[28:] == b"abc12345"


def test_backup_accepts_frame_index_and_rejects_a_truncated_video():
    from tools.packaging.backup_startup import validate_op
    from tools.packaging.prepare_startup import write_video

    with TemporaryDirectory() as temp:
        op = Path(temp) / "op.gfop"
        with op.open("wb") as stream:
            write_video(stream, [b"\xff\xd8frame\xff\xd9"], 24, 1)
        assert validate_op(op) == 1
        op.write_bytes(op.read_bytes()[:-1])
        try:
            validate_op(op)
        except ValueError as exc:
            assert "offset" in str(exc)
        else:
            raise AssertionError("accepted an OP with a truncated frame")


def test_test_package_keeps_save_identity_and_uses_the_requested_title():
    script = (ROOT / "tools/vita/build_vita_test.sh").read_text(encoding="utf-8")
    assert "TITLE_ID=GFLVN0002" in script
    assert "GFL Story External" in script
    assert '"$WORK/sce_sys=sce_sys"' in script


def test_splash_has_three_second_fade_in_four_second_hold_and_three_second_fade_out():
    source = (ROOT / "runtime/main.cpp").read_text(encoding="utf-8")
    assert "fadeSplash(still.get(), 3000, true)" in source
    assert "waitSplash(4000)" in source
    assert "fadeSplash(still.get(), 3000, false)" in source


def test_startup_precedes_title_and_title_music_is_started_in_the_menu():
    source = (ROOT / "runtime/main.cpp").read_text(encoding="utf-8")
    assert source.index("!p.playStartup()") < source.index("int categoryIndex = p.pickScene")
    menu = source.split("int Player::pickScene(", 1)[1].split("static std::pair<int, int>", 1)[0]
    assert "startTitleMusic();" in menu
    assert 'Mix_PlayMusic(curMusic, loops)' in source


def test_public_release_version_agrees_across_package_and_logger():
    metadata = (ROOT / "pyproject.toml").read_text(encoding="utf-8")
    assert 'version = "0.12.0"' in metadata.split("[project]", 1)[1].split("[project.urls]", 1)[0]
    script = (ROOT / "tools/vita/build_vita_test.sh").read_text(encoding="utf-8")
    assert "TITLE_ID=GFLVN0002" in script and "APP_VER=00.12" in script
    assert "GFLVN0002-v0.12.0.vpk" in script
    log = (ROOT / "runtime/runtime_log.cpp").read_text(encoding="utf-8")
    assert "BOOT GFLVN runtime 00.12" in log


if __name__ == "__main__":
    from tests.support import run_module_tests
    run_module_tests(globals())
