#pragma once

#include <SDL.h>
#include <SDL_image.h>
#include <cstring>
#include <string>
#include <vector>

// GFOP stores one JPEG per indexed frame. Keep only the index and one
// compressed frame resident, and seek past frames that missed their deadline.
class StartupVideo {
    SDL_RWops* file = nullptr;
    std::vector<Uint32> offsets;
    std::vector<Uint8> packet;
    Uint32 numerator = 0, denominator = 0;
public:
    StartupVideo() = default;
    StartupVideo(const StartupVideo&) = delete;
    StartupVideo& operator=(const StartupVideo&) = delete;
    ~StartupVideo() { if (file) SDL_RWclose(file); }

    bool open(const std::string& path) {
        if (file) return false;
        file = SDL_RWFromFile(path.c_str(), "rb");
        if (!file) return false;
        char magic[4];
        if (SDL_RWread(file, magic, 1, sizeof(magic)) != sizeof(magic) || std::memcmp(magic, "GFOP", 4))
            return false;
        numerator = SDL_ReadLE32(file);
        denominator = SDL_ReadLE32(file);
        const Uint32 count = SDL_ReadLE32(file);
        if (denominator < 1 || denominator > 1001 || numerator < denominator || numerator > 60 * denominator ||
            count < 1 || count > 10000) return false;
        const Uint32 headerEnd = 16 + (count + 1) * 4;
        const Sint64 size = SDL_RWsize(file);
        if (size <= headerEnd || size >= 2000000000) return false;
        offsets.resize(count + 1);
        for (auto& offset : offsets) offset = SDL_ReadLE32(file);
        if (offsets.front() != headerEnd || offsets.back() != static_cast<Uint32>(size)) return false;
        for (size_t i = 1; i < offsets.size(); ++i)
            if (offsets[i] <= offsets[i - 1] || offsets[i] - offsets[i - 1] > 512 * 1024) return false;
        return true;
    }

    Uint32 count() const { return static_cast<Uint32>(offsets.size() - 1); }
    Uint64 frameAt(Uint64 elapsedMs) const { return elapsedMs * numerator / (1000ULL * denominator); }
    Uint64 frameTime(Uint64 frame) const {
        return (frame * 1000 * denominator + numerator - 1) / numerator;
    }

    SDL_Surface* decode(Uint32 frame) {
        if (frame >= count()) return nullptr;
        packet.resize(offsets[frame + 1] - offsets[frame]);
        if (SDL_RWseek(file, offsets[frame], RW_SEEK_SET) < 0 ||
            SDL_RWread(file, packet.data(), 1, packet.size()) != packet.size()) return nullptr;
        auto* source = SDL_RWFromConstMem(packet.data(), static_cast<int>(packet.size()));
        if (!source) return nullptr;
        SDL_Surface* surface = IMG_LoadJPG_RW(source);
        SDL_RWclose(source);
        return surface;
    }
};
