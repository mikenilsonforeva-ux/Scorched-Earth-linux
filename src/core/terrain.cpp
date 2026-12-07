#include "terrain.h"
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <fstream>

namespace se {

bool MtnImage::load(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) return false;
    std::vector<uint8_t> d((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    if (d.size() < 72 || d[0] != 'M' || d[1] != 'T') return false;
    w = d[6] | (d[7] << 8);
    h = d[10] | (d[11] << 8);
    if (w <= 0 || w > 4000 || h <= 0 || h > 2000) return false;
    for (int i = 0; i < 16; i++) pal[i] = rgb(d[24 + i * 3], d[25 + i * 3], d[26 + i * 3]);
    size_t p = 72;
    cols.assign(w, {});
    for (int x = 0; x < w; x++) {
        if (p + 2 > d.size()) return false;
        int n = d[p] | (d[p + 1] << 8);
        p += 2;
        size_t nb = (size_t(n) + 1) / 2;
        if (p + nb > d.size() || n > h) return false;
        cols[x].resize(n);
        for (int i = 0; i < n; i++) cols[x][i] = (i & 1) ? (d[p + i / 2] & 15) : (d[p + i / 2] >> 4);
        p += nb;
    }
    return true;
}

int Terrain::surfaceY(int x) const {
    if (x < 0 || x >= FIELD_W) return FIELD_H;
    for (int y = 0; y < FIELD_H; y++) if (cell[size_t(y) * FIELD_W + x]) return y;
    return FIELD_H;
}

uint32_t Terrain::dirtColor(Rng& rng, int y) const {
    float t = std::clamp((y - 100) / 260.0f, 0.0f, 1.0f);
    uint32_t c = t < 0.5f ? mix(theme[0], theme[1], t * 2) : mix(theme[1], theme[2], (t - 0.5f) * 2);
    int n = rng.range(-9, 9);
    return rgb(cr(c) + n, cg(c) + n, cb(c) + n);
}

void Terrain::paintColumn(int x, int top, Rng& rng) {
    for (int y = 0; y < FIELD_H; y++) cell[size_t(y) * FIELD_W + x] = 0;
    for (int y = std::max(0, top); y < FIELD_H; y++) {
        uint32_t c = dirtColor(rng, y);
        if (y - top < 3) c = mix(c, theme[0], 0.65f);   // surface layer
        cell[size_t(y) * FIELD_W + x] = c;
    }
}

void Terrain::generate(Rng& rng, const Settings& s, const std::string& assetDir) {
    static const uint32_t themes[][3] = {
        {0x4C8A3A, 0x8A5B2E, 0x4E3220}, {0x9AA0A0, 0x70767A, 0x484C50},
        {0xD8B866, 0xB48B46, 0x7A5A2C}, {0x5C9E4A, 0x7B7B4B, 0x4A4A3A}};
    int ti = rng.range(0, 3);
    for (int i = 0; i < 3; i++) theme[i] = 0xFF000000u | themes[ti][i];
    std::fill(dirty.begin(), dirty.end(), 1);
    if (rng.chance(s.percentMountains / 100.0f) && !assetDir.empty()) {
        std::vector<std::string> files;
        if (DIR* d = opendir(assetDir.c_str())) {
            while (auto* e = readdir(d)) {
                std::string n = e->d_name;
                if (n.size() > 4 && (n.substr(n.size() - 4) == ".MTN" || n.substr(n.size() - 4) == ".mtn")) files.push_back(assetDir + "/" + n);
            }
            closedir(d);
        }
        std::sort(files.begin(), files.end());
        if (!files.empty() && generateFromMtn(rng, files[rng.range(0, int(files.size()) - 1)])) return;
    }
    generateRandom(rng, s);
}

bool Terrain::generateFromMtn(Rng& rng, const std::string& file) {
    MtnImage m;
    if (!m.load(file)) return false;
    name = file.substr(file.find_last_of('/') + 1);
    bool flip = rng.chance(0.5f);
    float vs = std::min(1.0f, 240.0f / m.h);   // keep the top of the screen clear for the HUD
    std::fill(cell.begin(), cell.end(), 0);
    for (int x = 0; x < FIELD_W; x++) {
        int sx = std::clamp(int((flip ? FIELD_W - 1 - x : x) * float(m.w) / FIELD_W), 0, m.w - 1);
        const auto& col = m.cols[sx];
        int n = int(col.size());
        int ytop = FIELD_H - int(n * vs);
        for (int y = std::max(ytop, 0); y < FIELD_H; y++) {
            int i = std::min(n - 1, int((y - ytop) / vs));
            if (n == 0) break;
            cell[size_t(y) * FIELD_W + x] = m.pal[col[i] & 15];
        }
    }
    // Scanned ranges can be very low on one side: raise a floor so tanks have ground.
    for (int x = 0; x < FIELD_W; x++) if (surfaceY(x) > FIELD_H - 40)
        for (int y = FIELD_H - 40; y < FIELD_H; y++) if (!cell[size_t(y) * FIELD_W + x]) cell[size_t(y) * FIELD_W + x] = mix(m.pal[8], m.pal[7], 0.5f);
    theme[0] = m.pal[2]; theme[1] = m.pal[8]; theme[2] = m.pal[9];
    return true;
}

void Terrain::generateRandom(Rng& rng, const Settings& s) {
    name = "random";
    float bump = s.bumpiness / 100.0f, slope = s.slope / 100.0f;
    if (s.randomLand) { bump = rng.uni(0.05f, 0.7f); slope = rng.uni(0.1f, 0.7f); }
    // midpoint displacement + a few sines, in [0,1] height units
    int N = 1024;
    std::vector<float> h(N + 1, 0.0f);
    h[0] = rng.uni(0.2f, 0.7f); h[N] = rng.uni(0.2f, 0.7f);
    float amp = 0.15f + 0.5f * slope;
    for (int step = N; step > 1; step /= 2) {
        for (int i = step / 2; i < N; i += step)
            h[i] = (h[i - step / 2] + h[i + step / 2]) * 0.5f + rng.uni(-amp, amp);
        amp *= 0.42f + 0.25f * bump;
    }
    float ph1 = rng.uni(0, 6.28f), ph2 = rng.uni(0, 6.28f);
    std::vector<float> cols(FIELD_W);
    for (int x = 0; x < FIELD_W; x++) {
        float u = float(x) / (FIELD_W - 1);
        float v = h[int(u * N)] + 0.12f * std::sin(u * 6.28f * 2 + ph1) + 0.05f * std::sin(u * 6.28f * 5 + ph2);
        cols[x] = v;
    }
    float lo = *std::min_element(cols.begin(), cols.end()), hi = *std::max_element(cols.begin(), cols.end());
    float range = std::max(0.01f, hi - lo);
    int minTop = 105, maxTop = FIELD_H - 35;
    std::vector<int> top(FIELD_W);
    for (int x = 0; x < FIELD_W; x++) top[x] = maxTop - int((cols[x] - lo) / range * (maxTop - minTop));
    if (s.flattenPeaks) {
        int cap = (minTop + maxTop) / 2 - 20;
        for (int& t : top) t = std::max(t, cap);
    }
    // light smoothing keeps columns climbable
    for (int pass = 0; pass < 2; pass++)
        for (int x = 1; x < FIELD_W - 1; x++) top[x] = (top[x - 1] + 2 * top[x] + top[x + 1] + 2) / 4;
    for (int x = 0; x < FIELD_W; x++) paintColumn(x, top[x], rng);
}

void Terrain::flatten(int x0, int x1, int y) {
    Rng r(uint64_t(x0) * 7919 + y);
    for (int x = std::max(0, x0); x <= std::min(FIELD_W - 1, x1); x++) {
        for (int yy = 0; yy < y; yy++) cell[size_t(yy) * FIELD_W + x] = 0;
        for (int yy = y; yy < FIELD_H; yy++) if (!cell[size_t(yy) * FIELD_W + x]) cell[size_t(yy) * FIELD_W + x] = dirtColor(r, yy);
        dirty[x] = 1;
    }
}

int Terrain::carveCircle(int cx, int cy, float r) {
    int n = 0, ri = int(std::ceil(r));
    for (int y = std::max(0, cy - ri); y <= std::min(FIELD_H - 1, cy + ri); y++)
        for (int x = std::max(0, cx - ri); x <= std::min(FIELD_W - 1, cx + ri); x++) {
            float dx = x - cx, dy = y - cy;
            if (dx * dx + dy * dy <= r * r && cell[size_t(y) * FIELD_W + x]) { cell[size_t(y) * FIELD_W + x] = 0; n++; }
        }
    touch(cx - ri, cx + ri);
    return n;
}

int Terrain::addCircle(int cx, int cy, float r, uint32_t color) {
    int n = 0, ri = int(std::ceil(r));
    Rng rng(uint64_t(cx) * 31 + cy);
    for (int y = std::max(0, cy - ri); y <= std::min(FIELD_H - 1, cy + ri); y++)
        for (int x = std::max(0, cx - ri); x <= std::min(FIELD_W - 1, cx + ri); x++) {
            float dx = x - cx, dy = y - cy;
            if (dx * dx + dy * dy <= r * r && !cell[size_t(y) * FIELD_W + x]) {
                int j = rng.range(-8, 8);
                cell[size_t(y) * FIELD_W + x] = rgb(cr(color) + j, cg(color) + j, cb(color) + j); n++;
            }
        }
    touch(cx - ri, cx + ri);
    return n;
}

static bool inWedge(float dx, float dy, float r, float angRad, float halfRad) {
    float d2 = dx * dx + dy * dy;
    if (d2 > r * r) return false;
    if (d2 < 1) return true;
    float a = std::atan2(-dy, dx);  // screen y is down
    float diff = std::fabs(std::remainder(a - angRad, 2 * PI));
    return diff <= halfRad;
}

int Terrain::carveWedge(int cx, int cy, float r, float angDeg, float halfDeg) {
    int n = 0, ri = int(r) + 1;
    for (int y = std::max(0, cy - ri); y <= std::min(FIELD_H - 1, cy + ri); y++)
        for (int x = std::max(0, cx - ri); x <= std::min(FIELD_W - 1, cx + ri); x++)
            if (cell[size_t(y) * FIELD_W + x] && inWedge(x - cx, y - cy, r, angDeg * PI / 180, halfDeg * PI / 180)) { cell[size_t(y) * FIELD_W + x] = 0; n++; }
    touch(cx - ri, cx + ri);
    return n;
}

int Terrain::addWedge(int cx, int cy, float r, float angDeg, float halfDeg, uint32_t color) {
    int n = 0, ri = int(r) + 1;
    Rng rng(uint64_t(cx) * 13 + cy);
    for (int y = std::max(0, cy - ri); y <= std::min(FIELD_H - 1, cy + ri); y++)
        for (int x = std::max(0, cx - ri); x <= std::min(FIELD_W - 1, cx + ri); x++)
            if (!cell[size_t(y) * FIELD_W + x] && inWedge(x - cx, y - cy, r, angDeg * PI / 180, halfDeg * PI / 180)) {
                int j = rng.range(-8, 8);
                cell[size_t(y) * FIELD_W + x] = rgb(cr(color) + j, cg(color) + j, cb(color) + j); n++;
            }
    touch(cx - ri, cx + ri);
    return n;
}

bool Terrain::settleStep() {
    bool moved = false;
    for (int x = 0; x < FIELD_W; x++) {
        if (!dirty[x]) continue;
        bool colMoved = false;
        for (int y = FIELD_H - 2; y >= 0; y--) {
            uint32_t& c = cell[size_t(y) * FIELD_W + x];
            uint32_t& b = cell[size_t(y + 1) * FIELD_W + x];
            if (c && !b) { b = c; c = 0; colMoved = true; }
        }
        if (!colMoved) dirty[x] = 0; else moved = true;
    }
    return moved;
}

} // namespace se
