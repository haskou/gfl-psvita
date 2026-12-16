#include "font_source.h"
#include <cassert>
#include <cstring>

int main(int argc, char** argv) {
    assert(argc == 2);
    assert(TTF_Init() == 0);
    {
        gflvn::FontSource source(argv[1]);
        assert(source.buffer());
        const size_t total = source.bufferedBytes();
        assert(total > 0);
        for (int size : {12, 20, 21, 32}) {
            TTF_Font* buffered = source.open(size);
            assert(buffered && buffered == source.open(size));
            assert(source.buffer() && source.bufferedBytes() == total);
            std::unique_ptr<TTF_Font, decltype(&TTF_CloseFont)> disk(TTF_OpenFont(argv[1], size), TTF_CloseFont);
            assert(disk && TTF_FontLineSkip(disk.get()) == TTF_FontLineSkip(buffered));
            const char* text = u8"剧情选择 GFL — 中文立绘";
            using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)>;
            const SDL_Color white{255, 255, 255, 255};
            Surface fromFile(TTF_RenderUTF8_Blended(disk.get(), text, white), SDL_FreeSurface);
            Surface fromRam(TTF_RenderUTF8_Blended(buffered, text, white), SDL_FreeSurface);
            assert(fromFile && fromRam);
            assert(fromFile->w == fromRam->w && fromFile->h == fromRam->h);
            assert(fromFile->format->format == fromRam->format->format);
            for (int row = 0; row < fromFile->h; ++row) {
                auto* a = static_cast<unsigned char*>(fromFile->pixels) + row * fromFile->pitch;
                auto* b = static_cast<unsigned char*>(fromRam->pixels) + row * fromRam->pitch;
                assert(std::memcmp(a, b, fromFile->w * fromFile->format->BytesPerPixel) == 0);
            }
        }
        gflvn::FontSource missing("no-such-gflvn-test-font.ttf");
        assert(!missing.buffer() && missing.open(20) == nullptr);
    }
    TTF_Quit();
}
