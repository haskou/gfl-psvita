#pragma once
#include <cstdint>
#include <ostream>
#include <streambuf>

namespace gflvnlog {
void write(const char* level, const char* message) noexcept;
uint64_t milliseconds() noexcept;

// Bounded formatting, independent of SDL initialization and filesystem state.
class Line {
    struct Buffer : std::streambuf {
        char data[2048]{};
        Buffer() { setp(data, data + sizeof(data) - 1); }
        int_type overflow(int_type c) override { return traits_type::not_eof(c); }
        const char* text() { *pptr() = '\0'; return data; }
    } buffer;
    std::ostream stream{&buffer};
    const char* level;
public:
    explicit Line(const char* severity) : level(severity) {}
    ~Line() { write(level, buffer.text()); }
    template<class T> Line& operator<<(const T& value) { stream << value; return *this; }
};

class Session {
public:
    Session();
    ~Session();
    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
};
} // namespace gflvnlog

void logVitaMemory();
