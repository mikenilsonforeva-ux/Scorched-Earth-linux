#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <string>
#include <vector>

namespace se {

constexpr int FIELD_W = 640;   // logical playfield width  (terrain cells)
constexpr int FIELD_H = 360;   // logical playfield height (terrain cells)
constexpr int HUD_H = 26;      // top control bar height
constexpr float PI = 3.14159265358979f;

struct Rng {
    uint64_t s;
    explicit Rng(uint64_t seed = 0x9E3779B97F4A7C15ull) : s(seed ? seed : 1) {}
    uint32_t next() { s ^= s << 13; s ^= s >> 7; s ^= s << 17; return uint32_t(s >> 16); }
    int range(int a, int b) { return a + int(next() % uint32_t(b - a + 1)); }
    float uni() { return (next() & 0xFFFFFF) / 16777216.0f; }
    float uni(float a, float b) { return a + (b - a) * uni(); }
    bool chance(float p) { return uni() < p; }
};

// ARGB8888 colour helpers (matches SDL_PIXELFORMAT_ARGB8888)
inline uint32_t rgb(int r, int g, int b) {
    return 0xFF000000u | (uint32_t(std::clamp(r, 0, 255)) << 16) |
           (uint32_t(std::clamp(g, 0, 255)) << 8) | uint32_t(std::clamp(b, 0, 255));
}
inline int cr(uint32_t c) { return (c >> 16) & 255; }
inline int cg(uint32_t c) { return (c >> 8) & 255; }
inline int cb(uint32_t c) { return c & 255; }
inline uint32_t mix(uint32_t a, uint32_t b, float t) {
    return rgb(int(cr(a) + (cr(b) - cr(a)) * t), int(cg(a) + (cg(b) - cg(a)) * t),
               int(cb(a) + (cb(b) - cb(a)) * t));
}
inline uint32_t shade(uint32_t c, float f) { return rgb(int(cr(c) * f), int(cg(c) * f), int(cb(c) * f)); }

struct Vec2 { float x = 0, y = 0; };

} // namespace se
