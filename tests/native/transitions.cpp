// Exercise the real event loop against a loose scene without game assets.
#define main gflvn_main
#include "main.cpp"
#undef main
#include <cassert>

int main() {
    SDL_setenv("SDL_VIDEODRIVER", "dummy", 1);
    SDL_setenv("SDL_AUDIODRIVER", "dummy", 1);
    SDL_setenv("GFLVN_AUTO", "1", 1);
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
    fs::remove_all(root);
}
