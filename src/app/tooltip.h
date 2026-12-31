// Delayed menu tooltips: hover timer, word wrap and placement (field units, SDL-free).
#pragma once
#include "../render/font.h"
#include "../render/layout.h"
#include <algorithm>
#include <string>
#include <vector>

namespace se {

struct Tooltip {
    static constexpr float kDelay = 0.8f;
    int key = -1;       // hovered menu item, -1 = none
    float t = 0;        // seconds it has stayed the same
    void aim(int k) { if (k != key) { key = k; t = 0; } }
    void tick(float dt) { if (key >= 0 && t < kDelay) t += dt; }
    bool visible() const { return key >= 0 && t >= kDelay; }
};

inline std::vector<std::string> wrapText(const std::string& s, int maxW) {
    std::vector<std::string> out;
    std::string line;
    for (size_t i = 0; i < s.size();) {
        size_t j = s.find(' ', i);
        if (j == std::string::npos) j = s.size();
        const std::string word = s.substr(i, j - i);
        if (!line.empty() && textWidth5x7(line + " " + word, 1) > maxW) { out.push_back(line); line.clear(); }
        line += line.empty() ? word : " " + word;
        i = j + 1;
    }
    if (!line.empty()) out.push_back(line);
    return out;
}

// Outside the menu panel if there is room (below, then above); otherwise next to the hovered
// row without covering it. Always fully on screen.
inline Box placeTooltip(const Box& panel, const Box& row, float w, float h, float minY) {
    const float x = std::clamp(row.x + row.w / 2 - w / 2, 4.0f, std::max(4.0f, FIELD_W - 4.0f - w));
    const float below = panel.y + panel.h + 8, above = panel.y - 3 - h;
    if (below + h <= FIELD_H - 2) return {x, below, w, h};
    if (above >= minY) return {x, above, w, h};
    const float under = row.y + row.h + 2;
    if (under + h <= FIELD_H - 2) return {x, under, w, h};
    return {x, std::max(2.0f, row.y - 2 - h), w, h};
}

} // namespace se
