#pragma once

#include <algorithm>
#include <nlohmann/json.hpp>

namespace gflvn {
struct ReaderSettings {
    int fontSize = 20;
    int speed = 1;
    int autoSpeed = 1;
    int music = 50;
    int effects = 50;
    bool contrast = false;
    bool reduced = false;

    int interval() const {
        constexpr int ms[] = {75, 42, 20, 0};
        return ms[speed];
    }
    void load(const nlohmann::json& data) {
        auto number = [&](const char* key, int fallback, int low, int high) {
            const auto it = data.find(key);
            if (it == data.end() || !it->is_number_integer()) return fallback;
            return std::clamp(it->get<int>(), low, high);
        };
        fontSize = number("fontSize", 20, 16, 28);
        speed = number("speed", 1, 0, 3);
        autoSpeed = number("autoSpeed", 1, 1, 10);
        music = number("music", 50, 0, 100);
        effects = number("effects", 50, 0, 100);
        contrast = data.contains("contrast") && data["contrast"] == true;
        reduced = data.contains("reduced") && data["reduced"] == true;
    }
    nlohmann::json serialize() const {
        return {{"fontSize",fontSize}, {"speed",speed}, {"autoSpeed",autoSpeed},
                {"music",music}, {"effects",effects}, {"contrast",contrast}, {"reduced",reduced}};
    }
};
}
