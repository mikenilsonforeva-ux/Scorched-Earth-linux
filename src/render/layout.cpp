#include "layout.h"
#include "font.h"
#include "../core/i18n.h"
#include <algorithm>
#include <cmath>

namespace se {

const char* stateKey(State s) {
    switch (s) {
    case State::Aiming: return "state.aiming";
    case State::Projectiles: return "state.projectiles";
    case State::Settling: return "state.settling";
    case State::TurnDelay: return "state.turndelay";
    case State::RoundOver: return "state.roundover";
    case State::GameOver: return "state.gameover";
    default: return "state.idle";
    }
}

Box tankBounds(const Tank& t) {
    // Half width / top cover the full barrel sweep and the shield ring at the 0.4 sprite scale.
    const float s = t.scale;
    Box b{t.x - 6.5f * s, t.y - 8.5f * s, 13.0f * s, 9.0f * s};
    if (t.shieldEnergy > 0) b.h = 12.5f * s;                        // bubble reaches below the tracks
    if (t.chuteOpen) { b.h += t.y - 13.0f * s < b.y ? b.y - (t.y - 13.0f * s) : 0; b.y = t.y - 13.0f * s; }
    return b;
}

std::vector<Box> hudBoxes(const Game& g, float textScale) {
    float st = std::ceil(textWidth5x7(tr(stateKey(g.state)), 1) * textScale);
    return {
        {0, 0, float(FIELD_W), HUD_H + 2.0f},                   // top bar
        {4, HUD_H + 2.0f, 96, 11},                              // gravity badge
        {104, HUD_H + 2.0f, 110, 11},                           // round badge
        {FIELD_W / 2.0f - st / 2 - 6, HUD_H + 2.0f, st + 12, 11},  // turn state badge
        {FIELD_W - 110.0f, HUD_H + 2.0f, 110, 24},              // wind text, arrow and streaks
    };
}

std::vector<TankLabel> layoutTankLabels(const Game& g, int hover, const std::vector<Box>& blocked, float textScale) {
    std::vector<Box> taken = blocked;
    for (const Tank& t : g.tanks) if (t.alive) taken.push_back(tankBounds(t));

    // Current and hovered tanks choose first, so they stay closest to their tank.
    std::vector<int> order;
    auto add = [&](int i) {
        if (i < 0 || i >= int(g.tanks.size()) || !g.tanks[i].alive) return;
        if (std::find(order.begin(), order.end(), i) == order.end()) order.push_back(i);
    };
    add(g.current); add(hover);
    if (g.tanks.size() <= 6) for (int i = 0; i < int(g.tanks.size()); i++) add(i);

    std::vector<TankLabel> out;
    for (int i : order) {
        const Tank& t = g.tanks[i];
        std::string label = g.players[i].name + " " + std::to_string(std::max(0, int(std::lround(t.hp))));
        if (t.shieldEnergy > 0) label += " [" + std::to_string(int(100 * t.shieldEnergy / std::max(1, shieldStrength(t.shieldType)))) + "%]";
        const float extra = i == g.current ? kMarkerH : 0.0f;
        const float w = std::ceil(textWidth5x7(label, 1) * textScale) + 6.0f * textScale, h = kLabelH * textScale + extra;
        const Box own = tankBounds(t);
        const float prefX = t.x - w / 2, prefY = own.y - kLabelGap - h;
        auto clampX = [&](float x) { return std::clamp(x, 1.0f, std::max(1.0f, FIELD_W - w - 1)); };

        // Candidate positions: preferred, beside the tank, and flush against each obstacle.
        std::vector<float> xs{clampX(prefX), clampX(own.x - w - kLabelGap), clampX(own.x + own.w + kLabelGap)};
        std::vector<float> ys{prefY, own.y + own.h + kLabelGap};
        for (const Box& o : taken) { ys.push_back(o.y - h - 1); ys.push_back(o.y + o.h + 1); }

        Box best{clampX(prefX), std::max(HUD_H + 3.0f, prefY), w, h};
        float bestCost = 1e30f;
        for (float x : xs) for (float y : ys) {
            Box b{x, y, w, h};
            if (y < 0 || y + h > FIELD_H) continue;
            if (std::any_of(taken.begin(), taken.end(), [&](const Box& o) { return b.overlaps(o); })) continue;
            float cost = std::fabs(y - prefY) + 1.5f * std::fabs(x - clampX(prefX)) + (y > prefY ? 10.0f : 0.0f);
            if (cost < bestCost) { bestCost = cost; best = b; }
        }
        taken.push_back(best);
        out.push_back({i, label, best, best.y + extra});
    }
    return out;
}

std::vector<RowItem> layoutRow(std::vector<std::string> fields, float x, float maxW, float textScale) {
    auto width = [&](const std::string& f) { return std::ceil(textWidth5x7(f, 1) * textScale); };
    if (fields.empty()) return {};
    const float n = float(fields.size() - 1);
    auto textSum = [&] { float s = 0; for (auto& f : fields) s += width(f); return s; };
    auto chop = [](std::string& s) { while (!s.empty()) { unsigned char c = s.back(); s.pop_back(); if ((c & 0xC0) != 0x80) break; } };
    while (textSum() + n * 4 > maxW) {
        auto it = std::max_element(fields.begin(), fields.end(), [&](auto& a, auto& b) { return width(a) < width(b); });
        if (width(*it) <= 12) break;
        if (it->back() == '.') it->pop_back();
        chop(*it); *it += '.';
    }
    const float gap = n > 0 ? std::clamp((maxW - textSum()) / n, 4.0f, 12.0f) : 0.0f;
    std::vector<RowItem> out;
    for (auto& f : fields) { out.push_back({x, f}); x += width(f) + gap; }
    return out;
}

} // namespace se
