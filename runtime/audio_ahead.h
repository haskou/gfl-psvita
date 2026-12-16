#pragma once

#include <SDL.h>
#include <cstdint>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace gflvn {
// Single consumer on the game thread. The worker owns the result until it
// is joined; it performs neither mixer operations nor renderer operations.
class AudioAhead {
public:
    using Bytes = std::vector<uint8_t>;
    using Read = std::function<Bytes()>;

    AudioAhead() = default;
    AudioAhead(const AudioAhead&) = delete;
    AudioAhead& operator=(const AudioAhead&) = delete;
    ~AudioAhead() { reset(); }

    bool idle() const { return !thread; }

    void start(const std::string& path, Read work) {
        if (!idle()) return;
        key = path;
        read = std::move(work);
        thread = SDL_CreateThread(entry, "gfl-audio-read", this);
        if (!thread) {
            read = {};
            key.clear();
        }
    }

    bool take(const std::string& path, Bytes& output) {
        if (idle() || key != path) return false;
        wait();
        output = std::move(bytes);
        return !output.empty();
    }

    void reset() {
        wait();
        Bytes{}.swap(bytes);
    }

private:
    static int SDLCALL entry(void* opaque) {
        auto& self = *static_cast<AudioAhead*>(opaque);
        SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW);
        try { self.bytes = self.read(); } catch (...) { /* Use the foreground fallback. */ }
        return 0;
    }

    void wait() {
        if (thread) SDL_WaitThread(thread, nullptr);
        thread = nullptr;
        key.clear();
        read = {};
    }

    SDL_Thread* thread = nullptr;
    std::string key;
    Read read;
    Bytes bytes;
};
} // namespace gflvn
