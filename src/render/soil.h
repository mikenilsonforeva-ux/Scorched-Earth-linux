// Procedural soil material in screen space: computed once per framebuffer size and detail level,
// then only looked up. Purely visual; terrain cells, collision and the game RNG are never used.
#pragma once
#include <cstdint>
#include <vector>

namespace se {

struct SoilTexel {
    int8_t light;    // brightness offset, 1/256
    int8_t warm;     // red/blue shift
    uint8_t stone;   // 0 = soil, else how much the pixel turns into mineral grey
};

class Soil {
public:
    // S = framebuffer pixels per field unit; rich adds grain, gravel and stone shadows.
    const SoilTexel* get(int W, int H, int S, bool rich);
    size_t bytes() const { return tex.size() * sizeof(SoilTexel); }

private:
    std::vector<SoilTexel> tex;
    int w = 0, h = 0, s = 0;
    bool r = false;
};

} // namespace se
