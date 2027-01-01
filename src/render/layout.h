// Pure layout geometry (field units, SDL-free) for tank labels and the top HUD.
// Field units are scaled by Renderer::S, so the same layout holds for HD and Full HD.
#pragma once
#include "../core/game.h"
#include <string>
#include <vector>

namespace se {

struct Box {
    float x, y, w, h;
    bool overlaps(const Box& o) const { return x < o.x + o.w && o.x < x + w && y < o.y + o.h && o.y < y + h; }
};

constexpr float kLabelH = 11.0f;    // name plate (10) plus the HP bar under it
constexpr float kMarkerH = 12.0f;   // aim arrow/ring above the current tank's label
constexpr float kLabelGap = 2.0f;   // clear space between a sprite and its label

// Area the drawn tank can cover, independent of the aiming angle (shield and chute included).
Box tankBounds(const Tank& t);

const char* stateKey(State s);   // translation key of the turn-state badge

// Fixed HUD areas below and including the top bar.
std::vector<Box> hudBoxes(const Game& g, float textScale = 1.0f);

struct TankLabel {
    int tank;
    std::string text;
    Box box;        // whole reserved block
    float plateY;   // top of the name plate inside the block
};
std::vector<TankLabel> layoutTankLabels(const Game& g, int hover, const std::vector<Box>& blocked, float textScale = 1.0f);

// Joins HUD fields into one row no wider than maxW: separators shrink first, then the
// longest field is shortened (only reachable with unusually long translations).
struct RowItem { float x; std::string text; };
std::vector<RowItem> layoutRow(std::vector<std::string> fields, float x, float maxW, float textScale = 1.0f);

} // namespace se
