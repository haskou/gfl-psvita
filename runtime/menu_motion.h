#pragma once
#include <algorithm>
#include <cstdint>

// Screen-space tween: no textures, no input delay, and no work once settled.
class MenuSelectionMotion {
    static constexpr uint32_t duration = 90;
    bool valid = false, changed = false;
    float from = 0;
    int target = 0;
    uint32_t start = 0;
public:
    void reset() { valid = false; }
    bool active(uint32_t now) const { return valid && changed && now - start < duration; }
    float progress(uint32_t now) const {
        if (!active(now)) return 1;
        const float left = 1 - float(now - start) / duration;
        return 1 - left * left;
    }
    float position(uint32_t now) const { return from + (target - from) * progress(now); }
    void retarget(int y, uint32_t now, bool newSelection = false) {
        if (valid && target == y && !newSelection) return;
        changed = valid;
        from = valid ? position(now) : float(y);
        target = y;
        start = now;
        valid = true;
    }
};
