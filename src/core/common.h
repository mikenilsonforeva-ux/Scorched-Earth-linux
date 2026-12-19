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

// Original Scorched Earth 1.5 random generator (confirmed in the DOS binary):
// R250 lagged-Fibonacci XOR generator seeded from Borland Turbo-C rand()
// (16-bit LCG, multiplier 0x015A4E35).  See docs/reverse-engineering and
// agent/results/INFRASTRUCTURE.md in the original-analysis project.
struct Rng {
    static constexpr int N = 250;
    static constexpr int LAG = 103;
    uint64_t s;                 // original seed (kept for save/load)
    uint16_t st[N] = {};
    int i = 0;

    explicit Rng(uint64_t seed = 0x9E3779B97F4A7C15ull) { reseed(seed); }

    void reseed(uint64_t seed) {
        s = seed ? seed : 1;
        uint32_t lc = uint32_t(s);
        auto brand = [&]() -> uint16_t {
            lc = lc * 0x015A4E35u + 1u;             // Borland LCG step
            return uint16_t((lc >> 16) & 0x7fffu);
        };
        for (int k = 0; k < N; k++) st[k] = brand();
        for (int k = 0; k < N; k++) if (brand() > 0x4000) st[k] |= 0x8000;
        uint16_t mask = 0xFFFF, bit = 0x8000;        // R250 tap priming
        for (int k = 0; k < 16; k++) {
            int idx = k * 11 + 3;
            st[idx] = uint16_t((st[idx] & mask) | bit);
            mask >>= 1; bit >>= 1;
        }
        i = 0;
    }

    uint16_t step() {
        int j = (i + LAG) % N;
        uint16_t v = uint16_t(st[i] ^ st[j]);
        st[i] = v;
        i = (i + 1) % N;
        return v;
    }
    uint32_t next() { return step(); }
    int range(int a, int b) { int n = b - a + 1; return n <= 0 ? a : a + int(step() % uint32_t(n)); }
    float uni() { return step() / 65536.0f; }        // [0,1)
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
