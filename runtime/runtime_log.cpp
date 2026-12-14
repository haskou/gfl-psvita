#include "runtime_log.h"
#include "console_queue.h"
#include <SDL.h>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#ifdef GFLVN_VITA
#include <psp2/kernel/clib.h>
#endif

namespace gflvnlog {
namespace {
std::shared_ptr<ConsoleQueue> queue;
void drainAtExit() {
    if (const auto active = std::atomic_load(&queue)) active->stop(150);
}
SDL_LogOutputFunction previousOutput = nullptr;
void* previousUserdata = nullptr;
const auto origin = std::chrono::steady_clock::now();

int consoleSink(const char* line) {
#ifdef GFLVN_VITA
    return sceClibPrintf("%s", line);
#else
    return std::fputs(line, stderr);
#endif
}
void sdlOutput(void*, int category, SDL_LogPriority priority, const char* message) {
    const char* level = priority >= SDL_LOG_PRIORITY_ERROR ? "ERROR" :
                        priority == SDL_LOG_PRIORITY_WARN ? "WARN" : "INFO";
    Line(level) << "sdl=" << category << ' ' << message;
}
}
uint64_t milliseconds() noexcept {
    return static_cast<uint64_t>(std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now() - origin).count());
}
void write(const char* level, const char* message) noexcept {
    char line[2304];
    std::snprintf(line, sizeof(line), "[GFLVN] %llu %s %s",
                  static_cast<unsigned long long>(milliseconds()), level, message);
    if (const auto active = std::atomic_load(&queue)) { active->submit(line); return; }
#ifndef GFLVN_VITA
    std::fputs(line, stderr);
    if (*line && line[std::strlen(line) - 1] != '\n') std::fputc('\n', stderr);
#endif
    // On Vita a failed worker disables output rather than blocking the game.
}
Session::Session() {
#ifdef GFLVN_VITA
    const bool async = true;
#else
    const bool async = std::getenv("GFLVN_LOG_ASYNC") != nullptr;
#endif
    if (async) {
        std::atexit(drainAtExit);
        try { std::atomic_store(&queue, std::make_shared<ConsoleQueue>(consoleSink)); }
        catch (...) { /* Logging must never become a boot requirement. */ }
    }
    SDL_LogGetOutputFunction(&previousOutput, &previousUserdata);
    SDL_LogSetOutputFunction(sdlOutput, nullptr);
    SDL_LogSetAllPriority(SDL_LOG_PRIORITY_INFO);
    write("INFO", "BOOT GFLVN runtime 00.19; console=VitaDeck/CatLog");
}
Session::~Session() {
    const auto active = std::atomic_load(&queue);
    if (active) {
        const auto stats = active->stats();
        Line("INFO") << "EXIT console accepted=" << stats.accepted << " completed=" << stats.completed
                     << " dropped=" << stats.dropped << " write_failures=" << stats.failures;
    } else write("INFO", "EXIT");
    SDL_LogSetOutputFunction(previousOutput, previousUserdata);
    if (active) active->stop(150);
    std::atomic_store(&queue, std::shared_ptr<ConsoleQueue>{});
}
} // namespace gflvnlog
