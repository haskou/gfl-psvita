// gfl-psvita runtime: plays IR scene JSON with SDL2.
// Portable: builds for desktop and PS Vita from this single file.
#include <SDL.h>
#include <SDL_image.h>
#include <SDL_mixer.h>
#include <SDL_ttf.h>

#include "runtime_log.h"
#include "save_store.h"
#include "reader_settings.h"
#include "font_source.h"
#include "audio_ahead.h"
#include "data_pack_check.h"
#include "menu_motion.h"
#include "startup_video.h"

#ifdef GFLVN_VITA
#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ime_dialog.h>
#include <psp2/io/stat.h>
#include <psp2/power.h>
#endif

#include <nlohmann/json.hpp>

#include <algorithm>
#include <cmath>
#include <initializer_list>
#include <cstdio>
#include <charconv>
#include <string_view>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <fstream>
#include <iostream>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <list>
#include <tuple>
#include <vector>

using json = nlohmann::json;
namespace fs = std::filesystem;

#ifdef GFLVN_VITA
#ifdef GFLVN_VITA_TEST_APP
static constexpr const char* vitaData = "ux0:data/GirlsFrontline";
#else
static constexpr const char* vitaData = "ux0:data/GFLVN0001";
#endif
#endif

#ifdef GFLVN_VITA
static void configureVitaClocks() {
    // Set boot defaults once. Do not fight PSVshell profiles or reapply on resume.
    const int arm = scePowerSetArmClockFrequency(444);
    const int gpu = scePowerSetGpuClockFrequency(222);
    const int bus = scePowerSetBusClockFrequency(222);
    const int xbar = scePowerSetGpuXbarClockFrequency(111);
    gflvnlog::Line("INFO") << "Vita clock requests: ARM=444 GPU=222 BUS=222 XBAR=111 MHz"
              << " (results " << arm << ',' << gpu << ',' << bus << ',' << xbar << ")\n";
    gflvnlog::Line("INFO") << "Vita clock readback: ARM=" << scePowerGetArmClockFrequency()
              << " GPU=" << scePowerGetGpuClockFrequency()
              << " BUS=" << scePowerGetBusClockFrequency()
              << " XBAR=" << scePowerGetGpuXbarClockFrequency() << " MHz\n";
}
#endif

static const int SCREEN_W = 960;
static const int SCREEN_H = 544;
static constexpr Uint32 stageTweenMs = 200;
static constexpr int dialogueBodyWidth = 630;
static constexpr int dialogueBodyTop = 37;
static constexpr int dialogueBodyBottom = 122;

static bool isFrontFingerDown(const SDL_Event& event) {
    if (event.type != SDL_FINGERDOWN) return false;
#ifdef GFLVN_VITA
    // SDL Vita assigns touch ID 1 to the front panel and ID 2 to the rear.
    // Keep this check even though setup disables rear polling as a second
    // line of defence against accidental story/menu input.
    return event.tfinger.touchId == 1;
#else
    return true;
#endif
}

#define CHECK(cond, msg)                                          \
    do {                                                          \
        if (!(cond)) {                                            \
            gflvnlog::Line("ERROR") << "FATAL: " << msg << ": " << SDL_GetError() << "\n"; \
            exit(1);                                              \
        }                                                         \
    } while (0)

struct Tex {
    SDL_Texture* tex = nullptr;
    int w = 0, h = 0;
    size_t storageBytes = 0;
};

struct PackEntry {
    uint64_t offset = 0;
    uint64_t size = 0;
};

struct PackSlice {
    SDL_RWops* source = nullptr;
    uint64_t offset = 0;
    uint64_t size = 0;
    uint64_t pos = 0;
};

static Sint64 packSize(SDL_RWops* rw) {
    return (Sint64)static_cast<PackSlice*>(rw->hidden.unknown.data1)->size;
}

static Sint64 packSeek(SDL_RWops* rw, Sint64 offset, int whence) {
    auto* slice = static_cast<PackSlice*>(rw->hidden.unknown.data1);
    Sint64 base = whence == RW_SEEK_SET ? 0 :
                  (whence == RW_SEEK_CUR ? (Sint64)slice->pos : (Sint64)slice->size);
    Sint64 target = base + offset;
    if (target < 0 || target > (Sint64)slice->size) return -1;
    if (SDL_RWseek(slice->source, (Sint64)(slice->offset + (uint64_t)target), RW_SEEK_SET) < 0)
        return -1;
    slice->pos = (uint64_t)target;
    return target;
}

static size_t packRead(SDL_RWops* rw, void* ptr, size_t size, size_t maxnum) {
    auto* slice = static_cast<PackSlice*>(rw->hidden.unknown.data1);
    if (size == 0 || maxnum == 0 || slice->pos >= slice->size) return 0;
    uint64_t remaining = slice->size - slice->pos;
    size_t count = (size_t)std::min<uint64_t>(maxnum, remaining / size);
    size_t got = SDL_RWread(slice->source, ptr, size, count);
    slice->pos += (uint64_t)got * size;
    return got;
}

static size_t packWrite(SDL_RWops*, const void*, size_t, size_t) { return 0; }

static int packClose(SDL_RWops* rw) {
    auto* slice = static_cast<PackSlice*>(rw->hidden.unknown.data1);
    int rc = slice->source ? SDL_RWclose(slice->source) : 0;
    delete slice;
    SDL_FreeRW(rw);
    return rc;
}

struct Sprite {
    std::string name;   // char key
    std::string texKey;
    float x = 0, fromX = 0; // gfStory-en centers sprites in equal-width slots
    Uint32 transitionAt = 0;
    bool entering = false;
    bool leaving = false;
    Uint32 leaveAt = 0;
    bool remote = false;
    bool stealth = false;
};

class Player {
public:
    explicit Player(const std::string& rootDir, json verifiedManifest = nullptr)
        : root(rootDir), fontPath(findFont()), latinFonts(fontPath), cjkFonts(findCjkFont()) {
        manifest = verifiedManifest.is_null() ? loadJson(manifestPath()) : std::move(verifiedManifest);
        chinese = manifest.value("language", "en-US") == "zh-CN";
    }

    const std::string& resumeId() const { return bookmark.scene; }
    bool favorite(const std::string& id) const { return favorites.count(id) != 0; }
    bool loadScene(const std::string& path, bool resume = false) {
        sceneLoadStarted = gflvnlog::milliseconds();
        gflvnlog::Line("INFO") << "scene-begin path=" << path;
        if (!autoAdvance) drawSceneLoading();
        const auto readAt = gflvnlog::milliseconds();
        scene = loadJson(path);
        const auto prepareAt = gflvnlog::milliseconds();
        gflvnlog::Line("INFO") << "scene-read ms=" << prepareAt - readAt;
        currentSceneId = scene.value("id", "");
        storyTrack.clear();
        musicPaused = false;
        resuming = resume && bookmark.scene == currentSceneId && !currentSceneId.empty() &&
            bookmark.eventCount == scene["events"].size() && bookmark.event < bookmark.eventCount &&
            (bookmark.kind == "say" || bookmark.kind == "choice") &&
            scene["events"][bookmark.event].value("t", "") == bookmark.kind &&
            scene["events"][bookmark.event].value("gate", bookmark.branch) == bookmark.branch;
        reportedSprites.clear();
        preparedDialogue.assign(scene["events"].size(), false);
        scriptLines.clear();
        scriptLinesReady = false;
        gflvnlog::Line("INFO") << "scene-prepare scene=" << currentSceneId
                             << " ms=" << gflvnlog::milliseconds() - prepareAt;
        if (!autoAdvance && !currentSceneId.empty()) {
            if (startedScenes.insert(currentSceneId).second) saveProgress();
        }
        // reset per-scene state
        if (audioReady) {
            stopMusic();
            Mix_HaltChannel(-1);
            trimSfx();
        }
        stage.clear(); nightOn = false; memoryMaskOn = false; blackAlpha = 0; bgId.clear();
        snowOn = false; sparksOn = false; flamesOn = false; eyeMaskHeight = 0;
        history.clear(); showLog = false; showScript = false; storyUiHidden = false;
        historyScroll = scriptScroll = 0; choiceEv = nullptr;
        callSessionActive = false; callNonRemoteLines = 0; callTransitionAt = 0;
        firstSceneFramePending = true;
        lastSlowFrame = lastSlowRaster = lastSlowPagination = 0;
        logVitaMemory();
        return true;
    }

    bool chinese = false;
    const char* tr(const char* en, const char* zh) const { return chinese ? zh : en; }
    ~Player() {
        finishAudioAhead();
        finishPrefetch();
        stopMusic();
        if (audioReady) {
            Mix_HaltChannel(-1);
            for (const auto& entry : sfxCache) Mix_FreeChunk(entry.second.chunk);
            Mix_CloseAudio();
        }
        for (auto& entry : texCache) if (entry.second.image.tex) SDL_DestroyTexture(entry.second.image.tex);
        for (auto& entry : textCache) SDL_DestroyTexture(entry.second.image.tex);
        if (titleArt.tex) SDL_DestroyTexture(titleArt.tex);
    }
    std::string mediaRoot() const {
#ifdef GFLVN_VITA
        return vitaData;
#else
        return root;
#endif
    }
    void setup(json verifiedIndex = nullptr);
    bool playStartup();
    bool showSettings();
    bool isAuto() const { return autoAdvance; }
    std::vector<std::string> sceneFileNames() const {
        std::vector<std::string> files;
        for (const auto& id : manifest["scenes"])
            files.push_back(id.get<std::string>() + ".ir.json");
        return files;
    }
    int run();                       // 0 scene finished, -1 quit, -2 back to menu
    int pickScene(const std::vector<std::string>& names, const std::string& title = "",
                  const std::vector<std::vector<std::string>>& descendants = {},
                  const std::vector<std::string>& logos = {},
                  const std::vector<std::string>& wallpapers = {},
                  const std::string& fixedLogo = "", const std::string& fixedWallpaper = "",
                  bool allowBack = true);

private:
    std::string root;
    std::string packPath;
    std::map<std::string, PackEntry> packEntries;
    std::string bgId;
    Tex titleArt;
    bool titleArtChecked = false;
    const Tex* loadTitleArt();
    json manifest, scene;
    std::string fontPath;
    gflvn::FontSource latinFonts, cjkFonts;

    SDL_Window* win = nullptr;
    SDL_Renderer* ren = nullptr;
    TTF_Font* font = nullptr;
    TTF_Font* nameFont = nullptr;
    TTF_Font* uiFont = nullptr;
    TTF_Font* cjkFont = nullptr;
    TTF_Font* cjkNameFont = nullptr;
    TTF_Font* cjkUiFont = nullptr;
    uint64_t lastSlowRaster = 0, lastSlowPagination = 0;

    struct ImageEntry { Tex image; uint64_t used; };
    std::map<std::string, ImageEntry> texCache;
    uint64_t textureUse = 0;
    size_t imageBytes = 0;
    static constexpr size_t imageBudget = 48u * 1024u * 1024u;
    using TextKey = std::tuple<TTF_Font*, Uint32, std::string>;
    struct TextEntry { Tex image; std::list<TextKey>::iterator age; };
    std::list<TextKey> textAge;
    std::map<TextKey, TextEntry> textCache;
    size_t textBytes = 0;
    std::string layoutRaw, revealText;
    TTF_Font* layoutFace = nullptr;
    TTF_Font* revealFace = nullptr;
    SDL_Color layoutColor{};
    std::vector<std::string> layoutLines;
    std::vector<int> layoutLineChars;
    int layoutLineHeight = 0, layoutWrapGap = 0;
    int revealChars = 0, revealWidth = 0;
    std::vector<bool> preparedDialogue;
    std::vector<std::pair<std::string, bool>> scriptLines;
    bool scriptLinesReady = false;
    bool profileAssets = false;
    void logAssetTiming(const char* mode, const std::string& id, size_t bytes,
                        double readMs, double decodeMs, double uploadMs, double waitMs);
#ifdef GFLVN_VITA_BC
    bool nativeBc = false;
    Tex loadBc(const std::string& path);
#endif
    struct Prefetch {
        const Player* owner = nullptr;
        std::string id, key;
        SDL_Surface* surface = nullptr;
        uint64_t readDone = 0, decodeDone = 0, started = 0;
    } prefetch;
    SDL_Thread* prefetchThread = nullptr;
    std::vector<Sprite> stage;
    std::map<std::string, std::string> spriteResolutions;
    std::set<std::string> reportedSprites;
    bool nightOn = false;
    bool memoryMaskOn = false;
    bool snowOn = false;
    bool sparksOn = false;
    bool flamesOn = false;
    int eyeMaskHeight = 0;
    bool autoAdvance = false;   // GFLVN_AUTO env (CI smoke test)
    bool shotDone = false;      // GFLVN_SHOT debug screenshot
    bool autoMode = false;      // Auto button / R trigger
    gflvn::ReaderSettings settings;
    void applySettings();
    bool animatedEffects() const {
        return !settings.reduced && (callSessionActive || snowOn || sparksOn || flamesOn);
    }
    bool showLog = false;
    bool showScript = false;
    bool storyUiHidden = false; // Circle toggles a clean view of the artwork.
    int historyScroll = 0;
    int scriptScroll = 0;
    Uint8 flashAlpha = 0;       // white flash overlay
    Uint32 shakeUntil = 0;      // screen shake window
    Uint32 autoPageAt = 0;      // when current text page was shown (auto timing)
    int visibleChars = 0;
    bool textAnimating = false;
    const json* choiceEv = nullptr;
    int choiceIndex = 0;
    std::vector<std::pair<std::string, std::string>> history;  // name, line
    Uint8 blackAlpha = 0;   // persistent black overlay (black_on)
    Mix_Music* curMusic = nullptr;
    // SDL_mixer streams Mix_Music from its RWops.  Keep the active packed OGG
    // in RAM so PNG reads from data.gfpak cannot starve the Vita audio thread.
    std::vector<uint8_t> musicBuffer;
    gflvn::AudioAhead sfxAhead, musicAhead;
    static constexpr size_t sfxAheadLimit = 512u * 1024u;
    static constexpr size_t musicAheadLimit = 4u * 1024u * 1024u;
    struct SfxEntry { Mix_Chunk* chunk; uint64_t used; };
    std::map<std::string, SfxEntry> sfxCache;
    size_t sfxBytes = 0;
    uint64_t sfxUse = 0;
    static constexpr size_t sfxBudget = 8u * 1024u * 1024u;
    static constexpr size_t sfxEntryLimit = 48;
    bool audioReady = false;
    bool callSessionActive = false;
    int callNonRemoteLines = 0;
    Uint32 callTransitionAt = 0;
    std::set<std::string> startedScenes;
    std::set<std::string> readScenes;
    std::set<std::string> favorites;
    gflvn::Bookmark bookmark;
    gflvn::PageWriter writer;
    bool resuming = false, musicPaused = false;
    std::string storyTrack, resumePath;
    bool toggleFavorite(const SDL_Event& e);
    std::string progressPath;
    std::string currentSceneId;
    uint64_t sceneLoadStarted = 0;
    bool firstSceneFramePending = false;
    uint64_t lastSlowFrame = 0;
    static bool reportSlow(uint64_t now, uint64_t started, uint64_t& lastReport) {
        if (now - started < 50 || (lastReport && now - lastReport < 500)) return false;
        lastReport = now;
        return true;
    }

    void loadPackIndex(json index) {
        packPath = root + "/data.gfpak";
        if (index.is_null()) {
            std::ifstream file(root + "/pack_index.json");
            if (!file) return;  // loose desktop assets remain supported
            file >> index;
        }
        for (auto& [name, value] : index["files"].items()) {
            packEntries[name] = {value[0].get<uint64_t>(), value[1].get<uint64_t>()};
        }
        gflvnlog::Line("INFO") << "pack index: " << packEntries.size() << " files\n";
    }

    std::string packKey(const std::string& p) const {
        std::string key = p;
        const std::string rooted = root + "/";
        if (key.rfind(rooted, 0) == 0) key = key.substr(rooted.size());
        else if (key.rfind("assets/", 0) == 0) key = key.substr(7);
        else if (key.rfind("app0:/", 0) == 0) key = key.substr(6);
        return key;
    }

    SDL_RWops* openPacked(const std::string& key) const {
        auto it = packEntries.find(key);
        if (it == packEntries.end()) return nullptr;
        SDL_RWops* source = SDL_RWFromFile(packPath.c_str(), "rb");
        if (!source) return nullptr;
        auto* slice = new PackSlice{source, it->second.offset, it->second.size, 0};
        if (SDL_RWseek(source, (Sint64)slice->offset, RW_SEEK_SET) < 0) {
            SDL_RWclose(source); delete slice; return nullptr;
        }
        SDL_RWops* rw = SDL_AllocRW();
        if (!rw) { SDL_RWclose(source); delete slice; return nullptr; }
        rw->size = packSize;
        rw->seek = packSeek;
        rw->read = packRead;
        rw->write = packWrite;
        rw->close = packClose;
        rw->type = SDL_RWOPS_UNKNOWN;
        rw->hidden.unknown.data1 = slice;
        return rw;
    }

    json loadJson(const std::string& p) {
        const std::string key = packKey(p);
        auto packed = packEntries.find(key);
        if (packed != packEntries.end()) {
            SDL_RWops* rw = openPacked(key);
            if (!rw) { gflvnlog::Line("WARN") << "cannot open packed " << key << "\n"; exit(1); }
            std::string data((size_t)packed->second.size, '\0');
            size_t got = SDL_RWread(rw, data.data(), 1, data.size());
            SDL_RWclose(rw);
            if (got != data.size()) { gflvnlog::Line("WARN") << "short read " << key << "\n"; exit(1); }
            return json::parse(data);
        }
        std::ifstream f(p);
        if (!f) { gflvnlog::Line("WARN") << "cannot open " << p << "\n"; exit(1); }
        json j; f >> j; return j;
    }

    std::string findFont() {
#ifdef GFLVN_VITA
        // app0: is a Vita device path, not a host filesystem path. Probing it
        // through std::filesystem::exists crashes current Vita3K builds.
        return "app0:/fonts/NotoSans-Regular.ttf";
#else
        const std::string candidates[] = {
            root + "/../runtime/fonts/NotoSans-Regular.ttf",
            "runtime/fonts/NotoSans-Regular.ttf",
            "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
        };
        for (const auto& p : candidates)
            if (fs::exists(p)) return p;
        return "NotoSans-Regular.ttf";
#endif
    }

    std::string findCjkFont() {
#ifdef GFLVN_VITA
        return "app0:/fonts/NotoSansHans-Regular.ttf";
#else
        const std::string candidates[] = {
            root + "/../runtime/fonts/NotoSansHans-Regular.ttf",
            "runtime/fonts/NotoSansHans-Regular.ttf",
        };
        for (const auto& p : candidates) if (fs::exists(p)) return p;
        return fontPath;
#endif
    }

    std::string manifestPath() {
#ifdef GFLVN_VITA
        return root + "/manifest.json";
#else
        const std::string cands[] = { root + "/manifest.json", "assets/manifest.json",
                                      "manifest.json", "app0:/manifest.json" };
        for (const auto& c : cands)
            if (fs::exists(c)) return c;
        return root + "/manifest.json";
#endif
    }

    std::string assetPath(const std::string& id) {
        // manifest.img / manifest.aud map key -> path relative to repo root
        std::string rel;
        if (manifest["img"].contains(id)) rel = manifest["img"][id].get<std::string>();
        else if (manifest["aud"].contains(id)) rel = manifest["aud"][id].get<std::string>();
        else return "";
        const std::string packed = packKey(rel);
        if (packEntries.count(packed)) return "@pack:" + packed;
        // candidate layouts: repo-root cwd, root being a subdir, vpk-style root
        const std::string candidates[] = {
            rel,
            root + "/../" + rel,
            root + rel.substr(std::min(rel.size(), size_t(7))),  // strip "assets/"
            root + "/" + rel,
        };
        for (const auto& p : candidates)
            if (fs::exists(p)) return p;
        return rel;
    }

    Tex* getTex(const std::string& id);
    void trimImages();
    SDL_Surface* decodePackedImage(const std::string& key, uint64_t& readDone) const;
    void finishPrefetch();
    void startPrefetch(size_t pc, int branch);
    json paginateDialogue(const json& event);
    void prepareDialogueEvent(size_t index);
    const json* dialoguePages(const json& ev) const;
    int dialogueBodyLineCapacity(TTF_Font* face) const;
    void logStoryIssue(const char* issue, size_t eventIndex, const std::string& detail = {});
    const std::string& resolveSpriteKey(const std::string& requested);
    bool stageMotionActive(Uint32 now) const;
    Tex* getTextTexture(const std::string& text, TTF_Font* face, SDL_Color color);
    void layoutStage();
    void syncStage(const json& entries, size_t eventIndex);
    void drawAll(int sayPage, const json* sayEv);
    bool titleMusicAttempted = false;
    bool playStartupMusic(const char* filename, int loops);
    void startTitleMusic();
    void stopMusic();
    void playMusic(const std::string& id);
    std::vector<uint8_t> readPackedAudio(const std::string& path, size_t cap) const;
    void finishAudioAhead();
    void warmStoryAudio(size_t pc, int branch);
    Mix_Chunk* loadSfx(const std::string& path);
    static Mix_Chunk* decodeSfx(const std::vector<uint8_t>& bytes);
    void trimSfx();
    void playSfx(const std::string& id);
    std::vector<std::string> wrapText(const std::string& text, int maxW, TTF_Font* face = nullptr);
    void drawToolbar();
    void drawHistory();
    void drawScript();
    void drawChoices();
    enum class HintButton { Dpad, Cross, Circle, Square, Triangle, Start, Touch };
    struct ButtonHint { HintButton button; const char* label; };
    void drawButtonHints(std::initializer_list<ButtonHint> hints, int x = 22);
    void captureShot();
    void drawSceneLoading();
    void drawDialog(const std::string& name, const std::string& text, int visibleChars, bool animating);
    void drawText(const std::string& text, TTF_Font* face, SDL_Color color, int x, int y);
    void drawTextPrefix(const std::string& text, int visible, TTF_Font* face,
                        SDL_Color color, int x, int y);
    int utf8Length(const std::string& text) const;
    std::string utf8Prefix(const std::string& text, int chars) const;
    std::string displayText(const std::string& text) const;
    SDL_Color markupColor(const std::string& text) const;
    TTF_Font* markupFont(const std::string& text);
    bool containsCjk(const std::string& text) const;
    int toolbarHit(int mx, int my);   // 0..3 button index, else -1
    void loadProgress();
    void saveProgress();
    int readStatus(const std::vector<std::string>& scenes) const;
    void toggleRead(const std::vector<std::string>& scenes);
};

SDL_Surface* Player::decodePackedImage(const std::string& key, uint64_t& readDone) const {
    SDL_RWops* rw = openPacked(key);
    if (!rw) return nullptr;
    const Sint64 size = SDL_RWsize(rw);
    if (size <= 0 || size > 8 * 1024 * 1024) return IMG_Load_RW(rw, 1);
    std::vector<uint8_t> bytes(static_cast<size_t>(size));
    const bool complete = SDL_RWread(rw, bytes.data(), 1, bytes.size()) == bytes.size();
    SDL_RWclose(rw);
    if (profileAssets) readDone = SDL_GetPerformanceCounter();
    if (!complete) return nullptr;
    SDL_RWops* memory = SDL_RWFromConstMem(bytes.data(), static_cast<int>(size));
    return memory ? IMG_Load_RW(memory, 1) : nullptr;
}

void Player::finishPrefetch() {
    if (!prefetchThread) return;
    SDL_WaitThread(prefetchThread, nullptr);
    prefetchThread = nullptr;
    SDL_FreeSurface(prefetch.surface);
    prefetch.surface = nullptr;
    prefetch.id.clear();
}

void Player::startPrefetch(size_t pc, int branch) {
    if (!prefetch.id.empty()) return;
    const auto& events = scene["events"];
    for (size_t i = pc + 1; i < events.size() && i - pc <= 16; ++i) {
        const auto& ev = events[i];
        if (ev.contains("gate") && ev["gate"].get<int>() != branch) continue;
        const std::string t = ev.value("t", "");
        if (t == "choice" || t == "end") return;
        // A background can be the largest decode before the next line.
        // Keep one worker and never speculate across a choice.
        std::vector<std::string> candidates;
        if (t == "bg") candidates.push_back(ev.value("id", ""));
        else if (t == "say") {
            if (!ev.contains("stage")) return;
            for (const auto& entry : ev["stage"]) {
                const auto key = "spr_" + entry.value("char", "") + "_" + std::to_string(entry.value("expr", 0));
                candidates.push_back(resolveSpriteKey(key));
            }
        } else continue;
        for (const auto& id : candidates) {
            if (texCache.count(id)) continue;
            const std::string path = assetPath(id);
            if (path.rfind("@pack:", 0) != 0) continue;
#ifdef GFLVN_VITA_BC
            if (nativeBc && packEntries.count(path.substr(6) + ".vbc")) continue;
#endif
            prefetch.owner = this;
            prefetch.id = id;
            prefetch.key = path.substr(6);
            prefetchThread = SDL_CreateThread([](void* opaque) -> int {
                auto& work = *static_cast<Prefetch*>(opaque);
                work.started = work.owner->profileAssets ? SDL_GetPerformanceCounter() : 0;
                work.readDone = work.started;
                SDL_SetThreadPriority(SDL_THREAD_PRIORITY_LOW);
                try { work.surface = work.owner->decodePackedImage(work.key, work.readDone); }
                catch (...) { work.surface = nullptr; } // Foreground fallback.
                work.decodeDone = work.owner->profileAssets ? SDL_GetPerformanceCounter() : 0;
                return 0;
            }, "gfl-image", &prefetch);
            if (!prefetchThread) prefetch.id.clear();
            return; // One surface, one following eligible line. No chapter-wide cache.
        }
        if (t == "say") return;
    }
}

void Player::logAssetTiming(const char* mode, const std::string& id, size_t bytes,
                            double readMs, double decodeMs, double uploadMs, double waitMs) {
    if (!profileAssets) return;
    SDL_Log("%s %s: read=%.2f decode=%.2f upload=%.2f wait=%.2f ms (%u bytes)",
            mode, id.c_str(), readMs, decodeMs, uploadMs, waitMs, unsigned(bytes));
}

#ifdef GFLVN_VITA_BC
Tex Player::loadBc(const std::string& path) {
    if (!nativeBc || path.rfind("@pack:", 0) != 0) return {};
    auto* rw = openPacked(path.substr(6) + ".vbc");
    if (!rw) return {};
    const auto close = [](SDL_RWops* stream) { SDL_RWclose(stream); };
    std::unique_ptr<SDL_RWops, decltype(close)> input(rw, close);
    char tag[4];
    if (SDL_RWread(rw, tag, 1, sizeof(tag)) != sizeof(tag) || SDL_memcmp(tag, "VBC1", 4)) return {};
    const auto w = SDL_ReadLE32(rw), h = SDL_ReadLE32(rw), kind = SDL_ReadLE32(rw);
    if (!w || !h || w > 2048 || h > 2048 || (kind != 1 && kind != 3)) return {};
    unsigned pw = 4, ph = 4;
    while (pw < w) pw *= 2;
    while (ph < h) ph *= 2;
    const int pitch = (pw / 4) * (kind == 1 ? 8 : 16);
    const size_t size = size_t(pitch) * (ph / 4);
    if (SDL_RWsize(rw) != Sint64(size + 16)) return {};
    const auto start = profileAssets ? SDL_GetPerformanceCounter() : 0;
    std::vector<uint8_t> blocks(size);
    if (SDL_RWread(rw, blocks.data(), 1, size) != size) return {};
    const auto readDone = profileAssets ? SDL_GetPerformanceCounter() : 0;
    const auto format = SDL_FOURCC('G', 'B', 'C', kind == 1 ? '1' : '3');
    SDL_Texture* texture = SDL_CreateTexture(ren, format, SDL_TEXTUREACCESS_STATIC, int(w), int(h));
    if (!texture) return {};
    if (SDL_UpdateTexture(texture, nullptr, blocks.data(), pitch) < 0) {
        SDL_DestroyTexture(texture);
        return {};
    }
    SDL_SetTextureBlendMode(texture, SDL_BLENDMODE_BLEND);
    if (profileAssets) {
        const double ms = 1000.0 / SDL_GetPerformanceFrequency();
        logAssetTiming(kind == 1 ? "BC1" : "BC3", path, size, (readDone - start) * ms, 0,
                       (SDL_GetPerformanceCounter() - readDone) * ms, 0);
    }
    return {texture, int(w), int(h), size};
}
#endif

Tex* Player::getTex(const std::string& id) {
    auto hit = texCache.find(id);
    if (hit != texCache.end()) {
        hit->second.used = ++textureUse;
        return &hit->second.image;
    }
    const std::string path = assetPath(id);
#ifdef GFLVN_VITA_BC
    if (Tex image = loadBc(path); image.tex) {
        imageBytes += image.storageBytes;
        return &texCache.emplace(id, ImageEntry{image, ++textureUse}).first->second.image;
    }
#endif
    uint64_t started = profileAssets ? SDL_GetPerformanceCounter() : 0;
    uint64_t readDone = started, decodeDone = started;
    SDL_Surface* surface = nullptr;
    bool usedPrefetch = false;
    uint64_t waitTicks = 0;
    if (prefetchThread && prefetch.id == id) {
        // No SDL texture/renderer work occurs on the worker. Joining here is
        // only necessary if the user advances before the decode is done.
        SDL_WaitThread(prefetchThread, nullptr);
        if (profileAssets) waitTicks = SDL_GetPerformanceCounter() - started;
        prefetchThread = nullptr;
        prefetch.id.clear();
        surface = prefetch.surface;
        prefetch.surface = nullptr;
        if (surface) {
            started = prefetch.started;
            readDone = prefetch.readDone;
            decodeDone = prefetch.decodeDone;
            usedPrefetch = true;
        }
    }
    if (!usedPrefetch) {
        if (path.rfind("@pack:", 0) == 0) surface = decodePackedImage(path.substr(6), readDone);
        else if (!path.empty()) surface = IMG_Load(path.c_str());
        if (profileAssets) decodeDone = SDL_GetPerformanceCounter();
    }
    const auto uploadStarted = profileAssets ? SDL_GetPerformanceCounter() : 0;
    Tex image{};
    if (surface) {
        image = {SDL_CreateTextureFromSurface(ren, surface), surface->w, surface->h};
        SDL_FreeSurface(surface);
        if (image.tex) {
            image.storageBytes = size_t((image.w + 7) & ~7) * image.h * 4;
            imageBytes += image.storageBytes;
        }
    }
    if (profileAssets) {
        const double ms = 1000.0 / SDL_GetPerformanceFrequency();
        logAssetTiming(usedPrefetch ? "prefetch" : "image", id, image.storageBytes,
                       (readDone - started) * ms, (decodeDone - readDone) * ms,
                       (SDL_GetPerformanceCounter() - uploadStarted) * ms, waitTicks * ms);
    }
    if (!image.tex) SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "image %s: %s", id.c_str(), SDL_GetError());
    return &texCache.emplace(id, ImageEntry{image, ++textureUse}).first->second.image;
}

void Player::trimImages() {
    // Evict only after Present: a queued draw or another local Tex* can
    // still reference entries while the frame is being assembled.
    while (imageBytes > imageBudget || texCache.size() > 256) {
        auto oldest = std::min_element(texCache.begin(), texCache.end(), [](const auto& a, const auto& b) {
            return a.second.used < b.second.used;
        });
        if (oldest == texCache.end()) break;
        auto& image = oldest->second.image;
        if (image.tex) {
            imageBytes -= image.storageBytes;
            SDL_DestroyTexture(image.tex);
        }
        texCache.erase(oldest);
    }
}

// gfStory-en: sprite centers are (i + 1) * width / (count + 1).
void Player::layoutStage() {
    int n = (int)std::count_if(stage.begin(), stage.end(), [](const Sprite& s) { return !s.leaving; });
    int i = 0;
    for (auto& sprite : stage) {
        if (sprite.leaving) continue;
        float target = (++i) * SCREEN_W / (n + 1.0f);
        if (sprite.transitionAt == 0) {
            sprite.fromX = target;
            sprite.x = target;
            sprite.transitionAt = SDL_GetTicks();
        } else if (std::abs(sprite.x - target) > 0.5f) {
            sprite.fromX = sprite.x;
            sprite.x = target;
            sprite.transitionAt = SDL_GetTicks();
        }
    }
}

static bool parseSpriteExpression(std::string_view value, int& out) {
    const auto result = std::from_chars(value.data(), value.data() + value.size(), out);
    return result.ec == std::errc{} && result.ptr == value.data() + value.size() && out >= 0;
}

const std::string& Player::resolveSpriteKey(const std::string& requested) {
    auto [slot, inserted] = spriteResolutions.try_emplace(requested);
    auto& resolved = slot->second;
    if (!inserted) return resolved;
    const auto& images = manifest.at("img");
    const auto available = [&](const auto& entry) {
        return entry != images.end() && (packEntries.empty() ||
            packEntries.count(packKey(entry->template get<std::string>())) != 0);
    };
    if (available(images.find(requested))) return resolved = requested;
    const size_t split = requested.rfind('_');
    int desired = 0;
    if (split == std::string::npos || !parseSpriteExpression(std::string_view(requested).substr(split + 1), desired))
        return resolved;
    const auto closest = [&](const std::string& stem) {
        const std::string prefix = stem + "_";
        std::string best;
        int bestDistance = 0, bestExpr = 0;
        for (auto it = images.begin(); it != images.end(); ++it) {
            const std::string& key = it.key();
            int expr = 0;
            if (key.compare(0, prefix.size(), prefix) != 0 ||
                !parseSpriteExpression(std::string_view(key).substr(prefix.size()), expr) || !available(it)) continue;
            const int distance = std::abs(expr - desired);
            if (best.empty() || distance < bestDistance || (distance == bestDistance && expr < bestExpr)) {
                best = key;
                bestDistance = distance;
                bestExpr = expr;
            }
        }
        return best;
    };
    const std::string stem = requested.substr(0, split);
    // The current data pack lacks this specific model variant. Never infer
    // a different character/costume from a partial match.
    if (stem == "spr_m4u20sopmodu20iimod-noarmor") {
        const std::string alias = "spr_m4u20sopmodu20iimod_" + std::to_string(desired);
        if (available(images.find(alias))) return resolved = alias;
    }
    return resolved = closest(stem);
}

bool Player::stageMotionActive(Uint32 now) const {
    if (settings.reduced) return false;
    return std::any_of(stage.begin(), stage.end(), [now](const Sprite& sprite) {
        if (sprite.leaving) return now - sprite.leaveAt < stageTweenMs;
        return (sprite.entering || sprite.x != sprite.fromX) && now - sprite.transitionAt < stageTweenMs;
    });
}

void Player::syncStage(const json& entries, size_t eventIndex) {
    std::vector<Sprite> next;
    for (const auto& entry : entries) {
        Sprite wanted;
        wanted.name = entry.value("char", "");
        const std::string requested = "spr_" + wanted.name + "_" + std::to_string(entry.value("expr", 0));
        wanted.texKey = resolveSpriteKey(requested);
        if (wanted.texKey != requested && reportedSprites.insert(requested).second) {
            const std::string detail = requested + " -> " + (wanted.texKey.empty() ? "(none)" : wanted.texKey);
            if (wanted.texKey.empty()) logStoryIssue("missing sprite", eventIndex, detail);
            else logStoryIssue("sprite fallback", eventIndex, detail);
        }
        if (wanted.texKey.empty()) continue;
        wanted.remote = entry.value("remote", false);
        wanted.stealth = entry.value("effect", "") == "stealth";
        auto old = std::find_if(stage.begin(), stage.end(), [&](const Sprite& sprite) {
            return !sprite.leaving && sprite.name == wanted.name && sprite.texKey == wanted.texKey;
        });
        // Vue keys sprites by character id, not by expression/texture.  An
        // expression change for the same character updates the image in
        // place; treating it as remove+insert caused an ugly double fade.
        if (old == stage.end()) {
            old = std::find_if(stage.begin(), stage.end(), [&](const Sprite& sprite) {
                return !sprite.leaving && sprite.name == wanted.name;
            });
        }
        if (old != stage.end()) {
            wanted.x = old->x;
            wanted.fromX = old->fromX;
            wanted.transitionAt = old->transitionAt;
            wanted.entering = old->texKey == wanted.texKey && old->entering;
        } else {
            wanted.entering = true;
        }
        next.push_back(wanted);
    }
    // Vue's transition-group keeps removed/replaced sprites for its 200 ms
    // leave transition.  Retaining them is especially visible when a remote
    // call starts or ends.
    Uint32 now = SDL_GetTicks();
    for (auto& old : stage) {
        auto kept = std::find_if(next.begin(), next.end(), [&](const Sprite& sprite) {
            return sprite.name == old.name;
        });
        if (kept == next.end()) {
            if (!old.leaving) {
                old.leaving = true;
                old.leaveAt = now;
                next.push_back(old);
            } else if (now - old.leaveAt < stageTweenMs) {
                // Do not restart the leave timer at every rapidly-advanced
                // line; that caused replaced sprites to jump back on screen.
                next.push_back(old);
            }
        }
    }
    if (settings.reduced)
        next.erase(std::remove_if(next.begin(), next.end(), [](const Sprite& sp){ return sp.leaving; }), next.end());
    stage = std::move(next);
    layoutStage();

    bool hasRemote = std::any_of(stage.begin(), stage.end(), [](const Sprite& sprite) {
        return !sprite.leaving && sprite.remote;
    });
    if (hasRemote) {
        callNonRemoteLines = 0;
        if (!callSessionActive) {
            callSessionActive = true;
            callTransitionAt = SDL_GetTicks();
            playSfx("se_AVG_tele_connect");
        }
    } else if (callSessionActive && ++callNonRemoteLines >= 2) {
        callSessionActive = false;
        callNonRemoteLines = 0;
        playSfx("se_AVG_tele_disconnect");
    }
}

std::vector<uint8_t> Player::readPackedAudio(const std::string& path, size_t cap) const {
    const auto key = path.substr(6);
    auto entry = packEntries.find(key);
    if (entry == packEntries.end() || !entry->second.size || entry->second.size > cap) return {};
    std::unique_ptr<SDL_RWops, decltype(&SDL_RWclose)> packed(openPacked(key), SDL_RWclose);
    if (!packed) return {};
    std::vector<uint8_t> bytes(static_cast<size_t>(entry->second.size));
    if (SDL_RWread(packed.get(), bytes.data(), 1, bytes.size()) != bytes.size()) return {};
    return bytes;
}

Mix_Chunk* Player::decodeSfx(const std::vector<uint8_t>& bytes) {
    if (auto* rw = SDL_RWFromConstMem(bytes.data(), static_cast<int>(bytes.size())))
        return Mix_LoadWAV_RW(rw, 1);
    return nullptr;
}

Mix_Chunk* Player::loadSfx(const std::string& path) {
    if (path.rfind("@pack:", 0) != 0) return Mix_LoadWAV(path.c_str());
    constexpr size_t cap = 8u * 1024u * 1024u;
    const auto key = path.substr(6);
    const auto entry = packEntries.find(key);
    if (entry == packEntries.end()) return nullptr;
    if (entry->second.size > cap) {
        if (auto* rw = openPacked(key)) return Mix_LoadWAV_RW(rw, 1);
        return nullptr;
    }
    const auto bytes = readPackedAudio(path, cap);
    return bytes.empty() ? nullptr : decodeSfx(bytes);
}

void Player::trimSfx() {
    if (sfxBytes <= sfxBudget && sfxCache.size() <= sfxEntryLimit) return;
    // Only the main thread starts playback. The mixer may finish a channel
    // while this runs, but cannot start a new one with an eviction candidate.
    const int channels = Mix_AllocateChannels(-1);
    while (sfxBytes > sfxBudget || sfxCache.size() > sfxEntryLimit) {
        auto oldest = sfxCache.end();
        for (auto it = sfxCache.begin(); it != sfxCache.end(); ++it) {
            if (oldest != sfxCache.end() && it->second.used >= oldest->second.used) continue;
            bool playing = false;
            for (int channel = 0; channel < channels; ++channel) {
                if (Mix_Playing(channel) && Mix_GetChunk(channel) == it->second.chunk) {
                    playing = true;
                    break;
                }
            }
            if (!playing) oldest = it;
        }
        if (oldest == sfxCache.end()) break; // Active sounds live until playback stops.
        auto* chunk = oldest->second.chunk;
        sfxBytes -= chunk->alen;
        Mix_FreeChunk(chunk);
        sfxCache.erase(oldest);
    }
}

void Player::playSfx(const std::string& id) {
    if (!audioReady) return;
    const std::string path = assetPath(id);
    if (path.empty()) return;
    auto hit = sfxCache.find(path);
    const bool cached = hit != sfxCache.end();
    const auto at = gflvnlog::milliseconds();
    bool prefetched = false;
    uint64_t waitMs = 0;
    if (!cached) {
        std::vector<uint8_t> warmed;
        prefetched = sfxAhead.take(path, warmed);
        waitMs = gflvnlog::milliseconds() - at;
        Mix_Chunk* chunk = nullptr;
        if (prefetched) chunk = decodeSfx(warmed);
        else chunk = loadSfx(path);
        if (!chunk) { gflvnlog::Line("WARN") << "WARN sfx " << path << ": " << Mix_GetError(); return; }
        Mix_VolumeChunk(chunk, settings.effects * MIX_MAX_VOLUME / 100);
        hit = sfxCache.emplace(path, SfxEntry{chunk, 0}).first;
        sfxBytes += chunk->alen;
    }
    hit->second.used = ++sfxUse;
    const auto loadMs = gflvnlog::milliseconds() - at;
    Mix_PlayChannel(-1, hit->second.chunk, 0);
    trimSfx();
    if (profileAssets || loadMs >= 50)
        gflvnlog::Line("INFO") << "sfx-load id=" << id << " cached=" << cached << " prefetched=" << prefetched
                             << " wait_ms=" << waitMs << " ms=" << loadMs << " cache_bytes=" << sfxBytes;
}

void Player::stopMusic() {
    titleMusicAttempted = false;
    if (!audioReady) return;
    Mix_HaltMusic();
    if (curMusic) {
        Mix_FreeMusic(curMusic);
        curMusic = nullptr;
    }
    // Mix_FreeMusic closes the memory RWops before its backing store goes away.
    musicBuffer.clear();
}

void Player::finishAudioAhead() {
    sfxAhead.reset();
    musicAhead.reset();
}

void Player::warmStoryAudio(size_t pc, int branch) {
    if (!audioReady || (!sfxAhead.idle() && !musicAhead.idle())) return;
    const auto& events = scene["events"];
    for (size_t i = pc + 1; i < events.size() && i - pc <= 64; ++i) {
        const auto& ev = events[i];
        if (ev.value("gate", branch) != branch) continue;
        const auto type = ev.value("t", "");
        if (type == "choice" || type == "end") break;
        if (!(type == "sfx" && sfxAhead.idle()) && !(type == "music" && musicAhead.idle())) continue;
        const auto id = ev.value("id", "");
        if (id == "se_Stop_AVG_loop" || id == "se_stop_AVG_applause_indoor" ||
            id == "bgm_BGM_Pause" || id == "bgm_BGM_PAUSE" ||
            id == "bgm_BGM_UnPause" || id == "bgm_BGM_UNPAUSE") continue;
        const auto path = assetPath(id);
        if (path.rfind("@pack:", 0) != 0) continue;
        const auto entry = packEntries.find(path.substr(6));
        if (entry == packEntries.end() || !entry->second.size) continue;
        if (type == "sfx" && entry->second.size <= sfxAheadLimit && !sfxCache.count(path)) {
            sfxAhead.start(path, [this, path] { return readPackedAudio(path, sfxAheadLimit); });
        } else if (type == "music" && entry->second.size >= 64u * 1024u && entry->second.size <= musicAheadLimit) {
            musicAhead.start(path, [this, path] { return readPackedAudio(path, musicAheadLimit); });
        }
        if (!sfxAhead.idle() && !musicAhead.idle()) break;
    }
}

bool Player::playStartupMusic(const char* filename, int loops) {
    if (!audioReady || curMusic) return false;
    const auto path = mediaRoot() + "/startup/" + filename;
    SDL_RWops* file = SDL_RWFromFile(path.c_str(), "rb");
    if (!file) return false;
    const Sint64 size = SDL_RWsize(file);
    if (size <= 0 || size > 8 * 1024 * 1024) {
        SDL_RWclose(file);
        return false;
    }
    musicBuffer.resize(static_cast<size_t>(size));
    const bool complete = SDL_RWread(file, musicBuffer.data(), 1, musicBuffer.size()) == musicBuffer.size();
    SDL_RWclose(file);
    if (complete) {
        if (auto* stream = SDL_RWFromConstMem(musicBuffer.data(), static_cast<int>(size)))
            curMusic = Mix_LoadMUS_RW(stream, 1);
    }
    if (curMusic) {
        Mix_VolumeMusic(settings.music * MIX_MAX_VOLUME / 100);
        if (Mix_PlayMusic(curMusic, loops) == 0) return true;
    }
    SDL_LogWarn(SDL_LOG_CATEGORY_AUDIO, "Cannot play startup track %s: %s", filename, Mix_GetError());
    stopMusic();
    return false;
}

void Player::startTitleMusic() {
    if (titleMusicAttempted || !audioReady || curMusic) return;
    const auto musicAt = gflvnlog::milliseconds();
    const bool loaded = playStartupMusic("title.ogg", -1);
    gflvnlog::Line("INFO") << "title-music loaded=" << loaded
                         << " ms=" << gflvnlog::milliseconds() - musicAt;
    titleMusicAttempted = true;
}

void Player::playMusic(const std::string& id) {
    if (!audioReady) return;
    if (id == "bgm_BGM_Pause" || id == "bgm_BGM_PAUSE") {
        musicPaused = true;
        Mix_PauseMusic();
        return;
    }
    if (id == "bgm_BGM_UnPause" || id == "bgm_BGM_UNPAUSE") {
        musicPaused = false;
        Mix_ResumeMusic();
        return;
    }
    std::string path = assetPath(id);
    if (path.empty()) return;
    const auto musicAt = gflvnlog::milliseconds();
    storyTrack = id;
    musicPaused = false;
    gflvnlog::Line("INFO") << "music-begin id=" << id;
    stopMusic();
    bool prefetched = false;
    uint64_t readMs = 0, decodeMs = 0;
    if (path.rfind("@pack:", 0) == 0) {
        const auto readAt = gflvnlog::milliseconds();
        prefetched = musicAhead.take(path, musicBuffer);
        if (!prefetched) musicBuffer = readPackedAudio(path, 128 * 1024 * 1024ULL);
        const auto decodeAt = gflvnlog::milliseconds();
        readMs = decodeAt - readAt;
        if (!musicBuffer.empty()) {
            SDL_RWops* memory = SDL_RWFromConstMem(musicBuffer.data(), static_cast<int>(musicBuffer.size()));
            if (memory) curMusic = Mix_LoadMUS_RW(memory, 1);
        }
        decodeMs = gflvnlog::milliseconds() - decodeAt;
    } else {
        const auto decodeAt = gflvnlog::milliseconds();
        curMusic = Mix_LoadMUS(path.c_str());
        decodeMs = gflvnlog::milliseconds() - decodeAt;
    }
    if (curMusic) {
        Mix_VolumeMusic(settings.music * MIX_MAX_VOLUME / 100);
        Mix_PlayMusic(curMusic, -1);
    }
    else gflvnlog::Line("WARN") << "WARN: music " << path << ": " << Mix_GetError() << "\n";
    gflvnlog::Line("INFO") << "music-ready id=" << id << " loaded=" << bool(curMusic)
                         << " prefetched=" << prefetched << " read_ms=" << readMs
                         << " decode_ms=" << decodeMs << " ms=" << gflvnlog::milliseconds() - musicAt;
}

void Player::drawSceneLoading() {
    // Present on the main thread before the synchronous scene preparation.
    // The next story (or menu) frame replaces this screen without a timer.
    SDL_SetRenderDrawColor(ren, 51, 53, 56, 255);
    SDL_RenderClear(ren);
    if (const Tex* label = getTextTexture(tr("Loading story…", u8"正在加载剧情…"),
                                          nameFont, SDL_Color{245, 245, 245, 255})) {
        const SDL_Rect dst{(SCREEN_W - label->w) / 2, (SCREEN_H - label->h) / 2,
                           label->w, label->h};
        SDL_RenderCopy(ren, label->tex, nullptr, &dst);
    }
    SDL_RenderPresent(ren);
}

void Player::drawAll(int sayPage, const json* sayEv) {
    const auto drawAt = gflvnlog::milliseconds();
    // screen shake offset
    int ox = 0, oy = 0;
    if (shakeUntil > SDL_GetTicks()) {
        ox = rand() % 13 - 6; oy = rand() % 9 - 5;
    }
    // background
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
    SDL_RenderClear(ren);
    if (!bgId.empty()) {
        Tex* bg = getTex(bgId);
        if (bg->tex) {
            double s = std::max((double)SCREEN_W / bg->w, (double)SCREEN_H / bg->h);
            int w = (int)(bg->w * s), h = (int)(bg->h * s);
            SDL_Rect r{ (SCREEN_W - w) / 2 + ox, (SCREEN_H - h) / 2 + oy, w, h };
            if (memoryMaskOn) SDL_SetTextureColorMod(bg->tex, 196, 173, 126);
            else if (nightOn) SDL_SetTextureColorMod(bg->tex, 112, 112, 255);
            SDL_RenderCopy(ren, bg->tex, nullptr, &r);
            SDL_SetTextureColorMod(bg->tex, 255, 255, 255);
        }
    }
    // Sprites match gfStory-en's 100vh height, 70%-of-screen vertical center,
    // and 200 ms ease transition with a 20 px entering offset.
    for (auto& sp : stage) {
        Tex* t = getTex(sp.texKey);
        if (!t->tex) continue;
        Uint32 now = SDL_GetTicks();
        float elapsed = settings.reduced ? 1.f : std::min(1.0f, (now - sp.transitionAt) / float(stageTweenMs));
        float eased = 1.0f - (1.0f - elapsed) * (1.0f - elapsed);
        float leaveElapsed = sp.leaving ? std::min(1.0f, (now - sp.leaveAt) / float(stageTweenMs)) : 0.0f;
        float leaveEased = 1.0f - (1.0f - leaveElapsed) * (1.0f - leaveElapsed);
        float center = sp.fromX + (sp.x - sp.fromX) * eased;
        float scale = (float)SCREEN_H / t->h;
        SDL_Rect r{ 0, 0, (int)(t->w * scale), SCREEN_H };
        r.x = (int)(center - r.w / 2.0f
                    + (sp.entering ? -20.0f * (1.0f - eased) : 0)
                    - (sp.leaving ? 20.0f * leaveEased : 0)) + ox;
        r.y = (int)(SCREEN_H * 0.70f - r.h / 2.0f) + oy;
        float baseAlpha = sp.stealth ? 0.60f : 1.0f;
        float transitionAlpha = (sp.entering ? eased : 1.0f) * (sp.leaving ? 1.0f - leaveEased : 1.0f);
        SDL_SetTextureAlphaMod(t->tex, (Uint8)(255 * baseAlpha * transitionAlpha));
        if (sp.stealth) SDL_SetTextureColorMod(t->tex, 72, 119, 255);
        else if (memoryMaskOn) SDL_SetTextureColorMod(t->tex, 196, 173, 126);
        else if (nightOn) SDL_SetTextureColorMod(t->tex, 112, 112, 255);
        if (!sp.remote) {
            SDL_RenderCopy(ren, t->tex, nullptr, &r);
        } else {
            // SpriteImage.vue framed mode at 960x544:
            // box=0.6h x (11/16), y=0.1h; image gets another 0.1h top pad.
            const int frameH = (int)(SCREEN_H * 0.60f);
            const int frameW = (int)(frameH * 11.0f / 16.0f);
            SDL_Rect frame{ (int)center - frameW / 2 + ox, (int)(SCREEN_H * 0.10f) + oy,
                            frameW, frameH };
            r.x = frame.x + frameW / 2 - r.w / 2;
            r.y = frame.y + (int)(SCREEN_H * 0.10f);

            // Reuse gfStory-en's box-layer.svg itself. Its CSS border box is
            // 18.15 px left / 5.75 px up and 225.15 x 377.65 at Vita size.
            Tex* callFrame = getTex("ui_call_frame");
            if (callFrame->tex) {
                SDL_SetTextureAlphaMod(callFrame->tex, (Uint8)(255 * transitionAlpha));
                SDL_Rect frameLayer{frame.x - 18, frame.y - 6, 248, 355};
                SDL_RenderCopy(ren, callFrame->tex, nullptr, &frameLayer);
                SDL_SetTextureAlphaMod(callFrame->tex, 255);
            }

            SDL_RenderSetClipRect(ren, &frame);
            Uint32 callAge = callTransitionAt ? now - callTransitionAt : 1000;
            const Uint32 callPhase = callAge % 960;
            const bool initialLock = !settings.reduced && callAge < 360;
            const bool periodicTear = !settings.reduced && !initialLock && callPhase < 96;
            if (initialLock || periodicTear) {
                // The initial transmission lock tears strongly. While the
                // call remains active a shorter, subtler tear repeats so the
                // framed feed never becomes a completely static portrait.
                const int bands = 12;
                for (int band = 0; band < bands; ++band) {
                    int y1 = frame.y + band * frame.h / bands;
                    int y2 = frame.y + (band + 1) * frame.h / bands;
                    int clippedY1 = std::max(y1, r.y);
                    int clippedY2 = std::min(y2, r.y + r.h);
                    if (clippedY2 <= clippedY1) continue;
                    SDL_Rect src{0,
                        (clippedY1 - r.y) * t->h / r.h,
                        t->w,
                        std::max(1, (clippedY2 - clippedY1) * t->h / r.h)};
                    int strength = initialLock
                        ? std::max(1, (int)((360 - callAge) / 55))
                        : (callPhase < 32 ? 2 : 1);
                    int shift = (((band * 17 + (int)(callAge / 16) * 11) % 9) - 4) * strength;
                    SDL_Rect dst{r.x + shift, clippedY1, r.w, clippedY2 - clippedY1};
                    SDL_RenderCopy(ren, t->tex, &src, &dst);
                }
            } else {
                SDL_RenderCopy(ren, t->tex, nullptr, &r);
            }
            SDL_RenderSetClipRect(ren, nullptr);

            // CSS frame-foreground: cyan/grey 3px radial grid and 16px marker.
            SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
            SDL_SetRenderDrawColor(ren, 0, 255, 255, (Uint8)(28 * transitionAlpha));
            SDL_RenderFillRect(ren, &frame);
            SDL_SetRenderDrawColor(ren, 204, 204, 204, (Uint8)(70 * transitionAlpha));
            for (int fy = frame.y + 1; fy < frame.y + frame.h; fy += 3)
                for (int fx = frame.x + 1; fx < frame.x + frame.w; fx += 3)
                    SDL_RenderDrawPoint(ren, fx, fy);
            SDL_SetRenderDrawColor(ren, 253, 179, 0, (Uint8)(255 * transitionAlpha));
            SDL_Rect marker{ frame.x + 1, frame.y + 1, 16, 16 };
            SDL_RenderFillRect(ren, &marker);
            // A rolling cyan scan line and intermittent transmission tears
            // continue for the entire remote-call session.
            int scanY = frame.y + (int)((callAge / 5) % frame.h);
            SDL_SetRenderDrawColor(ren, 0, 255, 255, (Uint8)(58 * transitionAlpha));
            SDL_Rect scan{frame.x, scanY, frame.w, 2};
            if (!settings.reduced) SDL_RenderFillRect(ren, &scan);
            if (initialLock || periodicTear) {
                Uint8 glitchAlpha = initialLock
                    ? (Uint8)(150 * (360 - callAge) / 360.0f * transitionAlpha)
                    : (Uint8)(68 * (96 - callPhase) / 96.0f * transitionAlpha);
                for (int line = 0; line < 7; ++line) {
                    int gy = frame.y + ((line * 47 + callAge / 5) % frame.h);
                    int inset = (line * 29 + callAge / 9) % 42;
                    SDL_SetRenderDrawColor(ren, line & 1 ? 255 : 0, 255, 255, glitchAlpha);
                    SDL_Rect tear{frame.x + inset, gy, std::max(8, frame.w - inset * 2), line % 3 == 0 ? 2 : 1};
                    SDL_RenderFillRect(ren, &tear);
                }
            }
        }
        SDL_SetTextureAlphaMod(t->tex, 255);
        SDL_SetTextureColorMod(t->tex, 255, 255, 255);
        if (elapsed >= 1.0f) sp.entering = false;
    }
    stage.erase(std::remove_if(stage.begin(), stage.end(), [](const Sprite& sp) {
        return sp.leaving && SDL_GetTicks() - sp.leaveAt >= 200;
    }), stage.end());
    // Persistent presentation overlays from the AVG controller. They remain
    // animated even after the typewriter has finished (see the event loop).
    Uint32 overlayNow = SDL_GetTicks();
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    if (memoryMaskOn) {
        SDL_SetRenderDrawColor(ren, 110, 69, 24, 34);
        SDL_RenderFillRect(ren, nullptr);
        for (int inset = 0; inset < 42; inset += 6) {
            SDL_SetRenderDrawColor(ren, 0, 0, 0, (Uint8)(18 - inset / 4));
            SDL_Rect border{inset, inset, SCREEN_W - inset * 2, SCREEN_H - inset * 2};
            SDL_RenderDrawRect(ren, &border);
        }
    }
    if (!settings.reduced && snowOn) {
        SDL_SetRenderDrawColor(ren, 240, 248, 255, 205);
        for (int i = 0; i < 56; ++i) {
            int x = (i * 173 + (int)(overlayNow / 31) * (1 + i % 3)) % SCREEN_W;
            int y = ((i * 97 + (int)(overlayNow / (9 + i % 5))) % (SCREEN_H + 20)) - 10;
            SDL_Rect flake{x, y, 1 + i % 3, 1 + i % 3};
            SDL_RenderFillRect(ren, &flake);
        }
    }
    if (!settings.reduced && sparksOn) {
        for (int i = 0; i < 30; ++i) {
            int life = (int)((overlayNow / 12 + i * 31) % 120);
            if (life > 50) continue;
            int x = (i * 211 + (int)(overlayNow / 7)) % SCREEN_W;
            int y = SCREEN_H - (i * 43 + life * 5) % (SCREEN_H + 40);
            SDL_SetRenderDrawColor(ren, 255, 196 + i % 59, 70, (Uint8)(220 - life * 3));
            SDL_RenderDrawLine(ren, x, y, x - 3 - i % 5, y + 8 + i % 7);
        }
    }
    if (!settings.reduced && flamesOn) {
        for (int x = 0; x < SCREEN_W; x += 12) {
            int wave = (int)((overlayNow / 18 + x * 7) % 34);
            int h = 18 + wave;
            SDL_SetRenderDrawColor(ren, 255, 76 + wave * 3, 0, 70);
            SDL_Rect flame{x, SCREEN_H - h, 10, h};
            SDL_RenderFillRect(ren, &flame);
        }
    }
    if (eyeMaskHeight > 0) {
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_Rect upper{0, 0, SCREEN_W, eyeMaskHeight};
        SDL_Rect lower{0, SCREEN_H - eyeMaskHeight, SCREEN_W, eyeMaskHeight};
        SDL_RenderFillRect(ren, &upper);
        SDL_RenderFillRect(ren, &lower);
    }
    // persistent black
    if (blackAlpha > 0) {
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(ren, 0, 0, 0, blackAlpha);
        SDL_RenderFillRect(ren, nullptr);
    }
    // white flash
    if (flashAlpha > 0) {
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(ren, 255, 255, 255, flashAlpha);
        SDL_RenderFillRect(ren, nullptr);
    }
    // Fixed gfStory-en dialog: 42em wide, 2em from bottom, 24px name rail,
    // 5em text viewport. Typewriter timing is handled by the event loop.
    const auto uiAt = gflvnlog::milliseconds();
    if (!storyUiHidden && sayEv && sayEv != (const json*)1) {
        const auto& ev = *sayEv;
        const auto* pages = dialoguePages(ev);
        if (pages && !pages->empty()) {
            std::string name = ev.value("name", "");
            int page = std::clamp(sayPage, 0, (int)pages->size() - 1);
            std::string text = (*pages)[page].get<std::string>();
            drawDialog(name, text, visibleChars, textAnimating);
        }
    }
    if (choiceEv) drawChoices();
    if (!storyUiHidden && !showLog && !showScript) drawToolbar();
    if (showLog) drawHistory();
    if (showScript) drawScript();
    if (showLog || showScript) {
        drawButtonHints({{HintButton::Dpad, tr("Scroll", u8"滚动")},
                         {HintButton::Circle, tr("Close", u8"关闭")}});
    } else if (!storyUiHidden) {
        if (choiceEv) {
            drawButtonHints({{HintButton::Dpad, tr("Select", u8"选择")},
                             {HintButton::Cross, tr("Confirm", u8"确认")},
                             {HintButton::Start, tr("Menu", u8"返回菜单")}});
        } else if (sayEv && sayEv != (const json*)1) {
            drawButtonHints({{HintButton::Cross, tr("Continue", u8"继续")},
                             {HintButton::Square, tr("History", u8"回顾")},
                             {HintButton::Triangle, tr("Auto", u8"自动")},
                             {HintButton::Circle, tr("Hide UI", u8"隐藏界面")},
                             {HintButton::Start, tr("Menu", u8"返回菜单")}});
        }
    }
    if ((sayEv || choiceEv) && !storyUiHidden && !showScript && !showLog && !currentSceneId.empty()) {
        const bool saved = favorite(currentSceneId);
        SDL_Rect button{SCREEN_W - 132, 6, 124, 29};
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        SDL_SetRenderDrawColor(ren, 15, 20, 27, 220);
        SDL_RenderFillRect(ren, &button);
        drawText(saved ? tr("R  /  Favorited", u8"R  /  已收藏") : tr("R  /  Favorite", u8"R  /  收藏"),
                 uiFont, saved ? SDL_Color{248,195,100,255} : SDL_Color{237,241,243,255}, button.x + 12, 12);
    }
    const auto presentAt = gflvnlog::milliseconds();
    SDL_RenderPresent(ren);
    const auto presentedAt = gflvnlog::milliseconds();
    const auto trimAt = presentedAt;
    trimImages();
    const auto doneAt = gflvnlog::milliseconds();
    if (reportSlow(doneAt, drawAt, lastSlowFrame)) {
        gflvnlog::Line("INFO") << "story-slow-frame scene=" << currentSceneId
                             << " page=" << sayPage + 1 << " draw_ms=" << presentAt - drawAt
                             << " stage_ms=" << uiAt - drawAt << " ui_ms=" << presentAt - uiAt
                             << " present_ms=" << presentedAt - presentAt
                             << " trim_ms=" << doneAt - trimAt;
    }
    if (firstSceneFramePending) {
        firstSceneFramePending = false;
        gflvnlog::Line("INFO") << "first-story-frame scene=" << currentSceneId
                             << " total_ms=" << presentedAt - sceneLoadStarted;
    }
}

void Player::drawButtonHints(std::initializer_list<ButtonHint> hints, int x) {
    // Draw only a small foreground strip. No extra render target or image I/O.
    constexpr int height = 22, y = SCREEN_H - height - 2, gap = 12, padding = 8;
    constexpr SDL_Color ink{237, 241, 243, 255};
    struct Item { HintButton button; Tex text; int iconW; };
    Item items[5]; // The dialogue footer has the most hints.
    int count = 0, width = 2 * padding;
    for (const auto& hint : hints) {
        if (!hint.label || count == 5) continue;
        const Tex* text = getTextTexture(hint.label, uiFont, ink);
        if (!text) continue;
        const int iconW = hint.button == HintButton::Start ? 39 : 18;
        if (count) width += gap;
        width += iconW + 5 + text->w;
        items[count++] = {hint.button, *text, iconW};
    }
    if (!count) return;
    const Tex* start = nullptr;
    for (int i = 0; i < count; ++i) {
        if (items[i].button == HintButton::Start) {
            start = getTextTexture("START", uiFont, ink);
            break;
        }
    }
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    const SDL_Rect strip{x, y, width, height};
    SDL_SetRenderDrawColor(ren, 15, 20, 27, 224);
    SDL_RenderFillRect(ren, &strip);
    SDL_SetRenderDrawColor(ren, 175, 190, 200, 130);
    SDL_RenderDrawRect(ren, &strip);
    x += padding;
    SDL_SetRenderDrawColor(ren, ink.r, ink.g, ink.b, ink.a);
    for (int i = 0; i < count; ++i) {
        const auto& item = items[i];
        const int cx = x + item.iconW / 2, cy = y + height / 2;
        const auto outline = [&](std::initializer_list<SDL_Point> offsets) {
            SDL_Point points[13];
            int n = 0;
            for (const auto& p : offsets) points[n++] = {cx + p.x, cy + p.y};
            SDL_RenderDrawLines(ren, points, n);
        };
        const auto ring = [&](int r) {
            const int k = r / 2;
            outline({{-k,-r}, {k,-r}, {r,-k}, {r,k}, {k,r}, {-k,r}, {-r,k}, {-r,-k}, {-k,-r}});
        };
        switch (item.button) {
        case HintButton::Dpad:
            outline({{-3,-7}, {3,-7}, {3,-3}, {7,-3}, {7,3}, {3,3}, {3,7},
                     {-3,7}, {-3,3}, {-7,3}, {-7,-3}, {-3,-3}, {-3,-7}});
            break;
        case HintButton::Cross:
            ring(8);
            outline({{-4,-4}, {4,4}});
            outline({{4,-4}, {-4,4}});
            break;
        case HintButton::Circle:
            ring(8);
            ring(4);
            break;
        case HintButton::Square:
            ring(8);
            outline({{-4,-4}, {4,-4}, {4,4}, {-4,4}, {-4,-4}});
            break;
        case HintButton::Triangle:
            ring(8);
            outline({{0,-5}, {5,4}, {-5,4}, {0,-5}});
            break;
        case HintButton::Start: {
            const SDL_Rect key{x, cy - 7, item.iconW, 15};
            SDL_RenderDrawRect(ren, &key);
            if (start) {
                const SDL_Rect label{cx - start->w / 2, cy - start->h / 2, start->w, start->h};
                SDL_RenderCopy(ren, start->tex, nullptr, &label);
            }
            break;
        }
        case HintButton::Touch: {
            const SDL_Rect screen{x + 1, cy - 6, item.iconW - 2, 13};
            SDL_RenderDrawRect(ren, &screen);
            ring(3);
            break;
        }
        }
        const SDL_Rect label{x + item.iconW + 5, cy - item.text.h / 2, item.text.w, item.text.h};
        SDL_RenderCopy(ren, item.text.tex, nullptr, &label);
        x += item.iconW + 5 + item.text.w + gap;
    }
}

void Player::drawChoices() {
    const auto& options = (*choiceEv)["options"];
    if (options.empty()) return;
    // StoryScene.vue: 75% width (max 42em), 0.8em padding, 5px margin,
    // vertically centered inside the screen minus the 10em dialog area.
    const int width = std::min((int)(SCREEN_W * 0.75f), 672);
    const int rowH = 42;
    const int gap = 10;
    const int totalH = (int)options.size() * rowH + ((int)options.size() - 1) * gap;
    const int x = (SCREEN_W - width) / 2;
    const int y0 = (SCREEN_H - 160 - totalH) / 2;
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    for (int i = 0; i < (int)options.size(); ++i) {
        SDL_Rect box{x, y0 + i * (rowH + gap), width, rowH};
        SDL_SetRenderDrawColor(ren, 0, 0, 0, settings.contrast ? (i == choiceIndex ? 255 : 225) : (i == choiceIndex ? 170 : 102));
        SDL_RenderFillRect(ren, &box);
        SDL_SetRenderDrawColor(ren, 253, 179, 0, 192);
        SDL_RenderDrawRect(ren, &box);
        SDL_Rect mark{box.x + 5, box.y + 5, 5, 5};
        SDL_RenderFillRect(ren, &mark);
        std::string option = options[i].get<std::string>();
        auto* face = markupFont(option);
        const auto label = displayText(option);
        int measured = 0;
        TTF_SizeUTF8(face, label.c_str(), &measured, nullptr);
        if (measured > width - 28 || TTF_FontHeight(face) > rowH) face = cjkFont;
        drawText(label, face, settings.contrast ? SDL_Color{255,255,255,255} : markupColor(option),
                 box.x + 14, box.y + (rowH - TTF_FontHeight(face)) / 2);
    }
}

void Player::captureShot() {
    const char* path = SDL_getenv("GFLVN_SHOT");
    if (shotDone || !path) return;
    shotDone = true;
    SDL_Surface* shot = SDL_CreateRGBSurfaceWithFormat(0, SCREEN_W, SCREEN_H, 32,
                                                       SDL_PIXELFORMAT_RGBA32);
    SDL_RenderReadPixels(ren, nullptr, SDL_PIXELFORMAT_RGBA32, shot->pixels, shot->pitch);
    IMG_SavePNG(shot, path);
    SDL_FreeSurface(shot);
}

std::vector<std::string> Player::wrapText(const std::string& text, int maxW, TTF_Font* face) {
    if (!face) face = font;
    std::vector<std::string> lines;
    if (containsCjk(text)) {
        if (face == font) face = cjkFont;
        if (face == uiFont) face = cjkUiFont;
        // Most dialogue fragments fit on one line. Avoid shaping every
        // progressively longer UTF-8 prefix in that case, both at load and draw.
        int fullWidth = 0;
        if (TTF_SizeUTF8(face, text.c_str(), &fullWidth, nullptr) == 0 && fullWidth <= maxW)
            return {text};
        size_t lineStart = 0;
        for (size_t at = 0; at < text.size();) {
            size_t end = at + 1;
            while (end < text.size() && ((unsigned char)text[end] & 0xc0) == 0x80) ++end;
            int width = 0;
            const auto trial = text.substr(lineStart, end - lineStart);
            TTF_SizeUTF8(face, trial.c_str(), &width, nullptr);
            if (width > maxW && at > lineStart) {
                lines.emplace_back(text.substr(lineStart, at - lineStart));
                lineStart = at;
            }
            at = end;
        }
        lines.emplace_back(text.substr(lineStart));
        return lines;
    }
    std::string cur;
    std::istringstream iss(text);
    std::string word;
    while (iss >> word) {
        std::string trial = cur.empty() ? word : cur + " " + word;
        int tw = 0;
        TTF_SizeUTF8(face, trial.c_str(), &tw, nullptr);
        if (tw > maxW && !cur.empty()) { lines.push_back(cur); cur = word; }
        else cur = trial;
    }
    lines.push_back(cur);
    return lines;
}

const json* Player::dialoguePages(const json& ev) const {
    const auto it = ev.find("text");
    return it == ev.end() || !it->is_array() ? nullptr : &*it;
}

int Player::dialogueBodyLineCapacity(TTF_Font* face) const {
    return std::max(1, (dialogueBodyBottom - dialogueBodyTop) / std::max(1, TTF_FontLineSkip(face)));
}

void Player::logStoryIssue(const char* issue, size_t eventIndex, const std::string& detail) {
    SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "%s scene=%s event=%u %s",
                issue, currentSceneId.c_str(), unsigned(eventIndex), detail.c_str());
}

json Player::paginateDialogue(const json& event) {
    json pages = json::array();
    if (const auto* original = dialoguePages(event)) for (const auto& item : *original) {
        if (!item.is_string()) continue;
        const std::string& raw = item.get_ref<const std::string&>();
        const std::string plain = displayText(raw);
        if (plain.find_first_not_of(" \t\r\n") == std::string::npos) continue;
        auto* face = markupFont(raw);
        const auto lines = wrapText(plain, dialogueBodyWidth, face);
        const size_t maxLines = size_t(dialogueBodyLineCapacity(face));
        if (lines.size() <= maxLines) { pages.push_back(item); continue; }
        std::string markup;
        for (const char* prefix : {"<color=", "<size="}) {
            const size_t a = raw.find(prefix), b = raw.find('>', a);
            if (a != std::string::npos && b != std::string::npos) markup += raw.substr(a, b - a + 1);
        }
        const bool cjk = containsCjk(plain);
        for (size_t i = 0; i < lines.size(); i += maxLines) {
            std::string page = markup;
            for (size_t j = i; j < std::min(lines.size(), i + maxLines); ++j) {
                if (j != i && !cjk) page += ' ';
                page += lines[j];
            }
            pages.push_back(std::move(page));
        }
    }
    return pages;
}

void Player::prepareDialogueEvent(size_t index) {
    if (preparedDialogue[index]) return;
    auto& event = scene["events"][index];
    const auto at = gflvnlog::milliseconds();
    event["text"] = paginateDialogue(event);
    preparedDialogue[index] = true;
    const auto now = gflvnlog::milliseconds();
    if (reportSlow(now, at, lastSlowPagination))
        gflvnlog::Line("INFO") << "dialogue-paginate-slow scene=" << currentSceneId
                             << " event=" << index << " pages=" << event["text"].size()
                             << " ms=" << now - at;
}

int Player::utf8Length(const std::string& text) const {
    int n = 0;
    for (unsigned char c : text) if ((c & 0xc0) != 0x80) n++;
    return n;
}

std::string Player::utf8Prefix(const std::string& text, int chars) const {
    if (chars <= 0) return "";
    int n = 0;
    size_t end = 0;
    while (end < text.size()) {
        if (((unsigned char)text[end] & 0xc0) != 0x80 && n++ >= chars) break;
        end++;
    }
    return text.substr(0, end);
}

std::string Player::displayText(const std::string& text) const {
    std::string out;
    bool tag = false;
    for (size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '<') { tag = true; continue; }
        if (tag) { if (text[i] == '>') tag = false; continue; }
        if (i + 2 < text.size() && text.compare(i, 3, "//n") == 0) {
            out += ' '; i += 2; continue;
        }
        out += text[i];
    }
    return out;
}

SDL_Color Player::markupColor(const std::string& text) const {
    size_t p = text.find("<color=#");
    if (p == std::string::npos || p + 14 > text.size()) return {255,255,255,255};
    std::string hex = text.substr(p + 8, 6);
    try {
        unsigned v = std::stoul(hex, nullptr, 16);
        return {(Uint8)(v >> 16), (Uint8)(v >> 8), (Uint8)v, 255};
    } catch (...) { return {255,255,255,255}; }
}

TTF_Font* Player::markupFont(const std::string& text) {
    int value = 50;
    const auto at = text.find("<size=");
    if (at != std::string::npos) {
        const auto end = text.find('>', at);
        if (end != std::string::npos) {
            try { value = std::clamp(std::stoi(text.substr(at + 6, end - at - 6)), 1, 200); }
            catch (...) { value = 50; }
        }
    }
    const int px = std::clamp(int(std::round(settings.fontSize * value / 50.0)), 10, 40);
    TTF_Font* face = cjkFonts.open(px);
    return face ? face : cjkFont;
}

bool Player::containsCjk(const std::string& text) const {
    for (size_t i = 0; i < text.size();) {
        unsigned char c = text[i];
        unsigned cp = 0; int n = 1;
        if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; n = 2; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; n = 3; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; n = 4; }
        else { cp = c; }
        for (int j = 1; j < n && i + j < text.size(); ++j)
            cp = (cp << 6) | ((unsigned char)text[i + j] & 0x3F);
        if ((cp >= 0x3400 && cp <= 0x9FFF) || (cp >= 0xF900 && cp <= 0xFAFF)) return true;
        i += n;
    }
    return false;
}

Tex* Player::getTextTexture(const std::string& text, TTF_Font* face, SDL_Color color) {
    if (text.empty()) return nullptr;
    if (containsCjk(text)) {
        if (face == font) face = cjkFont;
        else if (face == nameFont) face = cjkNameFont;
        else if (face == uiFont) face = cjkUiFont;
    }
    const Uint32 rgba = (Uint32(color.r) << 24) | (Uint32(color.g) << 16) |
                        (Uint32(color.b) << 8) | color.a;
    TextKey key{face, rgba, text};
    auto hit = textCache.find(key);
    if (hit != textCache.end()) {
        textAge.splice(textAge.begin(), textAge, hit->second.age);
        return &hit->second.image;
    }
    const auto rasterAt = gflvnlog::milliseconds();
    SDL_Surface* surf = TTF_RenderUTF8_Blended(face, text.c_str(), color);
    const auto uploadAt = gflvnlog::milliseconds();
    if (!surf) return nullptr;
    Tex image{SDL_CreateTextureFromSurface(ren, surf), surf->w, surf->h};
    SDL_FreeSurface(surf);
    const auto now = gflvnlog::milliseconds();
    if (reportSlow(now, rasterAt, lastSlowRaster))
        gflvnlog::Line("INFO") << "text-raster-slow scene=" << currentSceneId
                             << " chars=" << utf8Length(text) << " raster_ms=" << uploadAt - rasterAt
                             << " upload_ms=" << now - uploadAt << " ok=" << bool(image.tex);
    if (!image.tex) return nullptr;
    const size_t bytes = size_t(image.w) * image.h * 4;
    while (!textAge.empty() && (textBytes + bytes > 2u * 1024u * 1024u || textCache.size() >= 128)) {
        auto oldest = textCache.find(textAge.back());
        const Tex& old = oldest->second.image;
        textBytes -= size_t(old.w) * old.h * 4;
        SDL_DestroyTexture(old.tex);
        textCache.erase(oldest);
        textAge.pop_back();
    }
    textBytes += bytes;
    textAge.push_front(key);
    return &textCache.emplace(std::move(key), TextEntry{image, textAge.begin()}).first->second.image;
}

void Player::drawText(const std::string& text, TTF_Font* face, SDL_Color color, int x, int y) {
    const Tex* image = getTextTexture(text, face, color);
    if (!image) return;
    SDL_Rect dst{x, y, image->w, image->h};
    SDL_RenderCopy(ren, image->tex, nullptr, &dst);
}

void Player::drawTextPrefix(const std::string& text, int visible, TTF_Font* face,
                            SDL_Color color, int x, int y) {
    if (visible <= 0) return;
    if (containsCjk(text)) {
        if (face == font) face = cjkFont;
        else if (face == nameFont) face = cjkNameFont;
        else if (face == uiFont) face = cjkUiFont;
    }
    const Tex* image = getTextTexture(text, face, color);
    if (!image) return;
    if (revealFace != face || revealText != text || revealChars != visible) {
        revealFace = face;
        revealText = text;
        revealChars = visible;
        revealWidth = 0;
        const std::string prefix = utf8Prefix(text, visible);
        TTF_SizeUTF8(face, prefix.c_str(), &revealWidth, nullptr);
    }
    const int revealW = std::clamp(revealWidth, 0, image->w);
    if (revealW > 0) {
        SDL_Rect src{0, 0, revealW, image->h};
        SDL_Rect dst{x, y, revealW, image->h};
        SDL_RenderCopy(ren, image->tex, &src, &dst);
    }
}

void Player::drawDialog(const std::string& name, const std::string& fullText,
                        int visible, bool animating) {
    // CSS source values at the browser default 16px root size.
    constexpr int boxW = 674;        // 42em content + two 1px borders
    constexpr int boxH = 144;        // measured 143.906px at a 960x544 viewport
    constexpr int bottom = 32;       // margin-bottom: 2em
    constexpr int cutY = 18;
    constexpr int cutX = 240;
    const int bx = (SCREEN_W - boxW) / 2;
    const int by = SCREEN_H - bottom - boxH;
    const int contentX = bx + 1;

    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    // Clipped, semi-transparent radial-dot panel. The top-right cut follows
    // polygon(... 100% 18px, 258px 18px, 240px 0).
    SDL_SetRenderDrawColor(ren, 0, 0, 0, settings.contrast ? 255 : 170);
    SDL_Rect body{ bx, by + cutY, boxW, boxH - cutY };
    SDL_RenderFillRect(ren, &body);
    for (int y = 0; y < cutY; y++) {
        SDL_Rect row{ bx, by + y, cutX + y, 1 };
        SDL_RenderFillRect(ren, &row);
    }
    // The CSS radial point has zero radius and is sub-pixel at 960x544; on a
    // black scene it rasterizes to black, not to a grid of bright 1px dots.
    SDL_SetRenderDrawColor(ren, 204, 204, 204, 170);
    SDL_RenderDrawLine(ren, bx, by, bx + cutX, by);
    SDL_RenderDrawLine(ren, bx + cutX, by, bx + cutX + cutY, by + cutY);
    SDL_RenderDrawLine(ren, bx + cutX + cutY, by + cutY, bx + boxW - 1, by + cutY);
    SDL_RenderDrawLine(ren, bx, by, bx, by + boxH - 1);
    SDL_RenderDrawLine(ren, bx, by + boxH - 1, bx + boxW - 1, by + boxH - 1);
    SDL_RenderDrawLine(ren, bx + boxW - 1, by + cutY, bx + boxW - 1, by + boxH - 1);

    // narrator-box + narrator-corner from StoryScene.vue.
    // Do not scale rasterized glyphs. Scaling the whole word to a rounded
    // integer width mangled narrow stems (notably n/o at Vita resolution).
    drawText(name, cjkNameFont, SDL_Color{255, 255, 255, 255}, contentX + 20, by + 3);
    const int railX = bx + 238;
    // Exact intersection of narrator-corner's diagonal polygon with the
    // dialog's own top-right clip. Before y=18 only its two-pixel grey edge is
    // visible; below the cut the orange rail opens to the right.
    for (int y = 0; y < 24; y++) {
        int left = railX + y;
        int right = y < cutY ? bx + cutX + y : bx + boxW - 1;
        if (right < left) continue;
        SDL_SetRenderDrawColor(ren, y < 18 ? 204 : 253, y < 18 ? 204 : 179,
                               y < 18 ? 204 : 0, y < 18 ? 170 : 192);
        SDL_RenderDrawLine(ren, left, by + y, right, by + y);
    }

    // Derive layout and style once per page, not on every animation frame.
    if (!layoutFace || layoutRaw != fullText) {
        layoutRaw = fullText;
        const auto displayed = displayText(fullText);
        layoutFace = markupFont(fullText);
        layoutColor = settings.contrast ? SDL_Color{255,255,255,255} : markupColor(fullText);
        layoutLines = wrapText(displayed, dialogueBodyWidth, layoutFace);
        layoutLineHeight = TTF_FontLineSkip(layoutFace);
        layoutWrapGap = containsCjk(displayed) ? 0 : 1;
        layoutLineChars.clear();
        for (const auto& line : layoutLines) layoutLineChars.push_back(utf8Length(line));
    }
    int ty = by + dialogueBodyTop;
    int consumed = 0;
    const auto lineCount = std::min(layoutLines.size(), size_t(dialogueBodyLineCapacity(layoutFace)));
    for (size_t i = 0; i < lineCount; ++i) {
        const int lineChars = layoutLineChars[i];
        const int lineVisible = std::clamp(visible - consumed, 0, lineChars);
        if (lineVisible >= lineChars)
            drawText(layoutLines[i], layoutFace, layoutColor, contentX + 21, ty);
        else if (lineVisible > 0)
            drawTextPrefix(layoutLines[i], lineVisible, layoutFace, layoutColor, contentX + 21, ty);
        consumed += lineChars + layoutWrapGap;
        ty += layoutLineHeight;
    }

    // The original SVGs in StoryScene.vue, at their exact CSS/natural sizes.
    Tex* logo = getTex("ui_gf_system");
    Tex* loaded = getTex("ui_loaded_circle");
    SDL_Rect logoRect{bx + boxW - 7 - 85, by + boxH - 15, 85, 15};
    if (!animating) {
        SDL_Rect loadedRect{logoRect.x + 85 - 6 - 12, logoRect.y - 12, 12, 12};
        if (loaded->tex) SDL_RenderCopy(ren, loaded->tex, nullptr, &loadedRect);
    }
    if (logo->tex) SDL_RenderCopy(ren, logo->tex, nullptr, &logoRect);
}

// gfStory-en top-left button strip: Menu / Script / Log / Auto
void Player::drawToolbar() {
    static const SDL_Rect btns[4] = {
        { 19, 8, 45, 45 }, { 80, 8, 45, 45 }, { 141, 8, 45, 45 }, { 202, 8, 45, 45 }
    };
    const char* labels[] = {tr("Menu", u8"菜单"), tr("Script", u8"剧本"),
                            tr("Log", u8"回顾"), tr("Auto", u8"自动")};
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    for (int i = 0; i < 4; i++) {
        const SDL_Rect& b = btns[i];
        bool active = (i == 1 && showScript) || (i == 2 && showLog) || (i == 3 && autoMode);
        SDL_SetRenderDrawColor(ren, active ? 57 : 16, active ? 44 : 22, active ? 27 : 30, 223);
        SDL_RenderFillRect(ren, &b);
        SDL_SetRenderDrawColor(ren, active ? 248 : 151, active ? 195 : 168, active ? 100 : 184, 160);
        SDL_RenderDrawRect(ren, &b);
        if (active) {
            SDL_Rect accent{b.x + 1, b.y + b.h - 3, b.w - 2, 2};
            SDL_RenderFillRect(ren, &accent);
        }
        SDL_SetRenderDrawColor(ren, 231, 238, 244, 239);
        float cx = b.x + 15.0f, cy = b.y + 15.0f;
        if (i == 0) {                      // hamburger
            for (int k = -1; k <= 1; k++) {
                SDL_Rect l{ (int)cx - 11, (int)cy + k * 6 - 1, 22, 2 };
                SDL_RenderFillRect(ren, &l);
            }
        } else if (i == 1) {               // script page
            SDL_Rect pg{ (int)cx - 9, (int)cy - 11, 18, 23 };
            SDL_RenderDrawRect(ren, &pg);
            for (int k = 0; k < 3; k++) {
                SDL_Rect l{ (int)cx - 6, (int)cy - 7 + k * 6, 12, 2 };
                SDL_RenderFillRect(ren, &l);
            }
        } else if (i == 2) {               // clock
            for (int a = 0; a < 360; a += 20)
                SDL_RenderDrawPoint(ren, (int)(cx + 10 * cos(a * M_PI / 180)), (int)(cy + 10 * sin(a * M_PI / 180)));
            SDL_RenderDrawLine(ren, (int)cx, (int)cy, (int)cx, (int)cy - 6);
            SDL_RenderDrawLine(ren, (int)cx, (int)cy, (int)cx + 5, (int)cy + 2);
        } else {                           // play triangle
            for (int dy = -7; dy <= 7; dy++) {
                int w = 7 - abs(dy);
                SDL_RenderDrawLine(ren, (int)cx - 4, (int)cy + dy, (int)cx - 4 + w, (int)cy + dy);
            }
        }
        if (const Tex* image = getTextTexture(labels[i], uiFont,
                active ? SDL_Color{255,224,165,255} : SDL_Color{237,241,243,255})) {
            SDL_Rect dst{b.x + b.w - image->w - 3, b.y + b.h - image->h, image->w, image->h};
            SDL_RenderCopy(ren, image->tex, nullptr, &dst);
        }
    }
    if (autoMode) {
        drawText("X" + std::to_string(settings.autoSpeed), uiFont, SDL_Color{255,255,255,180}, 263, 1);
        SDL_SetRenderDrawColor(ren, 255, 255, 255, 190);
        SDL_RenderDrawLine(ren, 263, 30, 353, 30);
        int knobX = 263 + (settings.autoSpeed - 1) * 10;
        SDL_Rect knob{ knobX, 21, 12, 18 };
        SDL_RenderFillRect(ren, &knob);
    }
}

void Player::drawHistory() {
    // gfStory-en keeps the scene visible and expands only the dialog text area.
    const int boxW = 674, boxH = 470, bx = (SCREEN_W - boxW) / 2, by = 42;
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren, 0, 0, 0, 210);
    SDL_Rect body{ bx, by + 18, boxW, boxH - 18 };
    SDL_RenderFillRect(ren, &body);
    for (int y = 0; y < 18; y++) {
        SDL_Rect row{ bx, by + y, 240 + y, 1 };
        SDL_RenderFillRect(ren, &row);
    }
    SDL_SetRenderDrawColor(ren, 204, 204, 204, 170);
    SDL_RenderDrawLine(ren, bx, by, bx + 240, by);
    SDL_RenderDrawLine(ren, bx + 240, by, bx + 258, by + 18);
    SDL_RenderDrawLine(ren, bx + 258, by + 18, bx + boxW - 1, by + 18);
    SDL_RenderDrawLine(ren, bx, by, bx, by + boxH - 1);
    SDL_RenderDrawLine(ren, bx, by + boxH - 1, bx + boxW - 1, by + boxH - 1);
    SDL_RenderDrawLine(ren, bx + boxW - 1, by + 18, bx + boxW - 1, by + boxH - 1);

    int rowH = TTF_FontLineSkip(font) + 4, y = by + boxH - 26;
    const int textW = 630;
    int newest = std::max(-1, (int)history.size() - 1 - historyScroll);
    for (int i = newest; i >= 0 && y > by + 32; i--) {
        auto& [name, text] = history[i];
        const int nameW = 120;
        auto lines = wrapText(text, textW - nameW);
        for (int li = (int)lines.size() - 1; li >= 0 && y > by + 32; li--) {
            drawText(lines[li], font, SDL_Color{255,255,255,255}, bx + 22 + nameW, y - rowH);
            if (li == 0 && !name.empty())
                drawText(name, font, SDL_Color{255,255,255,255}, bx + 22, y - rowH);
            y -= rowH;
        }
        y -= 5;
    }
}

void Player::drawScript() {
    // gfStory-en's Script button opens the complete plain-text script in a
    // modal. Keep it separate from both the story menu and the played-lines
    // history, and make it scrollable with the d-pad.
    const int boxW = 840, boxH = 490, bx = (SCREEN_W - boxW) / 2, by = 27;
    SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(ren, 12, 12, 15, 242);
    SDL_Rect body{bx, by, boxW, boxH};
    SDL_RenderFillRect(ren, &body);
    SDL_SetRenderDrawColor(ren, 204, 204, 204, 180);
    SDL_RenderDrawRect(ren, &body);
    drawText(tr("Script", u8"剧本"), cjkNameFont, SDL_Color{255,255,255,255}, bx + 20, by + 13);

    if (!scriptLinesReady) {
        const auto& events = scene["events"];
        for (size_t i = 0; i < events.size(); ++i) {
            const auto& ev = events[i];
            if (ev.value("t", "") != "say") continue;
            std::string name = ev.value("name", "");
            if (!name.empty()) scriptLines.push_back({std::move(name), true});
            json uncached;
            const json* pages = nullptr;
            if (preparedDialogue[i]) pages = dialoguePages(ev);
            else { uncached = paginateDialogue(ev); pages = &uncached; }
            if (pages) for (const auto& page : *pages) {
                for (auto& wrapped : wrapText(displayText(page.get_ref<const std::string&>()), boxW - 42, cjkFont))
                    scriptLines.push_back({std::move(wrapped), false});
            }
            scriptLines.push_back({"", false});
        }
        scriptLinesReady = true;
    }
    const auto& lines = scriptLines;
    const int lineH = TTF_FontLineSkip(cjkFont) + 2;
    const int rows = std::max(1, (boxH - 58) / lineH);
    const int maxScroll = std::max(0, (int)lines.size() - rows);
    scriptScroll = std::clamp(scriptScroll, 0, maxScroll);
    int y = by + 47;
    for (int i = scriptScroll; i < (int)lines.size() && i < scriptScroll + rows; ++i) {
        SDL_Color color = lines[i].second ? SDL_Color{253,179,0,255} : SDL_Color{245,245,248,255};
        drawText(lines[i].first, lines[i].second ? cjkNameFont : cjkFont, color, bx + 20, y);
        y += lineH;
    }
    if (maxScroll > 0) {
        const int trackH = boxH - 64;
        SDL_SetRenderDrawColor(ren, 255,255,255,45);
        SDL_Rect track{bx + boxW - 8, by + 48, 3, trackH};
        SDL_RenderFillRect(ren, &track);
        const int thumbH = std::max(18, trackH * rows / (int)lines.size());
        const int thumbY = track.y + (trackH - thumbH) * scriptScroll / maxScroll;
        SDL_SetRenderDrawColor(ren, 99,226,183,210);
        SDL_Rect thumb{track.x, thumbY, 3, thumbH};
        SDL_RenderFillRect(ren, &thumb);
    }
}

int Player::toolbarHit(int mx, int my) {
    for (int i = 0; i < 4; i++) {
        SDL_Rect b{ 19 + i * 61, 8, 45, 45 };
        if (mx >= b.x && mx < b.x + b.w && my >= b.y && my < b.y + b.h) return i;
    }
    return -1;
}

void Player::applySettings() {
    layoutFace = nullptr;
    scriptLinesReady = false;
    if (audioReady) {
        Mix_VolumeMusic(settings.music * MIX_MAX_VOLUME / 100);
        for (auto& item : sfxCache)
            Mix_VolumeChunk(item.second.chunk, settings.effects * MIX_MAX_VOLUME / 100);
    }
}

bool Player::showSettings() {
    const char* labels[] = {tr("Dialogue size", u8"对话字号"), tr("Text speed", u8"文字速度"),
        tr("Auto speed", u8"自动速度"), tr("Music", u8"音乐"), tr("Sound effects", u8"音效"),
        tr("High contrast", u8"高对比度"), tr("Reduce motion", u8"减少动态效果")};
    const char* speeds[] = {tr("Slow", u8"慢"), tr("Normal", u8"标准"), tr("Fast", u8"快"), tr("Instant", u8"即时")};
    constexpr int rowCount = 7, top = 108, rowH = 48;
    const SDL_Rect close{757, 44, 150, 42}, reset{55, 462, 190, 44};
    int selected = 0;
    bool done = false, quit = false, dirty = true;
    const auto adjust = [&](int step) {
        switch (selected) {
        case 0: settings.fontSize = std::clamp(settings.fontSize + 2 * step, 16, 28); break;
        case 1: settings.speed = std::clamp(settings.speed + step, 0, 3); break;
        case 2: settings.autoSpeed = std::clamp(settings.autoSpeed + step, 1, 10); break;
        case 3: settings.music = std::clamp(settings.music + step * 10, 0, 100); break;
        case 4: settings.effects = std::clamp(settings.effects + step * 10, 0, 100); break;
        case 5: settings.contrast = !settings.contrast; break;
        case 6: settings.reduced = !settings.reduced; break;
        }
        applySettings();
        dirty = true;
    };
    const SDL_Color white{241,243,246,255}, gold{248,195,100,255}, gray{172,185,196,255};
    auto fill = [&](SDL_Rect box, SDL_Color color) {
        SDL_SetRenderDrawColor(ren, color.r, color.g, color.b, color.a);
        SDL_RenderFillRect(ren, &box);
    };
    auto toggle = [&](bool enabled) { return enabled ? tr("On", u8"开启") : tr("Off", u8"关闭"); };
    while (!done) {
        if (dirty) {
            const std::string values[] = {std::to_string(settings.fontSize) + " px", speeds[settings.speed],
                std::to_string(settings.autoSpeed) + "x", std::to_string(settings.music) + "%",
                std::to_string(settings.effects) + "%", toggle(settings.contrast), toggle(settings.reduced)};
            fill({0,0,SCREEN_W,SCREEN_H}, {15,20,27,255});
            drawText("GFL  /  STORY ARCHIVE", uiFont, gold, 56, 24);
            drawText(tr("Reader settings", u8"阅读设置"), nameFont, white, 56, 50);
            fill(close, {49,58,68,255});
            drawText(tr("Save & back", u8"保存并返回"), font, white, 774, 50);
            for (int i = 0; i < rowCount; ++i) {
                int y = top + rowH * i;
                fill({55,y,490,rowH-2}, i == selected ? SDL_Color{62,55,43,255} : SDL_Color{25,33,43,255});
                if (i == selected) fill({55,y,3,rowH-2}, gold);
                drawText(labels[i], font, i == selected ? gold : white, 71, y + 9);
                drawText("<", font, gray, 342, y + 9);
                drawText(values[i], font, white, 390, y + 9);
                drawText(">", font, gray, 511, y + 9);
            }
            fill({572,top,335,334}, {27,37,48,255});
            drawText(tr("DIALOGUE PREVIEW", u8"对话预览"), uiFont, gold, 594, 131);
            fill({585,170,308,242}, settings.contrast ? SDL_Color{0,0,0,255} : SDL_Color{17,24,32,255});
            auto* face = markupFont("");
            int y = 190;
            for (const auto& line : wrapText(tr("Commander, the next mission starts at dawn.", u8"指挥官，下一次任务将在黎明时开始。"), 276, face)) {
                drawText(line, face, white, 601, y);
                y += TTF_FontLineSkip(face);
            }
            fill(reset, {36,46,57,255});
            drawText(tr("Reset defaults", u8"恢复默认设置"), font, white, 75, 470);
            drawButtonHints({{HintButton::Dpad, tr("Select / change", u8"选择 / 调整")},
                             {HintButton::Square, tr("Reset", u8"重置")},
                             {HintButton::Circle, tr("Save & back", u8"保存并返回")}}, 55);
            SDL_RenderPresent(ren);
            if (SDL_getenv("GFLVN_SHOT_SETTINGS")) captureShot();
            dirty = false;
        }
        SDL_Event e;
        if (!SDL_WaitEventTimeout(&e, 100)) continue;
        if (e.type == SDL_QUIT) { quit = done = true; break; }
        auto pressed = [&](SDL_Keycode key, SDL_GameControllerButton button) {
            return (e.type == SDL_KEYDOWN && e.key.keysym.sym == key) ||
                   (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == button);
        };
        bool defaults = pressed(SDLK_r, SDL_CONTROLLER_BUTTON_X);
        if (pressed(SDLK_ESCAPE, SDL_CONTROLLER_BUTTON_B)) done = true;
        else if (pressed(SDLK_UP, SDL_CONTROLLER_BUTTON_DPAD_UP)) selected = (selected + rowCount - 1) % rowCount;
        else if (pressed(SDLK_DOWN, SDL_CONTROLLER_BUTTON_DPAD_DOWN)) selected = (selected + 1) % rowCount;
        else if (pressed(SDLK_LEFT, SDL_CONTROLLER_BUTTON_DPAD_LEFT)) adjust(-1);
        else if (pressed(SDLK_RIGHT, SDL_CONTROLLER_BUTTON_DPAD_RIGHT) || pressed(SDLK_RETURN, SDL_CONTROLLER_BUTTON_A)) adjust(1);
        else if (e.type == SDL_MOUSEBUTTONDOWN || isFrontFingerDown(e)) {
            SDL_Point point{e.type == SDL_MOUSEBUTTONDOWN ? e.button.x : int(e.tfinger.x * SCREEN_W),
                            e.type == SDL_MOUSEBUTTONDOWN ? e.button.y : int(e.tfinger.y * SCREEN_H)};
            if (SDL_PointInRect(&point, &close)) done = true;
            if (SDL_PointInRect(&point, &reset)) defaults = true;
            if (point.x >= 55 && point.x < 545 && point.y >= top && point.y < top + rowCount * rowH) {
                selected = (point.y - top) / rowH;
                if (point.x >= 310 || selected >= 5) adjust(point.x < 400 ? -1 : 1);
            }
        } else if (!defaults && e.type != SDL_RENDER_TARGETS_RESET && e.type != SDL_WINDOWEVENT) continue;
        if (defaults) { settings = {}; applySettings(); }
        dirty = true;
    }
    if (!SDL_getenv("GFLVN_SHOT_SETTINGS")) saveProgress();
    return !quit;
}

void Player::loadProgress() {
    if (progressPath.empty()) return;
    resumePath = progressPath.substr(0, progressPath.find_last_of('/') + 1) + "resume.json";
    const json data = gflvn::readSave(progressPath);
    auto loadSet = [&](const char* key, std::set<std::string>& ids) {
        if (!data.contains(key) || !data[key].is_array()) return;
        for (const auto& id : data[key]) if (id.is_string()) ids.insert(id.get<std::string>());
    };
    loadSet("started", startedScenes);
    loadSet("read", readScenes);
    loadSet("favorites", favorites);
    if (data.contains("settings")) settings.load(data["settings"]);
    applySettings();
    try {
        const auto page = gflvn::readSave(resumePath);
        if (!page.empty()) {
            json compatible = page;
            if (!compatible.contains("offset")) compatible["offset"] = -1;
            bookmark = compatible.get<gflvn::Bookmark>();
        }
    } catch (const json::exception&) {
        gflvnlog::write("WARN", "Ignoring an invalid resume point");
    }
}

void Player::saveProgress() {
    if (autoAdvance || progressPath.empty()) return;
    json data = {{"version", 2}, {"started", startedScenes}, {"read", readScenes}, {"favorites", favorites},
                 {"settings", settings.serialize()}};
    if (!gflvn::replaceSave(progressPath, data.dump()))
        gflvnlog::write("WARN", "Could not save reading progress");
}

bool Player::toggleFavorite(const SDL_Event& e) {
    if (currentSceneId.empty() || showLog || showScript || storyUiHidden) return false;
    bool toggle = (e.type == SDL_KEYDOWN && !e.key.repeat && e.key.keysym.sym == SDLK_b) ||
        (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_RIGHTSHOULDER);
    if (isFrontFingerDown(e) || e.type == SDL_MOUSEBUTTONDOWN) {
        const auto x = e.type == SDL_MOUSEBUTTONDOWN ? e.button.x : int(e.tfinger.x * SCREEN_W);
        const auto y = e.type == SDL_MOUSEBUTTONDOWN ? e.button.y : int(e.tfinger.y * SCREEN_H);
        toggle = x >= SCREEN_W - 136 && y < 42;
    }
    if (!toggle) return false;
    if (!favorites.erase(currentSceneId)) favorites.insert(currentSceneId);
    saveProgress();
    return true;
}

int Player::readStatus(const std::vector<std::string>& scenes) const {
    if (scenes.empty()) return 0;
    const bool allRead = std::all_of(scenes.begin(), scenes.end(), [&](const std::string& id) {
        return readScenes.count(id) != 0;
    });
    if (allRead) return 2;
    const bool anyStarted = std::any_of(scenes.begin(), scenes.end(), [&](const std::string& id) {
        return startedScenes.count(id) != 0 || readScenes.count(id) != 0;
    });
    return anyStarted ? 1 : 0;
}

void Player::toggleRead(const std::vector<std::string>& scenes) {
    if (scenes.empty()) return;
    if (readStatus(scenes) == 2) {
        for (const auto& id : scenes) { readScenes.erase(id); startedScenes.erase(id); }
    } else {
        for (const auto& id : scenes) { readScenes.insert(id); startedScenes.insert(id); }
    }
    saveProgress();
}

void Player::setup(json verifiedIndex) {
#ifdef GFLVN_VITA
    // The rear panel has no function in this VN. Disable it at the SDL Vita
    // backend before touch initialization, and prevent one front tap from
    // arriving twice as both a finger event and a synthesized mouse click.
    SDL_setenv("VITA_DISABLE_TOUCH_BACK", "1", 1);
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    SDL_SetHint(SDL_HINT_ENABLE_SCREEN_KEYBOARD, "1");

    // SDL's Vita IME backend expects the application to initialize these
    // services. Without them SDL_StartTextInput silently fails and leaves a
    // focused search field with no system keyboard on screen.
    SceAppUtilInitParam appUtilInit{};
    SceAppUtilBootParam appUtilBoot{};
    const int appUtilResult = sceAppUtilInit(&appUtilInit, &appUtilBoot);
    if (appUtilResult < 0)
        gflvnlog::Line("WARN") << "WARN: sceAppUtilInit failed: " << appUtilResult << "\n";
    SceCommonDialogConfigParam dialogConfig;
    sceCommonDialogConfigParamInit(&dialogConfig);
    const int dialogResult = sceCommonDialogSetConfigParam(&dialogConfig);
    if (dialogResult < 0)
        gflvnlog::Line("WARN") << "WARN: sceCommonDialogSetConfigParam failed: " << dialogResult << "\n";
#endif
    CHECK(SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) == 0, "SDL_Init");
    SDL_StopTextInput();
    // Character atlases are normally 1024/2048 px square and are reduced to
    // Vita's 544 px height. SDL's nearest-neighbour default made their edges
    // visibly blocky despite the high-resolution source artwork.
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
    CHECK((win = SDL_CreateWindow("Girl's Frontline", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                  SCREEN_W, SCREEN_H, 0)) != nullptr, "window");
    CHECK((ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC)) != nullptr ||
          (ren = SDL_CreateRenderer(win, -1, 0)) != nullptr, "renderer");
    // 4096 samples (~93 ms at 44.1 kHz) absorbs short Vita PNG decode spikes
    // without making this non-interactive VN feel laggy.
    audioReady = Mix_OpenAudio(44100, MIX_DEFAULT_FORMAT, 2, 4096) == 0;
    if (!audioReady) gflvnlog::Line("WARN") << "WARN: audio disabled: " << Mix_GetError() << "\n";
    CHECK(TTF_Init() == 0, "ttf");
    const auto fontsAt = gflvnlog::milliseconds();
    const bool latinBuffered = latinFonts.buffer();
    const bool cjkBuffered = cjkFonts.buffer();
    font = latinFonts.open(20);
    nameFont = latinFonts.open(21);
    uiFont = latinFonts.open(12);
    cjkFont = cjkFonts.open(20);
    cjkNameFont = cjkFonts.open(21);
    cjkUiFont = cjkFonts.open(12);
    gflvnlog::Line("INFO") << "font-source latin=" << (latinBuffered ? "memory" : "file")
                         << " cjk=" << (cjkBuffered ? "memory" : "file")
                         << " bytes=" << latinFonts.bufferedBytes() + cjkFonts.bufferedBytes()
                         << " ms=" << gflvnlog::milliseconds() - fontsAt;
    CHECK(font && nameFont && uiFont && cjkFont && cjkNameFont && cjkUiFont, "font load");
#ifdef GFLVN_VITA
    SDL_GameControllerOpen(0);   // vita buttons arrive as controller events
#endif
    // app0: file access is reliable after SDL and the Vita modules are fully
    // initialized. The bootstrap manifest/fonts stay loose; story and media
    // are loaded through the seekable pack from here onwards.
    loadPackIndex(std::move(verifiedIndex));
    autoAdvance = SDL_getenv("GFLVN_AUTO") != nullptr;
    profileAssets = SDL_getenv("GFLVN_PROFILE_ASSETS") != nullptr;
#ifdef GFLVN_VITA
    profileAssets = profileAssets || bool(std::ifstream(std::string(vitaData) + "/profile-assets"));
#endif
#ifdef GFLVN_VITA_BC
    SDL_RendererInfo rendererInfo{};
    if (!SDL_getenv("GFLVN_DISABLE_BC") && !std::ifstream(std::string(vitaData) + "/disable-bc") &&
            SDL_GetRendererInfo(ren, &rendererInfo) == 0) {
        bool bc1 = false, bc3 = false;
        for (Uint32 i = 0; i < rendererInfo.num_texture_formats; ++i) {
            bc1 |= rendererInfo.texture_formats[i] == SDL_FOURCC('G','B','C','1');
            bc3 |= rendererInfo.texture_formats[i] == SDL_FOURCC('G','B','C','3');
        }
        nativeBc = bc1 && bc3;
    }
#endif
    if (!autoAdvance) {
#ifdef GFLVN_VITA
        // SDL_GetPrefPath is not implemented consistently by Vita SDL builds
        // (Vita3K can return no path at all).  Use the conventional per-title
        // ux0 data directory so read/started state survives app restarts on
        // both real hardware and the emulator.
        const std::string saveDir = vitaData;
        sceIoMkdir(saveDir.c_str(), 0777); // EEXIST is harmless
        progressPath = saveDir + "/progress.json";
        loadProgress();
#else
#ifdef GFLVN_NATIVE_TEST
        char* pref = SDL_strdup((root + "/").c_str());
#else
        char* pref = SDL_GetPrefPath("GFLVN", "GirlsFrontline");
#endif
        if (pref) {
            progressPath = std::string(pref) + "progress.json";
            SDL_free(pref);
            loadProgress();
        }
#endif
    }
}

int Player::run() {
    const auto playAt = gflvnlog::milliseconds();

    const auto& events = scene["events"];
    size_t pc = 0;
    int sayPage = 0;
    const json* sayEv = nullptr;
    bool running = true;
    int rc = 0;
    int activeBranch = 0;
    size_t stageEvent = 0;
    if (resuming) {
        pc = bookmark.event;
        activeBranch = bookmark.branch;
        if (!events[pc].contains("stage") && bookmark.stageEvent < pc &&
            events[bookmark.stageEvent].contains("stage")) {
            stageEvent = bookmark.stageEvent;
            syncStage(events[stageEvent]["stage"], stageEvent);
        }
        bgId = bookmark.background;
        nightOn = bookmark.night;
        memoryMaskOn = bookmark.mask;
        snowOn = bookmark.snow;
        sparksOn = bookmark.sparks;
        flamesOn = bookmark.flames;
        blackAlpha = bookmark.black ? 255 : 0;
        if (!bookmark.track.empty()) playMusic(bookmark.track);
        if (bookmark.paused) playMusic("bgm_BGM_Pause");
    }
    // Count non-space UTF-8 bytes so wrapping changes do not skip unread text.
    auto pageUnits = [&](const json& page) {
        const auto text = displayText(page.get_ref<const std::string&>());
        return int(std::count_if(text.begin(), text.end(), [](unsigned char ch){ return !std::isspace(ch); }));
    };
    auto checkpoint = [&]() {
        if (autoAdvance || currentSceneId.empty() || resumePath.empty()) return;
        bookmark = {currentSceneId, events[pc].value("t", ""), bgId, storyTrack,
                    pc, events.size(), sayPage, activeBranch, nightOn, memoryMaskOn,
                    snowOn, sparksOn, flamesOn, blackAlpha != 0, musicPaused, stageEvent};
        bookmark.offset = 0;
        if (sayEv) for (int i = 0; i < sayPage; ++i) bookmark.offset += pageUnits((*sayEv)["text"][i]);
        writer.save(resumePath, bookmark);
    };
    // Present can already wait for vsync. Include rendering in the time budget
    // and service input even during scripted holds and fades.
    auto transition = [&](Uint32 duration, auto frame) {
        const Uint32 start = SDL_GetTicks();
        while (running) {
            SDL_Event e;
            while (SDL_PollEvent(&e)) {
                if (e.type == SDL_QUIT) { running = false; rc = -1; return; }
                if ((e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) ||
                    (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_START)) {
                    running = false; rc = -2; return;
                }
                if ((e.type == SDL_KEYDOWN && !e.key.repeat &&
                     (e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_SPACE || e.key.keysym.sym == SDLK_x)) ||
                    (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_A) ||
                    e.type == SDL_MOUSEBUTTONDOWN || isFrontFingerDown(e)) return;
            }
            const Uint32 before = SDL_GetTicks();
            const Uint32 elapsed = before - start;
            if (elapsed >= duration) return;
            frame(1.f - float(elapsed) / duration);
            const Uint32 spent = SDL_GetTicks() - before;
            const Uint32 interval = std::min<Uint32>(16, duration - elapsed);
            if (spent < interval) SDL_Delay(interval - spent);
        }
    };
    auto fade = [&](Uint32 ms, const json* line) {
        if (settings.reduced) { blackAlpha = 0; return; }
        const Uint8 initial = blackAlpha;
        transition(ms, [&](float remaining) {
            blackAlpha = Uint8(initial * remaining);
            drawAll(sayPage, line);
        });
        blackAlpha = 0;
    };

    uint64_t lastSlowEvent = 0;
    if (!events.empty() && events[0].value("t", "") == "start") warmStoryAudio(pc, activeBranch);

    while (running && pc < events.size()) {
        const auto& ev = events[pc];
        std::string t = ev.value("t", "");
        if (ev.contains("gate") && ev["gate"].get<int>() != activeBranch) {
            pc++;
            continue;
        }
        if (t == "start") { pc++; continue; }
        if (t == "end") break;
        const auto eventAt = gflvnlog::milliseconds();

        if (t == "bg") {
            int delayMs = ev.value("delay_ms", 0);
            if (delayMs > 0) {
                drawAll(sayPage, sayEv);
                transition(delayMs, [](float) {});
                if (!running) break;
            }
            bgId = ev["id"];
            if (ev.value("transition", "") == "slow_fade") {
                blackAlpha = 255;
                fade(1000, nullptr);
            } else if (blackAlpha > 0 && !ev.contains("transition")) {
                fade(500, sayEv);
            }
        } else if (t == "music") {
            playMusic(ev["id"]);
        } else if (t == "sfx") {
            if (ev["id"] == "se_Stop_AVG_loop" || ev["id"] == "se_stop_AVG_applause_indoor") {
                if (audioReady) Mix_HaltChannel(-1);
                pc++;
                continue;
            }
            playSfx(ev["id"]);
        } else if (t == "show" || t == "hide") {
            // These are useful IR diffs, but visible state is committed only by
            // the absolute `stage` snapshot on the following say/choice event.
            // Rendering each diff exposed a one-frame, centrally re-laid-out
            // cast when the player advanced through text quickly.
        } else if (t == "night") {
            nightOn = ev.value("on", false);
        } else if (t == "effect") {
            std::string k = ev.value("kind", "");
            if (k == "black_on") blackAlpha = 255;
            else if (k == "fade_from_black") {
                blackAlpha = 255;
                fade(1000, sayEv);
            } else if (k == "shake") {
                if (settings.reduced) { ++pc; continue; }
                shakeUntil = SDL_GetTicks() + 600;
                transition(600, [&](float) { drawAll(sayPage, sayEv); });
                shakeUntil = 0;
            } else if (k == "flash" || k == "flash_white" || k == "blink") {
                if (settings.reduced) { ++pc; continue; }
                transition(192, [&](float remaining) {
                    flashAlpha = Uint8(220 * remaining);
                    drawAll(sayPage, sayEv);
                });
                flashAlpha = 0;
            } else if (k == "eyes_open") {
                // The preceding bg event has already selected the image, but
                // transition=eyes_open deliberately left the persistent black
                // mask in place. Reveal the image through the eyelid aperture
                // instead of fading the full background before this effect.
                blackAlpha = 0;
                if (!settings.reduced) transition(448, [&](float remaining) {
                    eyeMaskHeight = int(SCREEN_H / 2 * remaining);
                    drawAll(sayPage, nullptr);
                });
                eyeMaskHeight = 0;
            } else if (k == "memory_mask_on") {
                memoryMaskOn = true;
            } else if (k == "masks_off") {
                memoryMaskOn = false;
            } else if (k == "snow_on") {
                snowOn = true;
            } else if (k == "sparks_on") {
                sparksOn = true;
            } else if (k == "sparks_off") {
                sparksOn = false;
            } else if (k == "flames_on") {
                flamesOn = true;
            } else if (k == "particles_off") {
                snowOn = sparksOn = flamesOn = false;
            }
        } else if (t == "say") {
            prepareDialogueEvent(pc);
            if (ev.contains("stage")) syncStage(ev["stage"], pc);
            const auto* pages = dialoguePages(ev);
            if (!pages || pages->empty()) {
                logStoryIssue("empty dialogue", pc);
                ++pc;
                continue;
            }
            sayEv = &ev;
            sayPage = resuming ? std::clamp(bookmark.page, 0, int(pages->size()) - 1) : 0;
            if (resuming && bookmark.offset >= 0) {
                int remaining = bookmark.offset;
                sayPage = 0;
                while (sayPage + 1 < int(pages->size())) {
                    const int length = pageUnits((*pages)[sayPage]);
                    if (remaining < length) break;
                    remaining -= length;
                    ++sayPage;
                }
            }
            visibleChars = 0;
            textAnimating = true;
        } else if (t == "choice") {
            if (ev.contains("stage")) syncStage(ev["stage"], pc);
            storyUiHidden = false;
            sayPage = 0;
            choiceEv = &ev;
            choiceIndex = 0;
        }

        // gfStory-en consumes background/audio/class updates until it reaches
        // a text or selection boundary. Do the same: never present transient
        // show/hide states between two user-visible lines.
        if (t == "say" || t == "choice") {
            if (ev.contains("stage")) stageEvent = pc;
            drawAll(sayPage, sayEv);
            // Keep the original reading position through repeated size changes.
            // A reflowed page may begin before the saved word.
            if (!resuming) checkpoint();
            resuming = false;
        }
        const auto eventDoneAt = gflvnlog::milliseconds();
        if (reportSlow(eventDoneAt, eventAt, lastSlowEvent)) {
            gflvnlog::Line("INFO") << "story-slow-event scene=" << currentSceneId << " event=" << pc
                                 << " type=" << t << " detail=" << ev.value(t == "effect" ? "kind" : "id", "")
                                 << " delay_ms=" << ev.value("delay_ms", 0) << " ms=" << eventDoneAt - eventAt;
        }

        if (t == "say" && SDL_getenv("GFLVN_SHOT_CALL_AT") &&
            std::any_of(stage.begin(), stage.end(), [](const Sprite& s){ return s.remote && !s.leaving; })) {
            SDL_Delay((Uint32)std::max(0, std::atoi(SDL_getenv("GFLVN_SHOT_CALL_AT"))));
            drawAll(sayPage, sayEv);
            captureShot();
        }

        if (sayEv && !SDL_getenv("GFLVN_SHOT_REMOTE") && !SDL_getenv("GFLVN_SHOT_CALL_AT") &&
            !SDL_getenv("GFLVN_SHOT_AT_CHARS")) captureShot();

        if (t == "choice") {
            bool chosen = false;
            if (autoAdvance) {
                activeBranch = 1;
                chosen = true;
            }
            bool wasStageMoving = stageMotionActive(SDL_GetTicks());
            while (!chosen && running) {
                SDL_Event e;
                while (SDL_PollEvent(&e)) {
                    if (toggleFavorite(e)) { drawAll(sayPage, sayEv); continue; }
                    if (e.type == SDL_QUIT) { running = false; rc = -1; break; }
                    if (e.type == SDL_KEYDOWN) {
                        if (e.key.keysym.sym == SDLK_ESCAPE) { running = false; rc = -2; break; }
                        if (e.key.keysym.sym == SDLK_UP) choiceIndex--;
                        else if (e.key.keysym.sym == SDLK_DOWN) choiceIndex++;
                        else if (e.key.keysym.sym >= SDLK_1 && e.key.keysym.sym <= SDLK_9)
                            choiceIndex = e.key.keysym.sym - SDLK_1;
                        else if (e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_SPACE ||
                                 e.key.keysym.sym == SDLK_x) chosen = true;
                    }
#ifdef GFLVN_VITA
                    else if (e.type == SDL_CONTROLLERBUTTONDOWN) {
                        if (e.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_UP) choiceIndex--;
                        else if (e.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) choiceIndex++;
                        else if (e.cbutton.button == SDL_CONTROLLER_BUTTON_A) chosen = true;
                        else if (e.cbutton.button == SDL_CONTROLLER_BUTTON_START) { running = false; rc = -2; }
                    }
#endif
                    else if (e.type == SDL_MOUSEBUTTONDOWN || isFrontFingerDown(e)) {
                        int mx = e.type == SDL_MOUSEBUTTONDOWN ? e.button.x : (int)(e.tfinger.x * SCREEN_W);
                        int my = e.type == SDL_MOUSEBUTTONDOWN ? e.button.y : (int)(e.tfinger.y * SCREEN_H);
                        int count = (int)(*choiceEv)["options"].size();
                        int totalH = count * 42 + (count - 1) * 10;
                        int y0 = (SCREEN_H - 160 - totalH) / 2;
                        int row = (my - y0) / 52;
                        if (mx >= (SCREEN_W - std::min((int)(SCREEN_W * .75f), 672)) / 2 &&
                            mx <= (SCREEN_W + std::min((int)(SCREEN_W * .75f), 672)) / 2 &&
                            my >= y0 && row >= 0 && row < count && my - y0 - row * 52 < 42) {
                            choiceIndex = row;
                            chosen = true;
                        }
                    }
                    int count = (int)(*choiceEv)["options"].size();
                    choiceIndex = std::clamp(choiceIndex, 0, std::max(0, count - 1));
                    if (chosen || !running) break;
                    drawAll(sayPage, sayEv);
                }
                const Uint32 now = SDL_GetTicks();
                const bool moving = stageMotionActive(now);
                if (!chosen && running && (moving || wasStageMoving)) drawAll(sayPage, sayEv);
                wasStageMoving = moving;
                if (!chosen && running) SDL_Delay(moving ? 16 : 50);
            }
            if (chosen) {
                activeBranch = choiceIndex + 1;
                warmStoryAudio(pc, activeBranch);
            }
            choiceEv = nullptr;
        } else if (t == "say") {
            // wait for advance through all pages of this line
            bool lineDone = false;
            const auto pageLength = [&] {
                return utf8Length(displayText((*sayEv)["text"][sayPage].get_ref<const std::string&>()));
            };
            int pageChars = pageLength();
            autoPageAt = SDL_GetTicks();
            Uint32 charStartedAt = autoPageAt;
            Uint32 lastFrameAt = 0;
            bool wasStageMoving = stageMotionActive(SDL_GetTicks());
            warmStoryAudio(pc, activeBranch);
            startPrefetch(pc, activeBranch);
            while (!lineDone && running) {
                SDL_Event e;
                while (SDL_PollEvent(&e)) {
                    if (toggleFavorite(e)) { drawAll(sayPage, sayEv); continue; }
                    bool adv = false;
                    if (e.type == SDL_QUIT) { running = false; rc = -1; }
                    else if (e.type == SDL_KEYDOWN) {
                        if (showLog || showScript) {
                            if (e.key.keysym.sym == SDLK_UP) {
                                if (showLog) historyScroll = std::min(std::max(0, (int)history.size() - 1), historyScroll + 1);
                                else scriptScroll = std::max(0, scriptScroll - 1);
                            } else if (e.key.keysym.sym == SDLK_DOWN) {
                                if (showLog) historyScroll = std::max(0, historyScroll - 1);
                                else scriptScroll++;
                            } else if (e.key.keysym.sym == SDLK_ESCAPE || e.key.keysym.sym == SDLK_RETURN ||
                                       e.key.keysym.sym == SDLK_SPACE || e.key.keysym.sym == SDLK_x) {
                                showLog = showScript = false;
                            }
                            drawAll(sayPage, sayEv);
                            continue;
                        }
                        if (e.key.keysym.sym == SDLK_ESCAPE) { running = false; rc = -2; }
                        else if (e.key.keysym.sym == SDLK_SPACE || e.key.keysym.sym == SDLK_RETURN ||
                                 e.key.keysym.sym == SDLK_x) adv = true;
                        else if (e.key.keysym.sym == SDLK_l) {
                            showLog = true; showScript = false; historyScroll = 0; drawAll(sayPage, sayEv);
                        }
                        else if (e.key.keysym.sym == SDLK_a) { autoMode = !autoMode; autoPageAt = SDL_GetTicks(); drawAll(sayPage, sayEv); }
                    }
#ifdef GFLVN_VITA
                    else if (e.type == SDL_CONTROLLERBUTTONDOWN) {
                        if (showLog || showScript) {
                            if (e.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_UP) {
                                if (showLog) historyScroll = std::min(std::max(0, (int)history.size() - 1), historyScroll + 1);
                                else scriptScroll = std::max(0, scriptScroll - 1);
                            } else if (e.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) {
                                if (showLog) historyScroll = std::max(0, historyScroll - 1);
                                else scriptScroll++;
                            } else if (e.cbutton.button == SDL_CONTROLLER_BUTTON_B ||
                                       e.cbutton.button == SDL_CONTROLLER_BUTTON_A ||
                                       e.cbutton.button == SDL_CONTROLLER_BUTTON_BACK) {
                                showLog = showScript = false;
                            }
                            drawAll(sayPage, sayEv);
                            continue;
                        }
                        if (e.cbutton.button == SDL_CONTROLLER_BUTTON_START) { running = false; rc = -2; }
                        else if (e.cbutton.button == SDL_CONTROLLER_BUTTON_B) {
                            storyUiHidden = !storyUiHidden;
                            drawAll(sayPage, sayEv);
                        }
                        else if (e.cbutton.button == SDL_CONTROLLER_BUTTON_X ||
                                 e.cbutton.button == SDL_CONTROLLER_BUTTON_BACK) {
                            showLog = true; showScript = false; historyScroll = 0; drawAll(sayPage, sayEv);
                        }
                        else if (e.cbutton.button == SDL_CONTROLLER_BUTTON_Y) { autoMode = !autoMode; autoPageAt = SDL_GetTicks(); drawAll(sayPage, sayEv); }
                        else if (e.cbutton.button == SDL_CONTROLLER_BUTTON_A) adv = true;
                    }
#endif
                    else if (e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) {
                        if (showLog || showScript) {
                            showLog = showScript = false; drawAll(sayPage, sayEv); continue;
                        }
                        int hit = storyUiHidden ? -1 : toolbarHit(e.button.x, e.button.y);
                        if (hit == 0) { running = false; rc = -2; }
                        else if (hit == 1) { showScript = true; showLog = false; scriptScroll = 0; drawAll(sayPage, sayEv); }
                        else if (hit == 2) { showLog = true; showScript = false; historyScroll = 0; drawAll(sayPage, sayEv); }
                        else if (hit == 3) { autoMode = !autoMode; autoPageAt = SDL_GetTicks(); drawAll(sayPage, sayEv); }
                        else if (!storyUiHidden && autoMode && e.button.x >= 263 && e.button.x <= 365 && e.button.y >= 8 && e.button.y <= 53) {
                            settings.autoSpeed = std::clamp(1 + (e.button.x - 263) / 10, 1, 10);
                            drawAll(sayPage, sayEv);
                        }
                        else adv = true;
                    }
                    else if (isFrontFingerDown(e)) {
                        if (showLog || showScript) {
                            showLog = showScript = false; drawAll(sayPage, sayEv); continue;
                        }
                        int fx = (int)(e.tfinger.x * SCREEN_W), fy = (int)(e.tfinger.y * SCREEN_H);
                        int hit = storyUiHidden ? -1 : toolbarHit(fx, fy);
                        if (hit == 0) { running = false; rc = -2; }
                        else if (hit == 1) { showScript = true; showLog = false; scriptScroll = 0; drawAll(sayPage, sayEv); }
                        else if (hit == 2) { showLog = true; showScript = false; historyScroll = 0; drawAll(sayPage, sayEv); }
                        else if (hit == 3) { autoMode = !autoMode; autoPageAt = SDL_GetTicks(); drawAll(sayPage, sayEv); }
                        else if (!storyUiHidden && autoMode && fx >= 263 && fx <= 365 && fy >= 8 && fy <= 53) {
                            settings.autoSpeed = std::clamp(1 + (fx - 263) / 10, 1, 10);
                            drawAll(sayPage, sayEv);
                        }
                        else adv = true;
                    }
                    if (adv) {
                        if (textAnimating) {
                            visibleChars = pageChars;
                            textAnimating = false;
                            autoPageAt = SDL_GetTicks();
                        }
                        else {
                            sayPage++;
                            if (sayPage >= (int)(*sayEv)["text"].size()) lineDone = true;
                            else {
                                visibleChars = 0;
                                checkpoint();
                                pageChars = pageLength();
                                textAnimating = true;
                                charStartedAt = SDL_GetTicks();
                            }
                        }
                        if (lineDone) break;
                        drawAll(sayPage, sayEv);
                    }
                }
                Uint32 now = SDL_GetTicks();
                if (running && !lineDone && !showLog && !showScript && textAnimating) {
                    const int count = pageChars;
                    const bool animatedScene = stageMotionActive(now) || wasStageMoving ||
                                               animatedEffects();
                    const bool testTypewriter = SDL_getenv("GFLVN_TEST_TYPEWRITER") != nullptr;
                    const int interval = settings.interval();
                    int nextVisible = (autoAdvance && !testTypewriter) || interval == 0
                        ? count : std::min(count, int((now - charStartedAt) / interval) + 1);
                    if (nextVisible != visibleChars || (animatedScene && now - lastFrameAt >= 33)) {
                        visibleChars = nextVisible;
                        if (visibleChars >= count) {
                            textAnimating = false;
                            autoPageAt = now; // scheduleAuto starts when AnimatedText finishes
                        }
                        drawAll(sayPage, sayEv);
                        if (const char* shotAt = SDL_getenv("GFLVN_SHOT_AT_CHARS")) {
                            const char* shotName = SDL_getenv("GFLVN_SHOT_NAME");
                            const bool nameMatches = !shotName || (*sayEv).value("name", "") == shotName;
                            if (nameMatches && visibleChars == std::max(0, std::atoi(shotAt))) captureShot();
                        }
                        if (!textAnimating && SDL_getenv("GFLVN_SHOT_REMOTE") &&
                            std::any_of(stage.begin(), stage.end(), [](const Sprite& s){ return s.remote; })) {
                            // Headless auto tests otherwise capture the first frame of
                            // the 200 ms sprite entrance (correctly still transparent).
                            SDL_Delay(400);
                            drawAll(sayPage, sayEv);
                            captureShot();
                        }
                        lastFrameAt = now;
                    }
                }
                const bool stageMoving = stageMotionActive(now);
                if (running && !lineDone && !showLog && !showScript && !textAnimating &&
                    ((wasStageMoving && !stageMoving) ||
                     ((stageMoving || animatedEffects()) && now - lastFrameAt >= 33))) {
                    drawAll(sayPage, sayEv);
                    lastFrameAt = now;
                }
                if (running && !lineDone && !showLog && !showScript && !textAnimating && (autoAdvance || autoMode)) {
                    Uint32 delay = autoAdvance ? 0 : (Uint32)((pageChars / 20.0) * (5000.0 / settings.autoSpeed));
                    if (now - autoPageAt >= delay) {
                        sayPage++;
                        if (sayPage >= (int)(*sayEv)["text"].size()) lineDone = true;
                        else {
                            visibleChars = 0;
                            checkpoint();
                            pageChars = pageLength();
                            textAnimating = true;
                            charStartedAt = now;
                        }
                        if (!lineDone) drawAll(sayPage, sayEv);
                    }
                }
                wasStageMoving = stageMoving;
                const bool moving = textAnimating || stageMoving || animatedEffects();
                if (!lineDone && running) SDL_Delay(moving ? 16 : 50);
            }
            // record full line in backlog
            std::string joined;
            for (auto& pg : (*sayEv)["text"]) joined += displayText(pg.get<std::string>()) + " ";
            history.emplace_back((*sayEv).value("name", ""), joined);
            if (history.size() > 200) history.erase(history.begin());
            sayEv = nullptr;
        }
        pc++;
    }
    if (callSessionActive) {
        callSessionActive = false;
        playSfx("se_AVG_tele_disconnect");
    }
    finishAudioAhead();
    finishPrefetch();
    if (rc == 0 && !autoAdvance && !currentSceneId.empty()) {
        startedScenes.insert(currentSceneId);
        readScenes.insert(currentSceneId);
        if (bookmark.scene == currentSceneId) {
            bookmark = {};
            writer.save(resumePath, json::object());
        }
        saveProgress();
    } else if (!autoAdvance) {
        saveProgress();
    }
    // This runtime returns to story selection after a scene or Menu press.
    // Unlike gfStory's overlaid web drawer, there is no player behind that
    // screen, so carrying its BGM into the menu is both wrong and wasteful.
    if (audioReady) {
        stopMusic();
    }
    logVitaMemory();
    gflvnlog::Line("INFO") << "scene-end scene=" << currentSceneId << " result=" << rc
                         << " outcome=" << (rc == -1 ? "quit" : rc == -2 ? "back-to-menu" : "finished")
                         << " play_ms=" << gflvnlog::milliseconds() - playAt;
    return rc;
}

bool Player::playStartup() {
    // Use the same front-touch gate as the story/menu. Consume skip input
    // here, before any menu selection loop begins.
    enum class Input { None, Skip, Quit };
    const auto waitInput = [](int timeout, bool canSkip) {
        SDL_Event event{};
        if (!SDL_WaitEventTimeout(&event, timeout)) return Input::None;
        Input result = Input::None;
        do {
            if (event.type == SDL_QUIT) return Input::Quit;
            if (canSkip && (isFrontFingerDown(event) ||
                (event.type == SDL_MOUSEBUTTONDOWN && event.button.button == SDL_BUTTON_LEFT) ||
                (event.type == SDL_KEYDOWN && !event.key.repeat && event.key.keysym.sym == SDLK_ESCAPE) ||
                (event.type == SDL_CONTROLLERBUTTONDOWN && event.cbutton.button == SDL_CONTROLLER_BUTTON_B)))
                result = Input::Skip;
        } while (SDL_PollEvent(&event));
        return result;
    };
    using Surface = std::unique_ptr<SDL_Surface, decltype(&SDL_FreeSurface)>;
    using Texture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;
    const auto present = [&](SDL_Texture* texture, const SDL_Rect* destination, bool showSkipHint) {
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, texture, nullptr, destination);
        if (showSkipHint) drawButtonHints({{HintButton::Touch, tr("Touch to skip", u8"触摸跳过")},
                                          {HintButton::Circle, tr("Skip", u8"跳过")}});
        SDL_RenderPresent(ren);
    };
    const auto directory = mediaRoot() + "/startup/";
    {
        Surface image(IMG_Load((directory + "splash.png").c_str()), SDL_FreeSurface);
        if (image && image->w == SCREEN_W && image->h == SCREEN_H) {
            Texture still(SDL_CreateTextureFromSurface(ren, image.get()), SDL_DestroyTexture);
            image.reset();
            if (still) {
                SDL_SetTextureBlendMode(still.get(), SDL_BLENDMODE_BLEND);
                const auto waitSplash = [&](Uint64 duration) {
                    const Uint64 end = SDL_GetTicks64() + duration;
                    for (Uint64 now = SDL_GetTicks64(); now < end; now = SDL_GetTicks64()) {
                        if (waitInput(int(std::min<Uint64>(50, end - now)), false) == Input::Quit)
                            return false;
                    }
                    return true;
                };
                const auto fadeSplash = [&](SDL_Texture* texture, Uint64 duration, bool fadeIn) {
                    const Uint64 start = SDL_GetTicks64();
                    const Uint64 end = start + duration;
                    Uint64 nextFrame = start;
                    // Update only alpha on the original texture, paced at about 30 fps.
                    while (true) {
                        const Uint64 now = SDL_GetTicks64();
                        if (now >= nextFrame) {
                            const Uint64 elapsed = std::min(now - start, duration);
                            const auto alpha = Uint8(elapsed * 255 / duration);
                            SDL_SetTextureAlphaMod(texture, fadeIn ? alpha : Uint8(255 - alpha));
                            present(texture, nullptr, false);
                            if (elapsed == duration) return true;
                            nextFrame = std::min(end, start + (elapsed / 33 + 1) * 33);
                        }
                        const Uint64 after = SDL_GetTicks64();
                        if (waitInput(after < nextFrame ? int(nextFrame - after) : 0, false) == Input::Quit)
                            return false;
                    }
                };
                if (!fadeSplash(still.get(), 3000, true) || !waitSplash(4000) ||
                    !fadeSplash(still.get(), 3000, false)) return false;
            }
        }
    }
    StartupVideo video;
    const std::string opPath = directory + "op.gfop";
    if (!std::ifstream(opPath, std::ios::binary)) return true;
    if (!video.open(opPath)) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Invalid startup video, continuing to the title");
        return true;
    }
    const SDL_Rect screen{0, (SCREEN_H - 540) / 2, SCREEN_W, 540};
    Texture textures[2]{{nullptr, SDL_DestroyTexture}, {nullptr, SDL_DestroyTexture}};
    const auto upload = [&](Uint32 index, int slot) {
        Surface frame(video.decode(index), SDL_FreeSurface);
        if (!frame || frame->w != 640 || frame->h != 360) return false;
        auto& texture = textures[slot];
        if (!texture) texture.reset(SDL_CreateTexture(ren, SDL_PIXELFORMAT_RGBA32,
                                                      SDL_TEXTUREACCESS_STREAMING, 640, 360));
        if (!texture) return false;
        void* pixels = nullptr;
        int pitch = 0;
        if (SDL_LockTexture(texture.get(), nullptr, &pixels, &pitch) < 0) return false;
        const int result = SDL_ConvertPixels(640, 360, frame->format->format, frame->pixels, frame->pitch,
                                             SDL_PIXELFORMAT_RGBA32, pixels, pitch);
        SDL_UnlockTexture(texture.get());
        return result == 0;
    };
    if (!upload(0, 0)) {
        SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Cannot decode the first OP frame, continuing to the title");
        return true;
    }
    auto input = waitInput(0, true);
    if (input != Input::None) return input != Input::Quit;
    playStartupMusic("op.ogg", 0);
    const Uint64 started = SDL_GetTicks64();
    present(textures[0].get(), &screen, true);
    Uint32 shown = 0;
    int slot = 0;
    while (true) {
        const Uint64 elapsed = SDL_GetTicks64() - started;
        const auto deadline = video.frameTime(shown + 1);
        input = waitInput(elapsed >= deadline ? 0 : int(std::min<Uint64>(12, deadline - elapsed)), true);
        if (input != Input::None) break;
        const auto target = video.frameAt(SDL_GetTicks64() - started);
        if (target >= video.count()) break;
        if (target == shown) continue;
        slot ^= 1;
        if (!upload(static_cast<Uint32>(target), slot)) {
            SDL_LogWarn(SDL_LOG_CATEGORY_APPLICATION, "Cannot decode OP frame %u, continuing to the title", unsigned(target));
            break;
        }
        // An input received while decoding still takes effect before a frame is presented.
        input = waitInput(0, true);
        if (input != Input::None) break;
        present(textures[slot].get(), &screen, true);
        shown = static_cast<Uint32>(target);
    }
    stopMusic();
    if (input == Input::Skip) {
        SDL_PumpEvents();
        SDL_FlushEvent(SDL_MOUSEBUTTONDOWN);
        // Avoid activation of a menu item by a synthetic tap or a second finger
        // event queued during the hand-off. Do not flush SDL_QUIT.
        SDL_FlushEvents(SDL_FINGERDOWN, SDL_FINGERMOTION);
    }
    return input != Input::Quit;
}

const Tex* Player::loadTitleArt() {
    if (!titleArtChecked) {
        titleArtChecked = true;
        SDL_Surface* surface = IMG_Load((mediaRoot() + "/title.jpg").c_str());
        if (surface) {
            if (surface->w == SCREEN_W && surface->h == SCREEN_H)
                titleArt = {SDL_CreateTextureFromSurface(ren, surface), surface->w, surface->h};
            SDL_FreeSurface(surface);
        }
        if (!titleArt.tex) {
#ifdef GFLVN_VITA
            const char* cover = "app0:/sce_sys/livearea/contents/bg.png";
#else
            const char* cover = "runtime/sce_sys/livearea/contents/bg.png";
#endif
            if (SDL_Surface* art = IMG_Load(cover)) {
                titleArt = {SDL_CreateTextureFromSurface(ren, art), art->w, art->h};
                SDL_FreeSurface(art);
            }
        }
    }
    return titleArt.tex ? &titleArt : nullptr;
}

int Player::pickScene(const std::vector<std::string>& names, const std::string& title,
                      const std::vector<std::vector<std::string>>& descendants,
                      const std::vector<std::string>& logos,
                      const std::vector<std::string>& wallpapers,
                      const std::string& fixedLogo, const std::string& fixedWallpaper,
                      bool allowBack) {
    if (autoAdvance && !names.empty()) return 0;  // CI / smoke test
    const auto menuAt = gflvnlog::milliseconds();
    const bool titlePage = !allowBack;
    const char* page = titlePage ? "title" : "list";
    int count = static_cast<int>(names.size());
    std::vector<int> rows;
    for (int i = 0; i < count; ++i) rows.push_back(i);
    gflvnlog::Line("INFO") << "menu-open page=" << page << " items=" << count << " title=" << title;
    if (!SDL_getenv("GFLVN_SHOT_MENU")) startTitleMusic();
    int sel = 0;
    const Tex* titleImage = titlePage ? loadTitleArt() : nullptr;
    const SDL_Rect drawer = titlePage ? SDL_Rect{24, 30, 365, 492} : SDL_Rect{22, 18, 392, 508};
    const int rowH = titlePage ? 33 : 39;
    const SDL_Rect searchBox{drawer.x + 16, drawer.y + 59, drawer.w - 32, 27};
    const int y0 = drawer.y + 92;
    const int listWidth = drawer.w - 32, listX = drawer.x + 16;
    const int visibleRows = (drawer.y + drawer.h - 26 - y0) / rowH;
    constexpr SDL_Color ink{237,241,243,255}, muted{170,180,190,255};
    constexpr SDL_Color gold{248,195,100,255};
    MenuSelectionMotion selectionMotion;
    bool wasAnimating = false;
    int lastSelection = -1;
    const auto fill = [&](const SDL_Rect& r, SDL_Color c) {
        SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
        SDL_RenderFillRect(ren, &r);
    };
    const auto outline = [&](const SDL_Rect& r, SDL_Color c) {
        SDL_SetRenderDrawColor(ren, c.r, c.g, c.b, c.a);
        SDL_RenderDrawRect(ren, &r);
    };
    int heldDirection = 0;
    Uint32 nextRepeatAt = 0;
    bool dirty = true;
    bool firstMenuFramePending = true;
    const auto confirm = [&](int row) {
        const int index = rows.at(row);
        gflvnlog::Line("INFO") << "menu-select page=" << page << " row=" << index + 1
                             << " title=" << title << " item=" << names[index];
        return index;
    };
    const auto back = [&]() {
        gflvnlog::Line("INFO") << "menu-back page=" << page << " title=" << title;
        return -1;
    };
    const auto moveSelection = [&](int direction) {
        if (count < 2) return;
        const int next = (sel + direction + count) % count;
        if (std::abs(next - sel) != 1) selectionMotion.reset();
        sel = next;
        dirty = true;
    };
    const auto beginRepeat = [&](int direction) {
        moveSelection(direction);
        heldDirection = direction;
        nextRepeatAt = SDL_GetTicks() + 320;
    };
    // Owned by this menu invocation: returning to another list must not reuse its pixels.
    using MenuTexture = std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;
    MenuTexture base(nullptr, SDL_DestroyTexture);
    if (SDL_RenderTargetSupported(ren))
        base.reset(SDL_CreateTexture(ren, SDL_PIXELFORMAT_ABGR8888,
                                     SDL_TEXTUREACCESS_TARGET, SCREEN_W, SCREEN_H));
    if (base) SDL_SetTextureBlendMode(base.get(), SDL_BLENDMODE_NONE);
    bool menuBaseDirty = true;
    int baseFirst = -1;
    int previewSelection = count ? 0 : -1;
    bool searchFocused = false;
    std::string query;
    auto closeSearch = [&](bool cancelSystemKeyboard) {
#ifdef GFLVN_VITA
        if (cancelSystemKeyboard && SDL_IsScreenKeyboardShown(win)) {
            sceImeDialogAbort();
            // Let SDL collect and terminate the aborted common dialog before
            // disabling text input; its Vita HideScreenKeyboard cannot abort
            // a dialog which is still in the running state.
            SDL_PumpEvents();
        }
#else
        (void)cancelSystemKeyboard;
#endif
        SDL_StopTextInput();
        searchFocused = false;
        heldDirection = 0;
        menuBaseDirty = dirty = true;
    };
    auto focusSearch = [&]() {
        if (searchFocused) return;
        SDL_StartTextInput();
#ifdef GFLVN_VITA
        searchFocused = SDL_IsScreenKeyboardShown(win);
        if (!searchFocused) {
            gflvnlog::Line("WARN") << "WARN: Vita search keyboard failed to open: " << SDL_GetError() << "\n";
            SDL_StopTextInput();
        }
#else
        searchFocused = true;
#endif
        heldDirection = 0;
        menuBaseDirty = dirty = true;
    };
    const auto refilter = [&]() {
        auto lower = [](std::string value) {
            for (auto& ch : value) ch = char(std::tolower(static_cast<unsigned char>(ch)));
            return value;
        };
        rows.clear();
        const auto needle = lower(query);
        for (int i = 0; i < int(names.size()); ++i)
            if (needle.empty() || lower(names[i]).find(needle) != std::string::npos) rows.push_back(i);
        count = int(rows.size());
        sel = 0;
        lastSelection = -1;
        previewSelection = count ? 0 : -1;
        selectionMotion.reset();
        menuBaseDirty = dirty = true;
    };
    Uint32 previewAt = 0;
    const bool changesPreview = !wallpapers.empty() || !logos.empty();
    const int footer = drawer.y + drawer.h - 23;
    const auto canMarkRead = [&]() {
        return count > 0 && rows[sel] < (int)descendants.size() && !descendants[rows[sel]].empty();
    };
    const auto markRead = [&]() {
        if (canMarkRead()) {
            toggleRead(descendants[rows[sel]]);
            menuBaseDirty = dirty = true;
        }
    };
    const auto firstVisible = [&]() {
        // Keep the visible rows stable on ordinary up/down changes. Move the
        // viewport at the page boundary instead of rebuilding it on each step.
        return std::min((sel / visibleRows) * visibleRows, std::max(0, count - visibleRows));
    };
    const auto renderMenuBase = [&](int first, int last) {
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_NONE);
        SDL_SetRenderDrawColor(ren, 17, 23, 31, 255);
        SDL_RenderClear(ren);
        std::string wallpaper = fixedWallpaper;
        if (previewSelection >= 0 && rows[previewSelection] < (int)wallpapers.size() && !wallpapers[rows[previewSelection]].empty())
            wallpaper = wallpapers[rows[previewSelection]];
        const Tex* artTexture = wallpaper.empty() ? nullptr : getTex(wallpaper);
        if (artTexture && !artTexture->tex) artTexture = nullptr;
        if (titlePage && !artTexture) artTexture = titleImage;
        if (artTexture) {
            const double scale = std::max(double(SCREEN_W) / artTexture->w, double(SCREEN_H) / artTexture->h);
            const int artW = int(std::ceil(artTexture->w * scale)), artH = int(std::ceil(artTexture->h * scale));
            SDL_Rect dst{(SCREEN_W - artW) / 2, (SCREEN_H - artH) / 2, artW, artH};
            SDL_RenderCopy(ren, artTexture->tex, nullptr, &dst);
        }
        SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
        fill(drawer, {15,20,27, Uint8(artTexture ? 229 : 255)});
        outline(drawer, {181,197,213,75});
        fill({drawer.x, drawer.y, 52, 2}, gold);
        drawText(titlePage ? "GFL / STORY ARCHIVE" : "GFL / STORY INDEX", uiFont, gold,
                 drawer.x + 16, drawer.y + 9);
        SDL_Rect heading{drawer.x + 16, drawer.y + 26, drawer.w - 32, 29};
        SDL_RenderSetClipRect(ren, &heading);
        drawText(title, nameFont, ink, heading.x, heading.y);
        SDL_RenderSetClipRect(ren, nullptr);
        fill(searchBox, {30,39,50,255});
        outline(searchBox, searchFocused ? gold : SDL_Color{83,98,111,255});
        SDL_RenderSetClipRect(ren, &searchBox);
        drawText(query.empty() ? tr("Search", u8"搜索") : query, uiFont,
                 query.empty() ? muted : ink, searchBox.x + 8, searchBox.y + 5);
        SDL_RenderSetClipRect(ren, nullptr);
        if (titlePage) drawText("0.12  /  Haskō + ATSPwang618", uiFont, muted, listX, footer + 2);
        for (int i = first; i < last; ++i) {
            const int y = y0 + (i - first) * rowH;
            if (i + 1 < last) fill({listX + 10, y + rowH - 1, listWidth - 20, 1}, {161,174,186,34});
            const bool showMarker = rows[i] < (int)descendants.size() && !descendants[rows[i]].empty();
            if (showMarker) {
                const int status = readStatus(descendants[rows[i]]);
                const SDL_Rect marker{listX + 13, y + (rowH - 7) / 2, 7, 7};
                if (status == 2) fill(marker, {153,210,185,255});
                else if (status == 1) fill(marker, gold);
                else outline(marker, {142,157,170,224});
            }
            const char* label = names[rows[i]].c_str() + (names[rows[i]].rfind(">  ", 0) == 0 ? 3 : 0);
            const int textX = listX + (showMarker ? 31 : 13);
            if (const Tex* image = getTextTexture(label, font, ink)) {
                const int width = std::min(image->w, listX + listWidth - textX - 22);
                const SDL_Rect src{0, 0, width, image->h};
                const SDL_Rect dst{textX, y + (rowH - image->h) / 2, width, image->h};
                SDL_RenderCopy(ren, image->tex, &src, &dst);
            }
        }
        if (!count) drawText(tr("No stories", u8"暂无剧情"), uiFont, muted, listX + 10, y0 + 14);
        fill({listX, footer - 3, listWidth, 1}, {161,174,186,53});
        std::string logo = fixedLogo;
        if (previewSelection >= 0 && rows[previewSelection] < (int)logos.size() && !logos[rows[previewSelection]].empty())
            logo = logos[rows[previewSelection]];
        if (!logo.empty()) {
            const Tex* art = getTex(logo);
            if (art->tex) {
                const double scale = std::min(1.0, std::min(300.0 / art->w, 150.0 / art->h));
                const int logoW = int(art->w * scale), logoH = int(art->h * scale);
                SDL_Rect dst{SCREEN_W - logoW - 24, SCREEN_H - logoH - 20, logoW, logoH};
                SDL_RenderCopy(ren, art->tex, nullptr, &dst);
            }
        }
    };
    const auto drawMenuSelectionOverlay = [&](int first, const SDL_Rect& visibleList, Uint32 frameAt) {
        if (count) {
            SDL_SetRenderDrawBlendMode(ren, SDL_BLENDMODE_BLEND);
            SDL_RenderSetClipRect(ren, &visibleList);
            const int y = int(std::lround(selectionMotion.position(frameAt)));
            const Uint8 alpha = Uint8(25 + 18 * selectionMotion.progress(frameAt));
            fill({listX, y + 1, listWidth, rowH - 3}, {248,195,100,alpha});
            fill({listX, y + 4, 3, rowH - 9}, gold);
            drawText(">", uiFont, gold, listX + listWidth - 16, y0 + (sel - first) * rowH + (rowH - 16) / 2);
            SDL_RenderSetClipRect(ren, nullptr);
            const std::string page = std::to_string(sel + 1) + " / " + std::to_string(count);
            if (const Tex* text = getTextTexture(page, uiFont, muted)) {
                SDL_Rect dst{listX + listWidth - text->w, footer + 2, text->w, text->h};
                SDL_RenderCopy(ren, text->tex, nullptr, &dst);
            }
        }
        const char* readHint = nullptr;
        if (canMarkRead()) readHint = tr("Toggle read", u8"切换已读");
        const char* backHint = nullptr;
        if (allowBack) backHint = tr("Back", u8"返回");
        drawButtonHints({{HintButton::Dpad, count > 1 ? tr("Select", u8"选择") : nullptr},
                         {HintButton::Cross, count ? tr("Confirm", u8"确认") : nullptr},
                         {HintButton::Triangle, tr("Search", u8"搜索")},
                         {HintButton::Circle, backHint}, {HintButton::Square, readHint}}, drawer.x);
    };
    while (true) {
        const int first = firstVisible();
        const int last = std::min(count, first + visibleRows);
        const SDL_Rect visibleList{listX, y0, listWidth, (last - first) * rowH};
        const Uint32 frameAt = SDL_GetTicks();
        if (count) {
            if (settings.reduced || first != baseFirst) selectionMotion.reset();
            selectionMotion.retarget(y0 + (sel - first) * rowH, frameAt, sel != lastSelection);
            if (sel != lastSelection) previewAt = frameAt + 150;
            lastSelection = sel;
        }
        const bool animating = selectionMotion.active(frameAt);
        // Do not decode posters on navigation frames or while scrolling on a held button.
        const bool previewPending = changesPreview && count && previewSelection != sel;
        if (previewPending && !heldDirection && !dirty && !animating && !wasAnimating &&
            static_cast<Sint32>(frameAt - previewAt) >= 0) {
            previewSelection = sel;
            menuBaseDirty = dirty = true;
        }
        if (dirty || animating || wasAnimating) {
            SDL_Texture* menuBaseTexture = base.get();
            if (menuBaseTexture && (menuBaseDirty || baseFirst != first)) {
                if (SDL_SetRenderTarget(ren, menuBaseTexture) == 0) {
                    renderMenuBase(first, last);
                    if (SDL_SetRenderTarget(ren, nullptr) < 0) {
                        SDL_LogError(SDL_LOG_CATEGORY_RENDER, "cannot restore menu render target: %s", SDL_GetError());
                        return -1;
                    }
                } else {
                    base.reset();
                    menuBaseTexture = nullptr;
                }
            }
            if (menuBaseTexture) SDL_RenderCopy(ren, menuBaseTexture, nullptr, nullptr);
            else renderMenuBase(first, last);
            const bool rebuiltBase = menuBaseDirty || baseFirst != first || !menuBaseTexture;
            baseFirst = first;
            menuBaseDirty = false;
            drawMenuSelectionOverlay(first, visibleList, frameAt);
            SDL_RenderPresent(ren);
            if (firstMenuFramePending) {
                firstMenuFramePending = false;
                gflvnlog::Line("INFO") << "menu-first-frame page=" << page
                                     << " ms=" << gflvnlog::milliseconds() - menuAt
                                     << " cached=" << bool(menuBaseTexture)
                                     << " title_art=" << bool(titleImage) << " title=" << title;
            }
            if (rebuiltBase) trimImages();
            dirty = false;
            if (SDL_getenv("GFLVN_SHOT_MENU")) {
                captureShot();
                return -1;
            }
        }
        wasAnimating = animating;
        SDL_Event e;
        const Uint32 beforeWait = SDL_GetTicks();
        const int idleWait = animating ? 16 : (previewPending && !heldDirection
            ? std::clamp(static_cast<Sint32>(previewAt - beforeWait), 1, 50) : 50);
        const int timeout = dirty ? 0 : heldDirection
            ? std::min(idleWait, std::max(0, (int32_t)(nextRepeatAt - beforeWait))) : idleWait;
        if (SDL_WaitEventTimeout(&e, timeout)) do {
            if (e.type == SDL_QUIT) {
                if (searchFocused) closeSearch(true);
                return -1;
            }
            if (searchFocused) {
                if (e.type == SDL_TEXTINPUT) {
                    query += e.text.text;
                    refilter();
                } else if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_BACKSPACE && !query.empty()) {
                    auto pos = query.size() - 1;
                    while (pos && (query[pos] & 0xc0) == 0x80) --pos;
                    query.erase(pos);
                    refilter();
                } else if ((e.type == SDL_KEYDOWN && (e.key.keysym.sym == SDLK_ESCAPE ||
                            e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_DOWN)) ||
                           (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_B)) {
                    closeSearch(true);
                }
                continue;
            }
            if ((e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_f) ||
                (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_Y)) {
                query.clear();
                refilter();
                focusSearch();
                continue;
            }
            if (!query.empty() && ((e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_ESCAPE) ||
                (e.type == SDL_CONTROLLERBUTTONDOWN && e.cbutton.button == SDL_CONTROLLER_BUTTON_B))) {
                query.clear();
                refilter();
                continue;
            }
            if (e.type == SDL_RENDER_TARGETS_RESET) menuBaseDirty = dirty = true;
            if (e.type == SDL_KEYDOWN && !e.key.repeat) {
                if (e.key.keysym.sym == SDLK_UP) beginRepeat(-1);
                else if (e.key.keysym.sym == SDLK_DOWN) beginRepeat(1);
                else if (e.key.keysym.sym == SDLK_s) markRead();
                else if ((e.key.keysym.sym == SDLK_RETURN || e.key.keysym.sym == SDLK_x) && count > 0) {
                    return confirm(sel);
                } else if (e.key.keysym.sym == SDLK_ESCAPE && allowBack) {
                    return back();
                }
            }
            if (e.type == SDL_KEYUP &&
                ((heldDirection < 0 && e.key.keysym.sym == SDLK_UP) ||
                 (heldDirection > 0 && e.key.keysym.sym == SDLK_DOWN))) heldDirection = 0;
#ifdef GFLVN_VITA
            if (e.type == SDL_CONTROLLERBUTTONDOWN) {
                if (e.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_UP) beginRepeat(-1);
                else if (e.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_DOWN) beginRepeat(1);
                else if (e.cbutton.button == SDL_CONTROLLER_BUTTON_X) markRead();
                else if (e.cbutton.button == SDL_CONTROLLER_BUTTON_A && count > 0) {
                    return confirm(sel);
                } else if (e.cbutton.button == SDL_CONTROLLER_BUTTON_B && allowBack) {
                    return back();
                }
            }
            if (e.type == SDL_CONTROLLERBUTTONUP &&
                ((heldDirection < 0 && e.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_UP) ||
                 (heldDirection > 0 && e.cbutton.button == SDL_CONTROLLER_BUTTON_DPAD_DOWN)))
                heldDirection = 0;
#endif
            if ((e.type == SDL_MOUSEBUTTONDOWN && e.button.button == SDL_BUTTON_LEFT) ||
                isFrontFingerDown(e)) {
                const int pointerX = e.type == SDL_MOUSEBUTTONDOWN
                    ? e.button.x : (int)(e.tfinger.x * SCREEN_W);
                const int pointerY = e.type == SDL_MOUSEBUTTONDOWN
                    ? e.button.y : (int)(e.tfinger.y * SCREEN_H);
                const SDL_Point pointer{pointerX, pointerY};
                if (SDL_PointInRect(&pointer, &searchBox)) {
                    query.clear();
                    refilter();
                    focusSearch();
                    continue;
                }
                if (SDL_PointInRect(&pointer, &visibleList))
                    return confirm(first + (pointerY - y0) / rowH);
            }
        } while (!dirty && SDL_PollEvent(&e));
#ifdef GFLVN_VITA
        if (searchFocused && !SDL_IsScreenKeyboardShown(win)) closeSearch(false);
#endif
        Uint32 now = SDL_GetTicks();
        if (heldDirection != 0 && (int32_t)(nextRepeatAt - now) <= 0) {
            moveSelection(heldDirection);
            nextRepeatAt = now + 65;
        }

    }
}

// '2first' -> (2, 0)  '2end' -> (2, 2)  '1' -> (1, 1): reading order first < plain < end
static std::pair<int, int> partKey(const std::string& part) {
    int n = 0; size_t i = 0;
    while (i < part.size() && isdigit((unsigned char)part[i])) n = n * 10 + (part[i++] - '0');
    std::string tail = part.substr(i);
    int r = tail.empty() ? 1 : (tail.find("first") != std::string::npos ? 0 : 2);
    return { n, r };
}

// '1-2-2first' -> {chapter "1-2", part "2first"}; 'scene' -> {"0", "scene"}
static std::pair<std::string, std::string> splitSceneId(const std::string& id) {
    size_t p1 = id.find('-');
    if (p1 == std::string::npos) return { "0", id };
    size_t p2 = id.find('-', p1 + 1);
    if (p2 == std::string::npos) return { id, "1" };  // 'X-Y' file: whole thing is the chapter
    return { id.substr(0, p2), id.substr(p2 + 1) };
}

// numeric dash-separated key so "1-10" sorts after "1-9"
static std::vector<int> numPath(const std::string& id) {
    std::vector<int> v;
    int n = 0; bool in = false;
    for (char c : id) {
        if (isdigit((unsigned char)c)) { n = n * 10 + (c - '0'); in = true; }
        else if (in) { v.push_back(n); n = 0; in = false; }
    }
    if (in) v.push_back(n);
    return v;
}

static void appendSceneIds(const json& node, std::vector<std::string>& out) {
    if (node.is_object()) {
        if (node.contains("id") && node["id"].is_string()) out.push_back(node["id"].get<std::string>());
        for (const char* key : {"files", "stories", "chapters"}) {
            if (node.contains(key)) appendSceneIds(node[key], out);
        }
    } else if (node.is_array()) {
        for (const auto& child : node) appendSceneIds(child, out);
    }
}

static std::vector<std::string> sceneIds(const json& node) {
    std::vector<std::string> out;
    appendSceneIds(node, out);
    return out;
}

static void showDataPackWarning() {
#ifdef GFLVN_VITA
    SDL_setenv("VITA_DISABLE_TOUCH_BACK", "1", 1);
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
    const char* art = "app0:/ui/data-pack-required.png";
#else
    const char* art = "runtime/ui/data-pack-required.png";
#endif
    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER) != 0) {
        gflvnlog::Line("WARN") << "cannot initialize data warning: " << SDL_GetError() << "\n";
        return;
    }
    {
        std::unique_ptr<SDL_Window, decltype(&SDL_DestroyWindow)> window(
            SDL_CreateWindow("Girls' Frontline", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                             SCREEN_W, SCREEN_H, 0), SDL_DestroyWindow);
        std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> renderer(
            window ? SDL_CreateRenderer(window.get(), -1, 0) : nullptr, SDL_DestroyRenderer);
        std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)> image(
            renderer ? IMG_LoadTexture(renderer.get(), art) : nullptr, SDL_DestroyTexture);
        if (image) {
            std::unique_ptr<SDL_GameController, decltype(&SDL_GameControllerClose)> pad(
                SDL_GameControllerOpen(0), SDL_GameControllerClose);
            const auto draw = [&] {
                SDL_RenderCopy(renderer.get(), image.get(), nullptr, nullptr);
                SDL_RenderPresent(renderer.get());
            };
            draw();
#ifndef GFLVN_VITA
            // Offscreen desktop smoke test of the actual warning renderer.
            if (const char* shot = SDL_getenv("GFLVN_SHOT_DATA_WARNING")) {
                auto* surface = SDL_CreateRGBSurfaceWithFormat(0, SCREEN_W, SCREEN_H, 32, SDL_PIXELFORMAT_RGBA32);
                if (surface) {
                    if (SDL_RenderReadPixels(renderer.get(), nullptr, SDL_PIXELFORMAT_RGBA32,
                                             surface->pixels, surface->pitch) == 0) IMG_SavePNG(surface, shot);
                    SDL_FreeSurface(surface);
                }
            } else
#endif
            {
                SDL_Event event;
                while (SDL_WaitEvent(&event)) {
                    if (event.type == SDL_QUIT ||
                        (event.type == SDL_CONTROLLERBUTTONDOWN && event.cbutton.button == SDL_CONTROLLER_BUTTON_B) ||
                        (event.type == SDL_KEYDOWN && event.key.keysym.sym == SDLK_ESCAPE)) break;
                    if (event.type == SDL_WINDOWEVENT && event.window.event == SDL_WINDOWEVENT_EXPOSED) draw();
                }
            }
        } else {
            gflvnlog::Line("WARN") << "cannot display data warning: " << SDL_GetError() << "\n";
        }
    }
    SDL_Quit();
}

int main(int argc, char** argv) {
    gflvnlog::Session logs;
    try {
    logVitaMemory();
#ifdef GFLVN_VITA
    if (std::ifstream(std::string(vitaData) + "/performance-mode")) configureVitaClocks();
    // Vita launches without argv; data lives in the vpk
    (void)argc;
    (void)argv;
#ifdef GFLVN_VITA_TEST_APP
    std::string root = vitaData;
#else
    std::string root = "app0:";
#endif
#else
    std::string root = argc > 1 ? argv[1] : "assets";
#endif
    StartupData startupData;
#if defined(GFLVN_VITA_TEST_APP)
    const bool checkData = true;
#elif !defined(GFLVN_VITA)
    const bool checkData = SDL_getenv("GFLVN_CHECK_DATA") != nullptr;
#else
    const bool checkData = false;
#endif
    if (checkData) {
        const auto checkAt = gflvnlog::milliseconds();
        gflvnlog::Line("INFO") << "data-check begin root=" << root;
        const auto issue = validateDataPack(root, startupData);
        gflvnlog::Line("INFO") << "data-check ms=" << gflvnlog::milliseconds() - checkAt
                             << " valid=" << issue.empty();
        if (!issue.empty()) {
            gflvnlog::Line("WARN") << "Data pack rejected (" << root << "): " << issue << "\n";
            showDataPackWarning();
            return 1;
        }
    }
    Player p(root, std::move(startupData.manifest));

    // discover scenes: scenes/*.ir.json grouped into chapters, gfStory-en style:
    //   Chapter X-Y -> Part N (first/second). Fallback: single scene.ir.json.
    struct Chap { std::string label; std::vector<std::string> files; std::vector<std::string> labels; };
    std::vector<Chap> chapters;
    std::vector<std::string> availableFiles;
#ifndef GFLVN_VITA
    std::error_code ec;
    for (auto& f : fs::directory_iterator(root + "/scenes", ec)) {
        if (ec || f.path().extension() != ".json") continue;
        std::string fn = f.path().filename().string();
        if (fn.find(".ir.") == std::string::npos) continue;
        availableFiles.push_back(fn);
    }
#endif
    if (availableFiles.empty()) availableFiles = p.sceneFileNames();
    for (const auto& fn : availableFiles) {
        std::string id = fn.substr(0, fn.size() - std::string(".ir.json").size()); // e.g. 1-2-2first
        auto [chId, part] = splitSceneId(id);
        auto [pn, pr] = partKey(part);
        std::string plabel = "Part " + std::to_string(pn);
        if (pr == 0) plabel += " (first)";
        if (pr == 2) plabel += " (second)";
        auto it = std::find_if(chapters.begin(), chapters.end(),
                               [&](const Chap& c) { return c.label == chId; });
        if (it == chapters.end()) {
            chapters.push_back({ chId, {}, {} });
            it = chapters.end() - 1;
        }
        it->files.push_back(fn);
        it->labels.push_back(plabel);
    }
    sort(chapters.begin(), chapters.end(), [](const Chap& a, const Chap& b) {
        return numPath(a.label) < numPath(b.label);
    });
    for (auto& c : chapters) {   // order parts within a chapter
        std::vector<size_t> idx(c.files.size());
        for (size_t i = 0; i < idx.size(); i++) idx[i] = i;
        sort(idx.begin(), idx.end(), [&](size_t a, size_t b) {
            return partKey(splitSceneId(c.files[a]).second) < partKey(splitSceneId(c.files[b]).second);
        });
        std::vector<std::string> files, labels;
        for (size_t i : idx) { files.push_back(c.files[i]); labels.push_back(c.labels[i]); }
        c.files = files; c.labels = labels;
    }

    if (chapters.empty()) {
        if (!fs::exists(root + "/scene.ir.json")) { gflvnlog::Line("WARN") << "no scenes found\n"; return 1; }
        chapters.push_back({ "scene", { "scene.ir.json" }, { "scene" } });
    }

    p.setup(std::move(startupData.index));
    if (p.isAuto()) {  // smoke test: play every scene once, no menu
        const char* requested = SDL_getenv("GFLVN_SCENE");
        for (const auto& c : chapters)
            for (const auto& fn : c.files) {
                if (requested) {
                    std::string wanted = requested;
                    if (fn != wanted && fn != wanted + ".ir.json") continue;
                }
                p.loadScene(root + "/scenes/" + fn);
                p.run();
            }
        return 0;
    }

    if (SDL_getenv("GFLVN_SHOT_SETTINGS")) {
        SDL_Event close{};
        close.type = SDL_QUIT;
        SDL_PushEvent(&close);
        p.showSettings();
        return 0;
    }
    if (!SDL_getenv("GFLVN_SHOT_MENU")) {
        const auto startupAt = gflvnlog::milliseconds();
        gflvnlog::write("INFO", "startup-begin");
        if (!p.playStartup()) {
            gflvnlog::Line("INFO") << "startup-end result=quit ms=" << gflvnlog::milliseconds() - startupAt;
            return 0;
        }
        gflvnlog::Line("INFO") << "startup-end result=ready ms=" << gflvnlog::milliseconds() - startupAt;
    }

    // Use gfStory-en's curated Category > Chapter > Story > Part tree when
    // available.  The filename-derived list below remains a development
    // fallback for single-scene imports.
    json chapterTree = std::move(startupData.chapters);
    if (chapterTree.is_null()) {
        const std::string candidates[] = { root + "/chapters.json", "assets/chapters.json",
                                            "chapters.json", "app0:/chapters.json" };
        for (const auto& candidate : candidates) {
            std::ifstream file(candidate);
            if (file) { file >> chapterTree; break; }
        }
    }
    if (chapterTree.contains("categories") && !chapterTree["categories"].empty()) {
        const auto& categories = chapterTree["categories"];
        // Resolve IDs only through the current catalog. A removed scene or
        // a stale save must never turn into an arbitrary file path.
        std::map<std::string, std::string> catalog;
        for (const auto& category : categories)
            for (const auto& chapter : category["chapters"])
                for (const auto& story : chapter["stories"])
                    for (const auto& file : story["files"]) {
                        auto label = chapter.value("name", "") + " / " + story.value("name", "");
                        if (story["files"].size() > 1) label += " / " + file.value("label", "");
                        catalog.emplace(file.at("id").get<std::string>(), label);
                    }
        while (true) {
            std::vector<std::string> categoryLabels;
            std::vector<std::vector<std::string>> categoryScenes;
            const bool canResume = catalog.count(p.resumeId()) != 0;
            if (canResume) categoryLabels.push_back(std::string(p.tr("Continue", u8"继续")) + " / " + catalog.at(p.resumeId()));
            std::vector<std::string> favNames, favIds;
            for (const auto& [id, label] : catalog) if (p.favorite(id)) {
                favNames.push_back(label);
                favIds.push_back(id);
            }
            const int favRow = int(categoryLabels.size());
            categoryLabels.push_back(std::string(p.tr("Favorites", u8"收藏")) + "  (" + std::to_string(favIds.size()) + ")");
            const int settingsRow = int(categoryLabels.size());
            categoryLabels.push_back(p.tr("Settings", u8"设置"));
            const int offset = int(categoryLabels.size());
            categoryScenes.resize(offset);
            for (const auto& category : categories)
                categoryLabels.push_back(">  " + category.value("name", ""));
            for (const auto& category : categories) categoryScenes.push_back(sceneIds(category));
            int categoryIndex = p.pickScene(categoryLabels, p.tr("Story Selection", u8"剧情选择"), categoryScenes,
                                             {}, {}, "", "", false);
            if (categoryIndex < 0) break;
            if (canResume && categoryIndex == 0) {
                p.loadScene(root + "/scenes/" + p.resumeId() + ".ir.json", true);
                if (p.run() == -1) return 0;
                continue;
            }
            if (categoryIndex == settingsRow) {
                if (!p.showSettings()) return 0;
                continue;
            }
            if (categoryIndex == favRow) {
                const int favoriteIndex = p.pickScene(favNames, favIds.empty()
                    ? p.tr("Press R in a story to add it", u8"剧情中按 R 收藏") : p.tr("Favorites", u8"收藏"));
                if (favoriteIndex >= 0) {
                    const auto& id = favIds[favoriteIndex];
                    p.loadScene(root + "/scenes/" + id + ".ir.json", id == p.resumeId());
                    if (p.run() == -1) return 0;
                }
                continue;
            }
            const auto& category = categories[categoryIndex - offset];
            while (true) {
                std::vector<std::string> chapterLabels;
                std::vector<std::vector<std::string>> chapterScenes;
                std::vector<std::string> chapterLogos, chapterWallpapers;
                for (const auto& chapter : category["chapters"]) {
                    chapterLabels.push_back(">  " + chapter.value("name", ""));
                    chapterScenes.push_back(sceneIds(chapter));
                    chapterLogos.push_back(chapter.value("logo", ""));
                    chapterWallpapers.push_back(chapter.value("wallpaper", ""));
                }
                int chapterIndex = p.pickScene(chapterLabels, category.value("name", "Story Selection"),
                                               chapterScenes, chapterLogos, chapterWallpapers);
                if (chapterIndex < 0) break;
                const auto& chapter = category["chapters"][chapterIndex];
                while (true) {
                    std::vector<std::string> storyLabels;
                    std::vector<std::vector<std::string>> storyScenes;
                    for (const auto& story : chapter["stories"]) {
                        std::string label = story.value("name", "");
                        if (story["files"].size() > 1) label = ">  " + label;
                        storyLabels.push_back(label);
                        storyScenes.push_back(sceneIds(story));
                    }
                    const std::string chapterLogo = chapter.value("logo", "");
                    const std::string chapterWallpaper = chapter.value("wallpaper", "");
                    int storyIndex = p.pickScene(storyLabels, chapter.value("name", "Chapter"), storyScenes,
                                                 {}, {}, chapterLogo, chapterWallpaper);
                    if (storyIndex < 0) break;
                    const auto& story = chapter["stories"][storyIndex];
                    int partIndex = 0;
                    if (story["files"].size() > 1) {
                        std::vector<std::string> partLabels;
                        std::vector<std::vector<std::string>> partScenes;
                        for (const auto& file : story["files"]) {
                            partLabels.push_back(file.value("label", "Part"));
                            partScenes.push_back(sceneIds(file));
                        }
                        partIndex = p.pickScene(partLabels, story.value("name", "Story"), partScenes,
                                                {}, {}, chapterLogo, chapterWallpaper);
                        if (partIndex < 0) continue;
                    }
                    const auto& file = story["files"][partIndex];
                    std::string id = file.value("id", "");
                    p.loadScene(root + "/scenes/" + id + ".ir.json");
                    if (p.run() == -1) return 0;
                }
            }
        }
        return 0;
    }
    while (true) {
        std::vector<std::string> chLabels;
        for (const auto& c : chapters) chLabels.push_back("Chapter " + c.label);
        int ch = chLabels.size() > 1 ? p.pickScene(chLabels, "Main Story") : 0;
        if (ch < 0) break;
        int st = chapters[ch].files.size() > 1
            ? p.pickScene(chapters[ch].labels, "Main Story \u00b7 Chapter " + chapters[ch].label) : 0;
        if (st < 0) continue;
        p.loadScene(root + "/scenes/" + chapters[ch].files[st]);
        if (p.run() == -1) break;   // -2 = back to chapter menu, 0 = scene finished
    }
    return 0;
    } catch (const std::exception& error) {
        gflvnlog::Line("ERROR") << "FATAL unhandled runtime error: " << error.what();
        return 1;
    }
}
