#pragma once
#include "common.h"
#include "config.h"

namespace se {

// Decoded scanned mountain range (.MTN from the original game).
struct MtnImage {
    int w = 0, h = 0;
    uint32_t pal[16] = {};
    std::vector<std::vector<uint8_t>> cols;  // bottom-aligned, top-down pixel indices
    bool load(const std::string& path);
};

class Terrain {
public:
    Terrain() : cell(size_t(FIELD_W) * FIELD_H, 0), dirty(FIELD_W, 1) {}
    std::vector<uint32_t> cell;   // ARGB, 0 = air
    std::vector<uint8_t> dirty;   // columns that may contain unsupported dirt
    uint32_t theme[3] = {};       // grass/top, mid, deep colours of the generated land
    std::string name;             // "random" or the .MTN file used

    bool solid(int x, int y) const {
        if (y >= FIELD_H) return true;
        if (x < 0 || x >= FIELD_W || y < 0) return false;
        return cell[size_t(y) * FIELD_W + x] != 0;
    }
    uint32_t at(int x, int y) const { return (x < 0 || x >= FIELD_W || y < 0 || y >= FIELD_H) ? 0 : cell[size_t(y) * FIELD_W + x]; }
    int surfaceY(int x) const;                 // first solid row (FIELD_H when empty column)
    void generate(Rng& rng, const Settings& s, const std::string& assetDir);
    void generateRandom(Rng& rng, const Settings& s);
    bool generateFromMtn(Rng& rng, const std::string& file);
    void flatten(int x0, int x1, int y);       // make a level pad ending at y
    int carveCircle(int cx, int cy, float r);  // returns removed cell count
    int addCircle(int cx, int cy, float r, uint32_t color);
    int carveWedge(int cx, int cy, float r, float angDeg, float halfDeg);
    int addWedge(int cx, int cy, float r, float angDeg, float halfDeg, uint32_t color);
    bool settleStep();                         // dirt falls one pixel; false when stable
    void settleAll() { while (settleStep()) {} }
    uint32_t dirtColor(Rng& rng, int y) const;
    void touch(int x0, int x1) { for (int x = std::max(0, x0); x <= std::min(FIELD_W - 1, x1); x++) dirty[x] = 1; }
private:
    void paintColumn(int x, int top, Rng& rng);
};

} // namespace se
