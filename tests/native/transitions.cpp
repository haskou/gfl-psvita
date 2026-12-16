// Exercise the real event loop against a loose scene without game assets.
#define main gflvn_main
#include "main.cpp"
#undef main
#include <cassert>

int main() {
    SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    SDL_setenv("XDG_DATA_HOME", "/tmp/gflvn-test", 1);
    const auto root = fs::temp_directory_path() / ("gflvn-" + std::to_string(SDL_GetPerformanceCounter()));
    fs::create_directory(root);
    std::ofstream(root / "manifest.json") << "{}";
    const auto scene = (root / "test.json").string();
    std::ofstream(scene) << R"({"events":[{"t":"bg","delay_ms":3000,"id":""},{"t":"end"}]})";
    Player player(root.string());
    player.setup();
    auto check = [&](SDL_Event event, int expected) {
        player.loadScene(scene);
        assert(SDL_PushEvent(&event) == 1);
        const auto start = SDL_GetTicks();
        assert(player.run() == expected);
        assert(SDL_GetTicks() - start < 1500);
    };
    SDL_Event event{};
    event.type = SDL_CONTROLLERBUTTONDOWN;
    event.cbutton.button = SDL_CONTROLLER_BUTTON_START;
    check(event, -2);
    event.cbutton.button = SDL_CONTROLLER_BUTTON_A;
    check(event, 0);
    event.type = SDL_QUIT;
    check(event, -1);
    // Search must return the original index, even with no matches at first.
    auto key = [](SDL_Keycode sym) {
        SDL_Event press{};
        press.type = SDL_KEYDOWN;
        press.key.keysym.sym = sym;
        assert(SDL_PushEvent(&press) == 1);
    };
    key(SDLK_f);
    SDL_Event text{};
    text.type = SDL_TEXTINPUT;
    SDL_strlcpy(text.text.text, "brAVox", sizeof(text.text.text));
    assert(SDL_PushEvent(&text) == 1);
    key(SDLK_BACKSPACE);
    key(SDLK_RETURN);
    key(SDLK_RETURN);
    assert(player.pickScene({"Alpha", "Charlie", "Bravo"}) == 2);
    fs::remove_all(root);
}
