#include "soil.h"
#include <algorithm>
#include <cmath>

namespace se {
namespace {

float hashf(int x, int y, uint32_t seed) {
    uint32_t n = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u + seed * 2246822519u;
    n = (n ^ (n >> 13)) * 1274126177u;
    return float((n ^ (n >> 16)) & 0xFFFFFF) / float(0xFFFFFF);
}

// Smooth value noise in [-1, 1].
float noise(float x, float y, uint32_t seed) {
    const int ix = int(std::floor(x)), iy = int(std::floor(y));
    float u = x - ix, v = y - iy;
    u = u * u * (3 - 2 * u); v = v * v * (3 - 2 * v);
    const float a = hashf(ix, iy, seed), b = hashf(ix + 1, iy, seed), c = hashf(ix, iy + 1, seed), d = hashf(ix + 1, iy + 1, seed);
    return ((a + (b - a) * u) * (1 - v) + (c + (d - c) * u) * v) * 2 - 1;
}

// Jittered pebbles, one per lattice cell, lit from the upper left, with an irregular outline.
// Each is stamped once over its own bounding box.
void pebbles(std::vector<float>& light, std::vector<float>& cover, int W, int H, int S, float cell, float chance,
             float rMin, float rMax, uint32_t seed, bool shadow) {
    const float aa = 1.0f / S;
    for (int j = -1; j * cell < H / S + cell; j++)
        for (int i = -1; i * cell < W / S + cell; i++) {
            if (hashf(i, j, seed) > chance) continue;
            const float cx = (i + hashf(i, j, seed + 1)) * cell, cy = (j + hashf(i, j, seed + 2)) * cell;
            const float size = hashf(i, j, seed + 3);
            const float rx = rMin + (rMax - rMin) * size * size, ry = rx * (0.5f + 0.25f * hashf(i, j, seed + 4));
            const float tone = hashf(i, j, seed + 6) * 0.22f - 0.15f;
            const int x0 = std::max(0, int((cx - rx * 1.6f) * S)), x1 = std::min(W, int((cx + rx * 1.6f) * S) + 2);
            const int y0 = std::max(0, int((cy - ry * 1.6f) * S)), y1 = std::min(H, int((cy + ry * 2.0f) * S) + 2);
            for (int py = y0; py < y1; py++)
                for (int px = x0; px < x1; px++) {
                    const float x = (px + 0.5f) / S, y = (py + 0.5f) / S;
                    const float dx = (x - cx) / rx, dy = (y - cy) / ry;
                    const float wob = 1.0f + 0.38f * noise(x * 1.3f, y * 1.3f, seed + 5);
                    const float c = std::clamp((1.0f - std::sqrt(dx * dx + dy * dy) / wob) * ry / aa + 0.5f, 0.0f, 1.0f);
                    const size_t at = size_t(py) * W + px;
                    if (c > 0) {
                        light[at] += (tone - 0.24f * (dx * 0.6f + dy) + 0.06f * noise(x * 2.3f, y * 2.3f, seed + 7) - light[at] * 0.6f) * c;
                        cover[at] = std::max(cover[at], c);
                    } else if (shadow) {
                        const float sx = (x - cx - rx * 0.3f) / rx, sy = (y - cy - ry * 0.55f) / ry, sd = sx * sx + sy * sy;
                        if (sd < 1.3f) light[at] -= 0.13f * std::min(1.0f, (1.3f - sd) * 1.6f);
                    }
                }
        }
}

} // namespace

const SoilTexel* Soil::get(int W, int H, int S, bool rich) {
    if (W == w && H == h && S == s && rich == r) return tex.data();
    w = W; h = H; s = S; r = rich;
    tex.assign(size_t(W) * H, SoilTexel{0, 0, 0});
    tex.shrink_to_fit();
    // Broad colour and relief vary slowly: sample them once per field unit and interpolate.
    const int cw = W / S + 2, ch = H / S + 2;
    std::vector<float> broad(size_t(cw) * ch * 4);
    for (int gy = 0; gy < ch; gy++)
        for (int gx = 0; gx < cw; gx++) {
            const float x = float(gx), y = float(gy);
            // Domain warp keeps patches and strata organic.
            const float wx = x + 9 * noise(x / 37, y / 37, 1), wy = y + 9 * noise(x / 41, y / 41, 2);
            const float patch = noise(wx / 58, wy / 44, 3), clod = noise(wx / 8.5f, wy / 6.5f, 4), crumb = noise(wx / 3.1f, wy / 2.6f, 5);
            const float band = noise(wx / 120, (wy + 5 * noise(wx / 70, wy / 70, 7)) / 7.5f, 6);
            float* b = &broad[(size_t(gy) * cw + gx) * 4];
            b[0] = 0.075f * patch + 0.050f * clod + 0.030f * crumb + 0.085f * band;
            b[1] = 4 * noise(wx / 83, wy / 52, 8) + 2 * band + clod;
            b[2] = 0.8f * noise(x / 6, y / 6, 14); b[3] = 0.8f * noise(x / 6, y / 6, 15);   // clod lattice warp
        }

    std::vector<float> light(size_t(W) * H), cover(size_t(W) * H, 0.0f), warm(size_t(W) * H);
    for (int py = 0; py < H; py++)
        for (int px = 0; px < W; px++) {
            const float x = (px + 0.5f) / S, y = (py + 0.5f) / S;   // field units: same layout in HD and FHD
            const int gx = int(x), gy = int(y);
            const float u = x - gx, v = y - gy;
            const float* b = &broad[(size_t(gy) * cw + gx) * 4];
            const float* n = b + size_t(cw) * 4;
            auto mixed = [&](int k) { return (b[k] * (1 - u) + b[k + 4] * u) * (1 - v) + (n[k] * (1 - u) + n[k + 4] * u) * v; };
            const size_t at = size_t(py) * W + px;
            light[at] = mixed(0); warm[at] = mixed(1);
            // Clods: a small height field lit from the upper left gives the soil its relief.
            // Sampled on a rotated, warped lattice so the noise grid cannot show through.
            const float rx = 0.8f * x - 0.6f * y + mixed(2), ry = 0.6f * x + 0.8f * y + mixed(3);
            const float relief = noise(rx / 2.6f, ry / 2.1f, 11) - noise((rx + 1.2f) / 2.6f, (ry + 0.3f) / 2.1f, 11);
            light[at] += 0.16f * relief + 0.040f * noise(x / 1.1f, y / 1.1f, 9);
            if (rich) light[at] += 0.11f * (noise(x * 1.3f, y * 1.3f, 12) - noise((x + 0.35f) * 1.3f, (y + 0.35f) * 1.3f, 12))
                                 + 0.055f * (hashf(px, py, 13) - 0.5f);
        }

    pebbles(light, cover, W, H, S, 27, 0.14f, 2.0f, 4.6f, 20, rich);
    pebbles(light, cover, W, H, S, 10, 0.22f, 0.8f, 2.2f, 40, rich);
    if (rich) pebbles(light, cover, W, H, S, 4.2f, 0.20f, 0.45f, 1.0f, 60, false);

    for (size_t at = 0; at < tex.size(); at++) {
        tex[at].light = int8_t(std::clamp(light[at] * 256.0f, -127.0f, 127.0f));
        tex[at].warm = int8_t(std::clamp(warm[at], -127.0f, 127.0f));
        tex[at].stone = uint8_t(cover[at] * 135);
    }
    return tex.data();
}

} // namespace se
