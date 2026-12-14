#pragma once

#include <SDL.h>
#include <SDL_ttf.h>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace gflvn {
// FreeType reads fonts lazily. Buffer each font file once; each point size
// then gets its own seek cursor over the same read-only bytes.
class FontSource {
    using Stream = std::unique_ptr<SDL_RWops, decltype(&SDL_RWclose)>;
    using Face = std::unique_ptr<TTF_Font, decltype(&TTF_CloseFont)>;
    static constexpr size_t maxBytes = 12u * 1024u * 1024u;
    const std::string path;
    std::vector<unsigned char> bytes;
    std::map<int, Face> faces; // closes RWops before bytes are destroyed
    bool attempted = false;

public:
    explicit FontSource(std::string file) : path(std::move(file)) {}
    FontSource(const FontSource&) = delete;
    FontSource& operator=(const FontSource&) = delete;

    bool buffer() {
        // Never replace a buffer or switch sources after a face was opened.
        if (attempted || !faces.empty()) return !bytes.empty();
        attempted = true;
        Stream file(SDL_RWFromFile(path.c_str(), "rb"), SDL_RWclose);
        if (!file) return false;
        const auto size = SDL_RWsize(file.get());
        if (size <= 0 || size > static_cast<Sint64>(maxBytes)) return false;
        std::vector<unsigned char> input(static_cast<size_t>(size));
        if (SDL_RWread(file.get(), input.data(), 1, input.size()) != input.size()) return false;
        bytes.swap(input);
        return true;
    }

    size_t bufferedBytes() const { return bytes.size(); }

    TTF_Font* open(int pixels) {
        if (auto hit = faces.find(pixels); hit != faces.end()) return hit->second.get();
        TTF_Font* font = nullptr;
        if (bytes.empty()) {
            font = TTF_OpenFont(path.c_str(), pixels);
        } else if (auto* rw = SDL_RWFromConstMem(bytes.data(), static_cast<int>(bytes.size()))) {
            font = TTF_OpenFontRW(rw, 1, pixels);
        }
        // Cache null as well so an unavailable optional size isn't retried.
        return faces.emplace(pixels, Face(font, TTF_CloseFont)).first->second.get();
    }
};
} // namespace gflvn
