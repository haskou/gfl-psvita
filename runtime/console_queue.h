#pragma once

#include <array>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>

namespace gflvnlog {

// Producers never call the console sink, wait for it, or allocate queue entries.
// A blocked plugin can retain at most this one bounded, shared worker state.
class ConsoleQueue {
public:
    static constexpr size_t capacity = 128;
    static constexpr size_t recordBytes = 896;
    struct Stats { uint64_t accepted, completed, dropped, failures; };
    using Sink = std::function<int(const char*)>;
private:
    using Record = std::array<char, recordBytes>;
    struct State {
        std::array<Record, capacity> ring{};
        size_t head = 0, size = 0;
        bool stopping = false, done = false;
        std::mutex mutex;
        std::condition_variable ready, finished;
        std::atomic<uint64_t> accepted{0}, completed{0}, dropped{0}, failures{0};
        Sink sink;
        explicit State(Sink output) : sink(std::move(output)) {}
    };
    std::shared_ptr<State> state;

    static Record sanitize(const char* input) {
        Record record{};
        if (!input) return record;
        size_t out = 0;
        const auto* p = reinterpret_cast<const unsigned char*>(input);
        while (*p && out < recordBytes - 2) {
            const unsigned char c = *p;
            if (c < 0x20 || c == 0x7f) { record[out++] = ' '; ++p; continue; }
            size_t n = c < 0x80 ? 1 : c >= 0xc2 && c <= 0xdf ? 2 :
                       c >= 0xe0 && c <= 0xef ? 3 : c >= 0xf0 && c <= 0xf4 ? 4 : 0;
            bool valid = n != 0;
            for (size_t i = 1; valid && i < n; ++i) valid = (p[i] & 0xc0) == 0x80;
            if (valid && n >= 3) valid = !(c == 0xe0 && p[1] < 0xa0) && !(c == 0xed && p[1] >= 0xa0);
            if (valid && n == 4) valid = !(c == 0xf0 && p[1] < 0x90) && !(c == 0xf4 && p[1] > 0x8f);
            if (!valid) { record[out++] = '?'; ++p; continue; }
            if (out + n > recordBytes - 2) break;
            for (size_t i = 0; i < n; ++i) record[out++] = static_cast<char>(p[i]);
            p += n;
        }
        // Single record per console line, even if callers supplied a newline.
        while (out && record[out - 1] == ' ') --out;
        record[out++] = '\n';
        record[out] = '\0';
        return record;
    }
public:
    explicit ConsoleQueue(Sink sink) : state(std::make_shared<State>(std::move(sink))) {
        auto shared = state;
        std::thread([shared] {
            while (true) {
                Record record;
                {
                    std::unique_lock<std::mutex> lock(shared->mutex);
                    shared->ready.wait(lock, [&] { return shared->stopping || shared->size; });
                    if (!shared->size && shared->stopping) break;
                    record = shared->ring[shared->head];
                    shared->head = (shared->head + 1) % capacity;
                    --shared->size;
                }
                // No queue lock is held across sceClibPrintf or any sink callback.
                try {
                    if (shared->sink(record.data()) < 0) ++shared->failures;
                } catch (...) { ++shared->failures; }
                ++shared->completed;
            }
            {
                std::lock_guard<std::mutex> lock(shared->mutex);
                shared->done = true;
            }
            shared->finished.notify_all();
        }).detach();
    }
    ConsoleQueue(const ConsoleQueue&) = delete;
    ConsoleQueue& operator=(const ConsoleQueue&) = delete;
    ~ConsoleQueue() { stop(100); }

    bool submit(const char* text) {
        const auto record = sanitize(text);
        std::unique_lock<std::mutex> lock(state->mutex, std::try_to_lock);
        if (!lock || state->stopping || state->size == capacity) { ++state->dropped; return false; }
        state->ring[(state->head + state->size) % capacity] = record;
        ++state->size;
        ++state->accepted;
        lock.unlock();
        state->ready.notify_one();
        return true;
    }
    Stats stats() const {
        return {state->accepted.load(), state->completed.load(), state->dropped.load(), state->failures.load()};
    }
    bool stop(unsigned milliseconds) {
        std::unique_lock<std::mutex> lock(state->mutex);
        state->stopping = true;
        state->ready.notify_one();
        return state->finished.wait_for(lock, std::chrono::milliseconds(milliseconds), [&] { return state->done; });
    }
};
} // namespace gflvnlog
