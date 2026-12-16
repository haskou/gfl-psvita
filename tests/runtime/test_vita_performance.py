#!/usr/bin/env python3
"""Regression checks for storage-friendly Vita audio playback."""



from tests.support import ROOT
SOURCE = (ROOT / "runtime/main.cpp").read_text(encoding="utf-8")


def test_packed_music_is_buffered_before_mixer_streaming():
    assert "std::vector<uint8_t> musicBuffer;" in SOURCE
    assert "SDL_RWFromConstMem(musicBuffer.data()" in SOURCE
    assert "Mix_LoadMUS_RW(memory, 1)" in SOURCE
    assert "Mix_LoadMUS_RW(packed" not in SOURCE


def test_music_buffer_outlives_and_is_released_after_the_track():
    stop_body = SOURCE.split("void Player::stopMusic()", 1)[1].split(
        "void Player::playMusic", 1
    )[0]
    assert stop_body.index("Mix_FreeMusic(curMusic)") < stop_body.index(
        "musicBuffer.clear()"
    )


def test_audio_buffer_absorbs_short_image_decode_spikes():
    assert "Mix_OpenAudio(44100, MIX_DEFAULT_FORMAT, 2, 4096)" in SOURCE


def test_menu_waits_for_input_or_repeat_deadline():
    menu = SOURCE.split("int Player::pickScene(", 1)[1].split("static std::pair<int, int>", 1)[0]
    assert "SDL_WaitEventTimeout" in menu
    assert "SDL_Delay(heldDirection ? 10 : 75)" not in menu
    assert "nextRepeatAt - beforeWait" in menu


def test_typewriter_uses_the_same_cached_texture_as_full_text():
    helpers = SOURCE.split("void Player::drawText(", 1)[1].split("void Player::drawDialog", 1)[0]
    assert helpers.count("getTextTexture(") >= 2
    assert "TTF_RenderUTF8_Blended" not in helpers
    assert "SDL_DestroyTexture" not in helpers


def test_vita_clocks_are_requested_once_at_boot_not_during_frames():
    assert '#include <psp2/power.h>' in SOURCE
    clocks = SOURCE.split("static void configureVitaClocks()", 1)[1].split("static const int SCREEN_W", 1)[0]
    for device, mhz in (("Arm",444), ("Gpu",222), ("Bus",222), ("GpuXbar",111)):
        call = f"scePowerSet{device}ClockFrequency({mhz})"
        assert SOURCE.count(call) == 1
        assert call in clocks
    main = SOURCE.split("int main(int argc",1)[1]
    assert main.count("configureVitaClocks();") == 1
    assert main.index("configureVitaClocks();") < main.index("validateDataPack(")
    assert SOURCE.count("configureVitaClocks();") == 1
    assert "scePowerSet" not in SOURCE.split("int Player::run()",1)[1].split("static void showDataPackWarning",1)[0]


def test_packed_sfx_uses_buffer_and_reuses_bounded_decoded_chunks():
    sfx = SOURCE.split('Mix_Chunk* Player::decodeSfx(', 1)[1].split('void Player::stopMusic()', 1)[0]
    assert 'SDL_RWFromConstMem' in sfx
    assert 'Mix_LoadWAV_RW(rw, 1)' in sfx and 'sfxCache.find(' in sfx
    assert 'sfxBytes > sfxBudget' in sfx
    assert 'Mix_Playing(channel) && Mix_GetChunk(channel)' in sfx
    assert SOURCE.count('liveSfx') == 0


def test_audio_lookahead_is_branch_aware_and_stops_at_choice():
    scan = SOURCE.split('void Player::warmStoryAudio(', 1)[1].split('bool Player::playStartupMusic(', 1)[0]
    assert 'i - pc <= 64' in scan
    assert 'ev.value("gate", branch) != branch' in scan
    assert 'if (type == "choice" || type == "end") break;' in scan
    assert 'sfxAhead.start(' in scan and 'musicAhead.start(' in scan
    assert 'warmStoryAudio(pc, activeBranch);' in SOURCE


def test_audio_prefetch_hands_off_only_matching_assets_and_keeps_fallback():
    assert 'sfxAhead.take(path, warmed)' in SOURCE
    assert 'musicAhead.take(path, musicBuffer)' in SOURCE
    assert 'else chunk = loadSfx(path);' in SOURCE
    assert 'musicBuffer = readPackedAudio(path, 128 * 1024 * 1024ULL);' in SOURCE
    assert SOURCE.index('finishAudioAhead();', SOURCE.index('int Player::run()')) < SOURCE.index('"scene-end scene="')


if __name__ == "__main__":
    from tests.support import run_module_tests

    run_module_tests(globals())
