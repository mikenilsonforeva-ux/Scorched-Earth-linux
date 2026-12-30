// FreeType glyph rasterizer for the two UI weights (JetBrains Mono, monospaced, advance = 0.6 em).
#pragma once
#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace se {

class Typeface {
public:
    enum Weight { Light = 0, Regular = 1 };
    struct Glyph { int left = 0, top = 0, w = 0, h = 0; std::vector<uint8_t> a; };   // 8-bit coverage

    Typeface() = default;
    Typeface(const Typeface&) = delete;
    ~Typeface();
    bool load(const std::string& dir);
    bool has(uint32_t cp) const;
    // Rasterized once per (weight, pixel size, code point) and cached; never rescaled afterwards.
    const Glyph& glyph(Weight w, int emPx, uint32_t cp);

private:
    void* lib = nullptr;
    void* face[2] = {nullptr, nullptr};
    std::map<uint64_t, Glyph> cache;
};

} // namespace se
