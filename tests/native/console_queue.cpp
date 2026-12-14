#include "console_queue.h"
#include <atomic>
#include <cassert>
#include <chrono>
#include <condition_variable>
#include <cstring>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

int main() {
    using namespace std::chrono_literals;
    // A try-lock producer is allowed to drop even when the ring is not full.
    const auto submitEventually = [](gflvnlog::ConsoleQueue& queue, const char* line) {
        const auto deadline = std::chrono::steady_clock::now() + 1s;
        while (!queue.submit(line)) {
            assert(std::chrono::steady_clock::now() < deadline);
            std::this_thread::yield();
        }
    };
    std::vector<std::string> lines;
    const auto caller = std::this_thread::get_id();
    {
        gflvnlog::ConsoleQueue queue([&](const char* line) {
            assert(std::this_thread::get_id() != caller);
            lines.emplace_back(line);
            return 0;
        });
        submitEventually(queue, "first\r\n\t\x1b record");
        std::string longLine;
        for (int i = 0; i < 3000; ++i) longLine += "\xe5\x9b\xbe";
        submitEventually(queue, longLine.c_str());
        assert(queue.stop(1000));
        assert(!queue.submit("after stop"));
        assert(queue.stats().completed == 2);
    }
    assert(lines.size() == 2 && lines[0] == "first     record\n");
    assert(lines[1].size() < 900 && lines[1].back() == '\n');
    assert((lines[1].size() - 1) % 3 == 0); // no partial UTF-8 character
    for (size_t i = 0; i + 1 < lines[1].size(); i += 3)
        assert(lines[1].compare(i, 3, "\xe5\x9b\xbe") == 0);

    std::mutex gate;
    std::condition_variable wake;
    bool entered = false, release = false;
    gflvnlog::ConsoleQueue blocked([&](const char*) {
        std::unique_lock<std::mutex> lock(gate);
        entered = true; wake.notify_one();
        wake.wait(lock, [&] { return release; });
        return 0;
    });
    submitEventually(blocked, "blocking sink");
    { std::unique_lock<std::mutex> lock(gate); assert(wake.wait_for(lock, 1s, [&] { return entered; })); }
    const auto began = std::chrono::steady_clock::now();
    for (size_t i = 0; i < gflvnlog::ConsoleQueue::capacity + 100; ++i) blocked.submit("burst");
    assert(std::chrono::steady_clock::now() - began < 250ms);
    assert(blocked.stats().dropped >= 100);
    assert(!blocked.stop(20)); // stuck plugin must not hang application shutdown
    assert(std::chrono::steady_clock::now() - began < 500ms);
    { std::lock_guard<std::mutex> lock(gate); release = true; } wake.notify_one();
    assert(blocked.stop(2000));
    assert(blocked.stats().completed == blocked.stats().accepted);

    gflvnlog::ConsoleQueue failure([](const char*) { return -1; });
    submitEventually(failure, "test failure counter");
    assert(failure.stop(1000));
    assert(failure.stats().failures == 1);

    std::atomic<unsigned> records{0};
    gflvnlog::ConsoleQueue concurrent([&](const char*) { ++records; return 0; });
    std::vector<std::thread> producers;
    for (int i = 0; i < 4; ++i)
        producers.emplace_back([&] { for (int n = 0; n < 2000; ++n) concurrent.submit("multi-producer"); });
    for (auto& producer : producers) producer.join();
    assert(concurrent.stop(2000));
    const auto stats = concurrent.stats();
    assert(stats.accepted + stats.dropped == 8000);
    assert(stats.completed == stats.accepted && records == stats.completed);
    return 0;
}
