#pragma once

#include <nlohmann/json.hpp>
#include <array>
#include <cstdint>
#include <fstream>
#include <set>
#include <string>

struct StartupData {
    nlohmann::json manifest, chapters, index;
};

// Version 1 has no content checksum. Check metadata and byte ranges without
// streaming data.gfpak or attempting to parse every packed scene at startup.
inline std::string validateDataPack(const std::string& root, StartupData& data) {
    using Json = nlohmann::json;
    constexpr std::streamoff metadataLimit = 8 * 1024 * 1024;
    const std::array<const char*, 3> names{"manifest.json", "chapters.json", "pack_index.json"};
    Json* docs[] = {&data.manifest, &data.chapters, &data.index};
    for (size_t i = 0; i < names.size(); ++i) {
        std::ifstream input(root + "/" + names[i], std::ios::binary | std::ios::ate);
        if (!input) return std::string("Missing or unreadable ") + names[i];
        const auto size = input.tellg();
        if (size <= 0 || size > metadataLimit) return std::string("Invalid size: ") + names[i];
        std::string payload(static_cast<size_t>(size), '\0');
        if (!input.seekg(0) || !input.read(payload.data(), size))
            return std::string("Could not read ") + names[i];
        *docs[i] = Json::parse(payload, nullptr, false);
        if (!docs[i]->is_object()) return std::string("Invalid JSON: ") + names[i];
    }
    std::ifstream pack(root + "/data.gfpak", std::ios::binary | std::ios::ate);
    if (!pack) return "Missing or unreadable data.gfpak";
    const auto size = pack.tellg();
    if (size <= 0 || size >= 2'000'000'000) return "Invalid data.gfpak size";
    const uint64_t bytes = static_cast<uint64_t>(size);
    const auto has = [](const Json& j, const char* key, Json::value_t type) {
        const auto it = j.find(key);
        return it != j.end() && it->type() == type;
    };
    const auto stringIfPresent = [&](const Json& j, const char* key) {
        return !j.contains(key) || has(j, key, Json::value_t::string);
    };
    using Type = Json::value_t;
    const auto& index = data.index;
    if (!has(index, "version", Type::number_unsigned) || index["version"] != 1 ||
        !has(index, "size", Type::number_unsigned) || index["size"].get<uint64_t>() != bytes ||
        !has(index, "files", Type::object) || index["files"].empty())
        return "Invalid index version, size, or file table";
    const auto& files = index["files"];
    for (auto it = files.begin(); it != files.end(); ++it) {
        const auto& range = it.value();
        if (it.key().empty() || !range.is_array() || range.size() != 2 ||
            !range[0].is_number_unsigned() || !range[1].is_number_unsigned())
            return "Invalid entry in pack_index.json";
        const auto start = range[0].get<uint64_t>();
        const auto length = range[1].get<uint64_t>();
        if (start >= bytes || length == 0 || length > bytes - start)
            return "Pack index entry is outside data.gfpak";
    }

    const auto& manifest = data.manifest;
    if (!has(manifest, "scenes", Type::array) || manifest["scenes"].empty() ||
        !has(manifest, "img", Type::object) || !has(manifest, "aud", Type::object) ||
        !stringIfPresent(manifest, "language")) return "Invalid manifest structure";
    std::set<std::string> scenes;
    for (const auto& scene : manifest["scenes"]) {
        if (!scene.is_string()) return "Invalid manifest scene ID";
        const auto& id = scene.get_ref<const std::string&>();
        if (id.empty() || !files.contains("scenes/" + id + ".ir.json") || !scenes.insert(id).second)
            return "Missing or duplicate scene in manifest";
    }
    for (const char* group : {"img", "aud"}) {
        for (const auto& media : manifest[group]) {
            if (!media.is_string()) return "Invalid media path in manifest";
            auto key = media.get<std::string>();
            if (key.rfind("assets/", 0) == 0) key.erase(0, 7);
            if (!files.contains(key)) return "Manifest media is missing from the index";
        }
    }

    const auto& tree = data.chapters;
    if (!has(tree, "categories", Type::array) || tree["categories"].empty())
        return "Invalid chapter categories";
    bool hasStory = false;
    for (const auto& category : tree["categories"]) {
        if (!category.is_object() || !stringIfPresent(category, "name") ||
            !has(category, "chapters", Type::array)) return "Invalid chapter list";
        for (const auto& chapter : category["chapters"]) {
            if (!chapter.is_object() || !stringIfPresent(chapter, "name") ||
                !stringIfPresent(chapter, "logo") || !stringIfPresent(chapter, "wallpaper") ||
                !has(chapter, "stories", Type::array)) return "Invalid story list";
            for (const auto& story : chapter["stories"]) {
                if (!story.is_object() || !stringIfPresent(story, "name") ||
                    !has(story, "files", Type::array) || story["files"].empty())
                    return "Invalid story parts";
                for (const auto& file : story["files"]) {
                    if (!has(file, "id", Type::string) || !stringIfPresent(file, "label") ||
                        scenes.count(file["id"].get_ref<const std::string&>()) == 0)
                        return "Chapter references a missing or invalid scene";
                    hasStory = true;
                }
            }
        }
    }
    return hasStory ? "" : "No playable stories in chapters.json";
}
