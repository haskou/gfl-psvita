#pragma once

#include <SDL.h>
#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <mutex>
#include <thread>
#include <nlohmann/json.hpp>

namespace gflvn {
// Keep the previous complete file until the new one has been closed.
// Vita's rename may fail if the destination already exists.
inline bool replaceSave(const std::string& path, const std::string& bytes) {
    const auto tmp = path + ".tmp", backup = path + ".bak";
    std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
    out << bytes;
    out.close();
    if (!out) return false;
    if (std::rename(tmp.c_str(), path.c_str()) == 0) return true;
    if (!std::ifstream(path)) return false;
    std::remove(backup.c_str());
    if (std::rename(path.c_str(), backup.c_str())) return false;
    if (!std::rename(tmp.c_str(), path.c_str())) return true;
    std::rename(backup.c_str(), path.c_str());
    return false;
}

inline nlohmann::json readSave(const std::string& path) {
    for (const auto& file : {path, path + ".bak"}) {
        std::ifstream input(file);
        if (!input) continue;
        auto data = nlohmann::json::parse(input, nullptr, false);
        if (data.is_object()) return data;
    }
    return nlohmann::json::object();
}

// Single writer, at most one pending page. Fast-forwarding replaces stale
// requests instead of growing a queue of writes to the memory card.
class PageWriter {
    std::mutex mutex;
    std::condition_variable changed;
    std::string path, pending;
    bool stopping = false;
    std::thread worker;
    void run() {
        for (;;) {
            std::string bytes;
            {
                std::unique_lock<std::mutex> lock(mutex);
                changed.wait(lock, [&]{ return stopping || !pending.empty(); });
                if (pending.empty()) return;
                bytes.swap(pending);
            }
            if (!replaceSave(path, bytes)) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Cannot write resume data");
        }
    }
public:
    void save(const std::string& target, const nlohmann::json& page) {
        if (!worker.joinable()) {
            path = target;
            try { worker = std::thread([this]{ run(); }); }
            catch (...) {
                if (!replaceSave(path, page.dump())) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Cannot save page");
                return;
            }
        }
        {
            std::lock_guard<std::mutex> lock(mutex);
            pending = page.dump();
        }
        changed.notify_one();
    }
    ~PageWriter() {
        if (!worker.joinable()) return;
        {
            std::lock_guard<std::mutex> lock(mutex);
            stopping = true;
        }
        changed.notify_one();
        worker.join();
    }
};
}

namespace gflvn {
struct Bookmark {
    std::string scene, kind, background, track;
    size_t event = 0, eventCount = 0;
    int page = 0, branch = 0;
    bool night = false, mask = false, snow = false, sparks = false, flames = false;
    bool black = false, paused = false;
    size_t stageEvent = 0;
    int offset = -1;
    NLOHMANN_DEFINE_TYPE_INTRUSIVE(Bookmark, scene, kind, background, track, event, eventCount,
        page, branch, night, mask, snow, sparks, flames, black, paused, stageEvent, offset)
};
}
