#include "layout.h"
#include "renderer.h"
#include "font5x7.h"
#include "font.h"
#include "../core/i18n.h"
#include <cstring>

namespace se {

const char* skyName(Sky s) {
    static const char* n[] = {"Plain", "Stormy", "Stars", "Shaded", "Sunset", "Cavern", "Black", "Random"};
    return n[int(s)];
}
const char* wallsName(Walls w) {
    static const char* n[] = {"None", "Concrete", "Padded", "Rubber", "Spring", "Wrap-around", "Random", "Erratic"};
    return n[int(w)];
}
// colours of the borders as documented in SCORCH.DOC (Physics menu)
uint32_t wallsColor(Walls w) {
    switch (w) {
    case Walls::Concrete: return rgb(255, 255, 255);
    case Walls::Padded: return rgb(60, 220, 60);
    case Walls::Rubber: return rgb(230, 50, 50);
    case Walls::Spring: return rgb(60, 220, 230);
    case Walls::Wrap: return rgb(240, 230, 60);
    default: return rgb(110, 110, 110);
    }
}

// Deterministic visual noise: never uses the game RNG (physics/RNG are untouched).
static float hash2(int x, int y) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u; h = (h ^ (h >> 13)) * 1274126177u;
    return ((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
}
static float smoothNoise(float x, float y) {
    int ix = int(std::floor(x)), iy = int(std::floor(y));
    float fx = x - ix, fy = y - iy;
    fx = fx * fx * (3 - 2 * fx); fy = fy * fy * (3 - 2 * fy);
    float a = hash2(ix, iy), b = hash2(ix + 1, iy), c = hash2(ix, iy + 1), d = hash2(ix + 1, iy + 1);
    return (a + (b - a) * fx) * (1 - fy) + (c + (d - c) * fx) * fy;
}

void Renderer::setMode(GfxMode m) {
    setPresentation(m, resolution, fontQuality, tankDetail, terrainDetail, fxQuality, atmosphere);
}

void Renderer::setPresentation(GfxMode m, ScreenRes res, FontQuality font, DetailQuality tank, DetailQuality terrain,
                               FxQuality fx, bool atm) {
    mode = m;
    resolution = res;
    fontQuality = font;
    tankDetail = tank;
    terrainDetail = terrain;
    fxQuality = fx;
    atmosphere = atm;
    // Logical world remains 640x360. Output framebuffer scales by integer factor:
    // HD => 1280x720 (S=2), Full HD => 1920x1080 (S=3). Physics/world coords unchanged.
    S = (resolution == ScreenRes::FHD1080) ? 3 : 2;
    W = FIELD_W * S; H = FIELD_H * S;
    px.assign(size_t(W) * H, 0xFF000000);
    base.assign(size_t(W) * H, 0);
    sky.assign(size_t(W) * H, 0);
    baseKey = 0;
    terrainHash = 0;
    skyKey = -1;
    trace.assign(size_t(FIELD_W) * FIELD_H, 0);
    traceCells.clear();
    surfaceRow.clear();
    colCx.resize(W); colX0.resize(W); colX1.resize(W); colFu.resize(W); colWu0.resize(W);
    for (int x = 0; x < W; x++) {
        float u = (x + 0.5f) / S - 0.5f;
        int cx = int(std::floor(u));
        float fu = u - cx;
        colCx[x] = cx;
        colX0[x] = std::clamp(cx, 0, FIELD_W - 1);
        colX1[x] = std::clamp(cx + 1, 0, FIELD_W - 1);
        colFu[x] = fu;
        colWu0[x] = 1.0f - fu;
    }
    prevTerrain.clear();
    if (cellNoise.empty()) {
        cellNoise.resize(size_t(FIELD_W) * FIELD_H);
        for (int y = 0; y < FIELD_H; y++) for (int x = 0; x < FIELD_W; x++) cellNoise[size_t(y) * FIELD_W + x] = hash2(x, y);
        int mw = FIELD_W / 4 + 2, mh = FIELD_H / 4 + 2;
        macroNoise.resize(size_t(mw) * mh);
        for (int y = 0; y < mh; y++) for (int x = 0; x < mw; x++) macroNoise[size_t(y) * mw + x] = smoothNoise(x * 0.44f, y * 0.44f);
        cellShade.assign(size_t(FIELD_W) * FIELD_H, 1.0f);
    }
}

void Renderer::clear(uint32_t c) { std::fill(px.begin(), px.end(), c); }

// Integer-alpha blend used by the constant-coverage interior spans of discs and thick lines.
static inline void blendSpanPx(uint32_t& d, uint32_t c, int ia) {
    if (ia >= 255) { d = c | 0xFF000000u; return; }
    int r = cr(d) + (((cr(c) - cr(d)) * ia) >> 8), g = cg(d) + (((cg(c) - cg(d)) * ia) >> 8), b = cb(d) + (((cb(c) - cb(d)) * ia) >> 8);
    d = 0xFF000000u | (r << 16) | (g << 8) | b;
}

void Renderer::blendPx(int x, int y, uint32_t c, float a) {
    if (x < 0 || y < 0 || x >= W || y >= H || a <= 0) return;
    uint32_t& d = px[size_t(y) * W + x];
    if (a >= 0.999f) { d = c | 0xFF000000u; return; }
    blendSpanPx(d, c, int(a * 256));
}

void Renderer::rect(float x, float y, float w, float h, uint32_t c, float alpha) {
    occludeText(x, y, w, h, alpha);
    int x0 = std::max(0, int(std::lround(x * S))), y0 = std::max(0, int(std::lround(y * S)));
    int x1 = std::min(W, int(std::lround((x + w) * S))), y1 = std::min(H, int(std::lround((y + h) * S)));
    if (x1 <= x0 || y1 <= y0) return;
    if (alpha >= 0.999f) {
        uint32_t col = c | 0xFF000000u;
        for (int yy = y0; yy < y1; yy++) std::fill(px.begin() + size_t(yy) * W + x0, px.begin() + size_t(yy) * W + x1, col);
        return;
    }
    int ia = int(alpha * 256);
    int rr = cr(c), gg = cg(c), bb = cb(c);
    for (int yy = y0; yy < y1; yy++) {
        uint32_t* row = px.data() + size_t(yy) * W;
        for (int xx = x0; xx < x1; xx++) {
            uint32_t d = row[xx];
            int r = cr(d) + (((rr - cr(d)) * ia) >> 8);
            int g = cg(d) + (((gg - cg(d)) * ia) >> 8);
            int b = cb(d) + (((bb - cb(d)) * ia) >> 8);
            row[xx] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
}
void Renderer::frame(float x, float y, float w, float h, uint32_t c, float a) {
    float t = std::max(1.0f / S, 0.6f);
    rect(x, y, w, t, c, a); rect(x, y + h - t, w, t, c, a); rect(x, y, t, h, c, a); rect(x + w - t, y, t, h, c, a);
}

void Renderer::roundRect(float x, float y, float w, float h, float r, uint32_t c, float alpha) {
    occludeText(x, y, w, h, alpha);
    float R = std::min(r, std::min(w, h) * 0.5f) * S;
    int x0 = std::max(0, int(std::lround(x * S))), y0 = std::max(0, int(std::lround(y * S)));
    int x1 = std::min(W, int(std::lround((x + w) * S))), y1 = std::min(H, int(std::lround((y + h) * S)));
    float X0 = x * S, Y0 = y * S, X1 = (x + w) * S, Y1 = (y + h) * S;
    for (int yy = y0; yy < y1; yy++) {
        float py = yy + 0.5f;
        float inset = 0;
        if (R > 0.5f && py < Y0 + R) inset = R - std::sqrt(std::max(0.0f, R * R - (Y0 + R - py) * (Y0 + R - py)));
        else if (R > 0.5f && py > Y1 - R) inset = R - std::sqrt(std::max(0.0f, R * R - (py - (Y1 - R)) * (py - (Y1 - R))));
        int bx0 = std::max(x0, int(std::ceil(X0 + inset))), bx1 = std::min(x1, int(std::floor(X1 - inset)));
        if (alpha >= 0.999f) {
            uint32_t col = c | 0xFF000000u;
            for (int xx = bx0; xx < bx1; xx++) px[size_t(yy) * W + xx] = col;
        } else {
            int ia = int(alpha * 256);
            int rr = cr(c), gg = cg(c), bb = cb(c);
            uint32_t* row = px.data() + size_t(yy) * W;
            for (int xx = bx0; xx < bx1; xx++) {
                uint32_t d = row[xx];
                int r = cr(d) + (((rr - cr(d)) * ia) >> 8);
                int g = cg(d) + (((gg - cg(d)) * ia) >> 8);
                int b = cb(d) + (((bb - cb(d)) * ia) >> 8);
                row[xx] = 0xFF000000u | (r << 16) | (g << 8) | b;
            }
        }
    }
}

void Renderer::line(float x0, float y0, float x1, float y1, uint32_t c, float thick, float alpha) {
    if (alpha <= 0) return;
    float dx = (x1 - x0) * S, dy = (y1 - y0) * S;
    int n = std::max(1, int(std::max(std::fabs(dx), std::fabs(dy))));
    float rad = std::max(0.5f, thick * S * 0.5f), rad2 = rad * rad;
    int ia = alpha >= 0.999f ? 255 : int(alpha * 256);
    if (ia <= 0) return;
    if (rad <= 0.75f) {
        for (int i = 0; i <= n; i++) blendPx(int(x0 * S + dx * i / n), int(y0 * S + dy * i / n), c, alpha);
        return;
    }
    for (int i = 0; i <= n; i++) {
        float x = x0 * S + dx * i / n, y = y0 * S + dy * i / n;
        int ix0 = std::max(0, int(std::floor(x - rad))), ix1 = std::min(W - 1, int(std::ceil(x + rad)));
        int iy0 = std::max(0, int(std::floor(y - rad))), iy1 = std::min(H - 1, int(std::ceil(y + rad)));
        for (int yy = iy0; yy <= iy1; yy++) {
            float ay = yy + 0.5f - y, ay2 = ay * ay;
            if (ay2 > rad2) continue;
            float hw = std::sqrt(rad2 - ay2);
            int cxa = std::max(ix0, int(std::ceil(x - hw - 0.5f)));
            int cxb = std::min(ix1, int(std::floor(x + hw - 0.5f)));
            uint32_t* row = px.data() + size_t(yy) * W;
            for (int xx = cxa; xx <= cxb; xx++) blendSpanPx(row[xx], c, ia);
        }
    }
}

void Renderer::dashLine(float x0, float y0, float x1, float y1, uint32_t c, float dash, float alpha) {
    float len = std::hypot(x1 - x0, y1 - y0);
    if (len < 0.001f) return;
    float ux = (x1 - x0) / len, uy = (y1 - y0) / len;
    for (float t = 0; t < len; t += dash * 2) line(x0 + ux * t, y0 + uy * t, x0 + ux * std::min(len, t + dash), y0 + uy * std::min(len, t + dash), c, 1.0f, alpha);
}

void Renderer::disc(float cx, float cy, float r, uint32_t c, float alpha) {
    float R = r * S, X = cx * S, Y = cy * S;
    if (R <= 0 || alpha <= 0) return;
    float R2 = R * R, inner2 = (R - 0.5f) * (R - 0.5f), outer2 = (R + 0.5f) * (R + 0.5f);
    int y0 = std::max(0, int(std::floor(Y - R - 1))), y1 = std::min(H - 1, int(std::ceil(Y + R + 1)));
    int x0 = std::max(0, int(std::floor(X - R - 1))), x1 = std::min(W - 1, int(std::ceil(X + R + 1)));
    bool classic = mode == GfxMode::Classic;
    float core2 = classic ? R2 : inner2;
    int ia = alpha >= 0.999f ? 255 : int(alpha * 256);
    if (ia <= 0) return;
    for (int y = y0; y <= y1; y++) {
        float ay = y + 0.5f - Y, ay2 = ay * ay;
        if (ay2 > outer2) continue;
        uint32_t* row = px.data() + size_t(y) * W;
        int cxa = 1, cxb = 0;
        if (ay2 <= core2) {
            float hw = std::sqrt(core2 - ay2);
            cxa = std::max(x0, int(std::ceil(X - hw - 0.5f)));
            cxb = std::min(x1, int(std::floor(X + hw - 0.5f)));
        }
        float ohw = std::sqrt(std::max(0.0f, outer2 - ay2));
        int exa = std::max(x0, int(std::ceil(X - ohw - 0.5f)));
        int exb = std::min(x1, int(std::floor(X + ohw - 0.5f)));
        for (int x = exa; x <= exb; x++) {
            if (x >= cxa && x <= cxb) { blendSpanPx(row[x], c, ia); continue; }
            float ax = x + 0.5f - X, d2 = ax * ax + ay2;
            if (d2 > outer2) continue;
            if (classic) { if (d2 <= R2) blendSpanPx(row[x], c, ia); }
            else if (d2 <= inner2) blendSpanPx(row[x], c, ia);
            else {
                float cov = std::clamp(R - std::sqrt(d2) + 0.5f, 0.0f, 1.0f);
                if (cov > 0) blendPx(x, y, c, alpha * cov);
            }
        }
    }
}

void Renderer::ring(float cx, float cy, float r, uint32_t c, float thick, float alpha) {
    float R = r * S, X = cx * S, Y = cy * S, T = std::max(1.0f, thick * S);
    if (R <= 0) return;
    float half = T * 0.5f + 0.5f;
    float hi = R + half, lo = std::max(0.0f, R - half);
    float hi2 = hi * hi, lo2 = lo * lo;
    int y0 = std::max(0, int(std::floor(Y - hi))), y1 = std::min(H - 1, int(std::ceil(Y + hi)));
    int x0 = std::max(0, int(std::floor(X - hi))), x1 = std::min(W - 1, int(std::ceil(X + hi)));
    for (int y = y0; y <= y1; y++) {
        float ay = y + 0.5f - Y, ay2 = ay * ay;
        for (int x = x0; x <= x1; x++) {
            float ax = x + 0.5f - X, d2 = ax * ax + ay2;
            if (d2 > hi2 || d2 < lo2) continue;
            float cov = std::clamp(half - std::fabs(std::sqrt(d2) - R), 0.0f, 1.0f);
            if (cov > 0) blendPx(x, y, c, alpha * cov);
        }
    }
}

// Soft additive light bloom. Evaluated on the logical pixel grid and expanded SxS:
// glows are low-frequency, so this is visually identical while cutting work by S^2.
void Renderer::glow(float cx, float cy, float r, uint32_t c, float strength) {
    r = std::min(r, 110.0f);
    float R = r * S, X = cx * S, Y = cy * S;
    // Sub-1/255 additive contribution is invisible; skip its block fill.
    if (R <= 0.5f || strength < 0.012f) return;
    float invR2 = 1.0f / (R * R);
    // Large soft blooms use a coarser block size (2*S) for another 4x speedup.
    int step = S * (r > 30.0f ? 2 : 1);
    int y0 = std::max(0, int(std::floor((Y - R) / step)) * step), y1 = std::min(H - 1, int(std::ceil((Y + R) / step)) * step);
    int x0 = std::max(0, int(std::floor((X - R) / step)) * step), x1 = std::min(W - 1, int(std::ceil((X + R) / step)) * step);
    int rr = cr(c), gg = cg(c), bb = cb(c);
    for (int by = y0; by <= y1; by += step) {
        float ay = by + step * 0.5f - Y, ay2 = ay * ay;
        for (int bx = x0; bx <= x1; bx += step) {
            float ax = bx + step * 0.5f - X, q = 1.0f - (ax * ax + ay2) * invR2;
            if (q <= 0) continue;
            float a = q * q * strength;
            int ar = int(rr * a), ag = int(gg * a), ab = int(bb * a);
            if ((ar | ag | ab) == 0) continue;
            int ye = std::min(H, by + step), xe = std::min(W, bx + step);
            for (int y = by; y < ye; y++) {
                uint32_t* row = px.data() + size_t(y) * W;
                for (int x = bx; x < xe; x++) {
                    uint32_t p = row[x];
                    row[x] = rgb(std::min(255, cr(p) + ar), std::min(255, cg(p) + ag), std::min(255, cb(p) + ab));
                }
            }
        }
    }
}

int Renderer::textW(const std::string& s, int scale) const {
    const int w = textWidth5x7(s, scale);
    return face && textScale != 1.0f ? int(std::ceil(w * textScale)) : w;
}

bool Renderer::loadFonts(const std::string& dir) {
    auto f = std::make_shared<Typeface>();
    if (!f->load(dir)) return false;
    face = std::move(f);
    return true;
}

void Renderer::setTextLayer(int w, int h) {
    lw = w; lh = h;
    layer.assign(size_t(w) * h, 0);
    boxes.clear(); oldBoxes.clear();
}

void Renderer::beginText() {
    for (const IRect& r : boxes)
        for (int y = r.y; y < r.y + r.h; y++) std::fill_n(layer.begin() + size_t(y) * lw + r.x, r.w, 0u);
    oldBoxes.swap(boxes);
    boxes.clear();
}

std::vector<Renderer::IRect> Renderer::textDirty() const {
    std::vector<IRect> d = oldBoxes;
    d.insert(d.end(), boxes.begin(), boxes.end());
    return d;
}

// Panels and fades drawn after some text must cover it, exactly as they did in a single buffer.
void Renderer::occludeText(float x, float y, float w, float h, float alpha) {
    if (boxes.empty() || alpha <= 0) return;
    const float k = float(lw) / FIELD_W;
    const int x0 = int(std::lround(x * k)), y0 = int(std::lround(y * k));
    const int x1 = int(std::lround((x + w) * k)), y1 = int(std::lround((y + h) * k));
    const float keep = 1.0f - std::min(1.0f, alpha);
    for (const IRect& r : boxes)
        for (int yy = std::max(y0, r.y); yy < std::min(y1, r.y + r.h); yy++)
            for (int xx = std::max(x0, r.x); xx < std::min(x1, r.x + r.w); xx++) {
                uint32_t& d = layer[size_t(yy) * lw + xx];
                d = (d & 0x00FFFFFFu) | (uint32_t((d >> 24) * keep) << 24);
            }
}

// x, y: top-left of the 7-unit cap box, in field units. Each glyph owns a 6*scale unit cell.
void Renderer::vectorText(float x, float y, const std::string& s, uint32_t c, int scale, bool shadow) {
    const bool useLayer = !layer.empty();
    const float k = useLayer ? float(lw) / FIELD_W : float(S);
    const int bw = useLayer ? lw : W, bh = useLayer ? lh : H;
    uint32_t* buf = useLayer ? layer.data() : px.data();
    const float size = scale * textScale;
    y += 3.5f * (scale - size);
    const int em = std::max(1, int(std::lround(10 * size * k)));
    const int baseline = int(std::lround((y + 7 * size - 0.3f * textScale) * k));
    const int offset = std::max(1, int(std::lround(k * 0.35f)));
    int minX = bw, minY = bh, maxX = 0, maxY = 0;
    for (int pass = shadow ? 0 : 1; pass < 2; pass++) {
        const uint32_t col = pass == 0 ? rgb(0, 0, 0) : c;
        const float strength = pass == 0 ? 0.45f : 1.0f;
        size_t i = 0; uint32_t cp = 0;
        for (int n = 0; i < s.size(); n++) {
            decodeUtf8(s, i, cp);
            const Typeface::Glyph& g = face->glyph(weight, em, cp);
            const int gx = int(std::lround((x + n * 6 * size) * k)) + g.left + (pass == 0 ? offset : 0);
            const int gy = baseline - g.top + (pass == 0 ? offset : 0);
            const int ax = std::max(0, gx), ay = std::max(0, gy), bx = std::min(bw, gx + g.w), by = std::min(bh, gy + g.h);
            if (ax >= bx || ay >= by) continue;
            minX = std::min(minX, ax); minY = std::min(minY, ay); maxX = std::max(maxX, bx); maxY = std::max(maxY, by);
            for (int yy = ay; yy < by; yy++)
                for (int xx = ax; xx < bx; xx++) {
                    const float a = g.a[size_t(yy - gy) * g.w + (xx - gx)] / 255.0f * strength;
                    if (a <= 0) continue;
                    uint32_t& d = buf[size_t(yy) * bw + xx];
                    const float da = useLayer ? (d >> 24) / 255.0f : 1.0f;
                    const float oa = a + da * (1 - a), t = a / oa;          // straight-alpha "over"
                    d = (mix(d, col, t) & 0x00FFFFFFu) | (uint32_t(oa * 255 + 0.5f) << 24);
                }
        }
    }
    if (useLayer && maxX > minX && maxY > minY) boxes.push_back({minX, minY, maxX - minX, maxY - minY});
}

void Renderer::text(float x, float y, const std::string& s, uint32_t c, int scale, int align, bool shadow) {
    int w = textW(s, scale);
    float x0 = align == 1 ? x - w / 2.0f : (align == 2 ? x - w : x);
    if (face) { vectorText(x0, y, s, c, scale, shadow); return; }
    const bool smooth = (fontQuality == FontQuality::Smooth);
    for (int pass = shadow ? 0 : 1; pass < 2; pass++) {
        float ox = pass == 0 ? 1.0f : 0.0f, oy = ox;
        uint32_t col = pass == 0 ? rgb(0, 0, 0) : c;
        float cx = x0;
        size_t i = 0; uint32_t cp = 0;
        while (i < s.size()) {
            decodeUtf8(s, i, cp);
            const Glyph5x7* g = glyph5x7(cp);
            auto on = [&](int c5, int r7) -> bool {
                if (c5 < 0 || c5 >= 5 || r7 < 0 || r7 >= 7) return false;
                return (g->col[c5] & (1 << r7)) != 0;
            };
            for (int col5 = 0; col5 < 5; col5++) {
                for (int row = 0; row < 7; row++) {
                    bool isOn = on(col5, row);
                    if (isOn) {
                        rect(cx + col5 * scale + ox, y + row * scale + oy, float(scale), float(scale), col, pass == 0 ? 0.70f : 1.0f);
                    } else if (smooth) {
                        // Simple bitmap AA fringe: soften edges for readability at HD/FHD.
                        int n = 0;
                        if (on(col5 - 1, row)) n++;
                        if (on(col5 + 1, row)) n++;
                        if (on(col5, row - 1)) n++;
                        if (on(col5, row + 1)) n++;
                        if (on(col5 - 1, row - 1)) n++;
                        if (on(col5 + 1, row - 1)) n++;
                        if (on(col5 - 1, row + 1)) n++;
                        if (on(col5 + 1, row + 1)) n++;
                        if (n > 0) {
                            float a = (pass == 0 ? 0.10f : 0.18f) * std::min(3, n);
                            rect(cx + col5 * scale + ox, y + row * scale + oy, float(scale), float(scale), col, a);
                        }
                    }
                }
            }
            cx += 6 * scale;
        }
    }
}

// ------------------------------------------------------------------ sky, atmosphere & terrain

static int skyKeyFor(const Game& g, GfxMode mode, ScreenRes res, bool atm) {
    return int(g.round) * 16 + int(g.roundSky) + int(mode) * 1000 + int(res) * 10000 + int(atm) * 100000;
}

// Sun / moon disc with a soft multi-stop halo, painted on the logical sky buffer.
static void paintSkyOrb(std::vector<uint32_t>& small, Sky s) {
    if (s != Sky::Sunset && s != Sky::Plain && s != Sky::Shaded && s != Sky::Stars) return;
    float cx = FIELD_W * (s == Sky::Sunset ? 0.72f : 0.78f);
    float cy = FIELD_H * (s == Sky::Sunset ? 0.66f : (s == Sky::Stars ? 0.22f : 0.26f));
    float R = FIELD_H * (s == Sky::Sunset ? 0.085f : (s == Sky::Stars ? 0.042f : 0.055f));
    float haloR = R * (s == Sky::Sunset ? 4.2f : 3.4f), hr2 = haloR * haloR;
    uint32_t warm = (s == Sky::Sunset) ? rgb(255, 145, 55)
                  : (s == Sky::Stars) ? rgb(150, 175, 245) : rgb(255, 240, 190);
    uint32_t core = (s == Sky::Sunset) ? rgb(255, 245, 185)
                  : (s == Sky::Stars) ? rgb(235, 242, 255) : rgb(255, 252, 230);
    int y0 = std::max(0, int(cy - haloR)), y1 = std::min(FIELD_H - 1, int(cy + haloR));
    int x0 = std::max(0, int(cx - haloR)), x1 = std::min(FIELD_W - 1, int(cx + haloR));
    for (int y = y0; y <= y1; y++) {
        float b = y + 0.5f - cy, b2 = b * b;
        for (int x = x0; x <= x1; x++) {
            float a = x + 0.5f - cx, d2 = a * a + b2;
            if (d2 >= hr2) continue;
            uint32_t& dst = small[size_t(y) * FIELD_W + x];
            if (d2 <= R * R) { dst = core; continue; }
            float q = 1.0f - std::sqrt(d2) / haloR;
            dst = mix(dst, warm, q * q * (s == Sky::Sunset ? 0.42f : 0.30f));
        }
    }
    if (s == Sky::Stars) {
        // Faint lunar craters / maria, baked once into the cached sky.
        float cr = R * 0.22f;
        for (int n = 0; n < 4; n++) {
            float ox = cx + (hash2(n, 601) - 0.5f) * R * 1.1f;
            float oy = cy + (hash2(n, 607) - 0.5f) * R * 1.1f;
            int yy0 = std::max(0, int(oy - cr)), yy1 = std::min(FIELD_H - 1, int(oy + cr));
            int xx0 = std::max(0, int(ox - cr)), xx1 = std::min(FIELD_W - 1, int(ox + cr));
            for (int y = yy0; y <= yy1; y++) for (int x = xx0; x <= xx1; x++) {
                float dx = x + 0.5f - ox, dy = y + 0.5f - oy;
                if (dx * dx + dy * dy <= cr * cr) small[size_t(y) * FIELD_W + x] = shade(small[size_t(y) * FIELD_W + x], 0.91f);
            }
        }
    }
}

// Distant parallax landscapes baked into the cached sky: 3 receding silhouette layers
// with atmospheric perspective, sunlit rims and sky-specific terrain motifs.
// Purely decorative: drawn under the real terrain, never touching collision cells.
static void paintDistantScenery(std::vector<uint32_t>& small, Sky s, bool enh, bool atm) {
    if (s == Sky::Black) return;
    if (!enh) {
        // Classic mode keeps a simple flat horizon band.
        uint32_t band = mix(rgb(90, 105, 130), small[size_t(FIELD_H - 1) * FIELD_W], 0.45f);
        for (int y = int(FIELD_H * 0.78f); y < FIELD_H; y++)
            for (int x = 0; x < FIELD_W; x++) small[size_t(y) * FIELD_W + x] = band;
        return;
    }
    // Horizon haze gives depth before silhouettes are painted.
    if (atm) {
        uint32_t haze = (s == Sky::Sunset) ? rgb(255, 185, 115)
                      : (s == Sky::Shaded) ? rgb(130, 220, 225)
                      : (s == Sky::Cavern) ? rgb(150, 95, 55)
                      : (s == Sky::Stars) ? rgb(55, 65, 115) : rgb(195, 220, 245);
        for (int y = int(FIELD_H * 0.48f); y < FIELD_H; y++) {
            float f = float(y - FIELD_H * 0.48f) / (FIELD_H * 0.52f);
            float a = 0.26f * std::sin(f * PI);
            for (int x = 0; x < FIELD_W; x++) {
                size_t i = size_t(y) * FIELD_W + x;
                small[i] = mix(small[i], haze, a);
            }
        }
    }
    struct Layer { float base, amp, freq, haze; uint32_t col, rim; };
    Layer layers[3];
    switch (s) {
    case Sky::Sunset:
        layers[0] = {0.64f, 22, 0.008f, 0.55f, rgb(128, 72, 96),  rgb(255, 178, 120)};
        layers[1] = {0.70f, 17, 0.013f, 0.32f, rgb(94, 52, 76),   rgb(235, 135, 95)};
        layers[2] = {0.77f, 12, 0.021f, 0.12f, rgb(56, 33, 54),   rgb(190, 95, 68)};
        break;
    case Sky::Stormy:
        layers[0] = {0.61f, 20, 0.010f, 0.48f, rgb(48, 52, 68),   rgb(112, 122, 145)};
        layers[1] = {0.68f, 15, 0.016f, 0.28f, rgb(34, 38, 50),   rgb(86, 94, 112)};
        layers[2] = {0.76f, 11, 0.026f, 0.10f, rgb(20, 23, 30),   rgb(62, 68, 82)};
        break;
    case Sky::Stars:
        layers[0] = {0.65f, 18, 0.009f, 0.52f, rgb(26, 30, 62),   rgb(90, 105, 165)};
        layers[1] = {0.72f, 13, 0.015f, 0.30f, rgb(18, 20, 44),   rgb(70, 82, 130)};
        layers[2] = {0.79f, 9,  0.024f, 0.10f, rgb(10, 12, 26),   rgb(52, 62, 96)};
        break;
    case Sky::Shaded:
        layers[0] = {0.63f, 21, 0.008f, 0.50f, rgb(78, 62, 145),  rgb(135, 235, 215)};
        layers[1] = {0.70f, 16, 0.014f, 0.28f, rgb(55, 48, 112),  rgb(105, 195, 205)};
        layers[2] = {0.77f, 11, 0.022f, 0.08f, rgb(32, 30, 70),   rgb(80, 150, 180)};
        break;
    case Sky::Cavern:
        layers[0] = {0.60f, 19, 0.011f, 0.45f, rgb(48, 32, 24),   rgb(118, 78, 48)};
        layers[1] = {0.69f, 14, 0.018f, 0.24f, rgb(34, 22, 17),   rgb(92, 58, 36)};
        layers[2] = {0.78f, 10, 0.029f, 0.06f, rgb(20, 13, 10),   rgb(70, 44, 28)};
        break;
    default: // Plain
        layers[0] = {0.64f, 20, 0.008f, 0.55f, rgb(112, 145, 188), rgb(215, 232, 248)};
        layers[1] = {0.70f, 15, 0.014f, 0.32f, rgb(82, 116, 158),  rgb(175, 205, 230)};
        layers[2] = {0.77f, 11, 0.023f, 0.10f, rgb(56, 84, 118),   rgb(135, 168, 198)};
        break;
    }
    for (int L = 0; L < 3; L++) {
        const Layer& ly = layers[L];
        uint32_t baseCol = mix(ly.col, small[size_t(int(FIELD_H * ly.base)) * FIELD_W + FIELD_W / 2], ly.haze);
        uint32_t rimCol = mix(ly.rim, small[size_t(int(FIELD_H * ly.base)) * FIELD_W + FIELD_W / 2], ly.haze * 0.5f);
        for (int x = 0; x < FIELD_W; x++) {
            float u = x / 18.0f + L * 11.3f;
            float ridge = smoothNoise(u * ly.freq * 18.0f, L * 3.7f) * 0.55f
                        + smoothNoise(u * ly.freq * 42.0f, L * 7.1f + 5) * 0.30f
                        + std::sin(x * ly.freq * 2.1f + L) * 0.15f;
            int y0 = std::clamp(int(FIELD_H * ly.base - ridge * ly.amp * 2.0f + ly.amp * 0.4f), 4, FIELD_H - 2);
            // Occasional spires / pine silhouettes break up the horizon line.
            int spire = (L >= 1 && hash2(x / 3, y0 + L * 31) > 0.988f) ? int(3 + hash2(x / 3, 91) * 7) : 0;
            for (int y = std::max(0, y0 - spire); y < y0; y++)
                small[size_t(y) * FIELD_W + x] = shade(baseCol, 0.92f);
            // Sun-facing rim light on the ridge crest (warm on the right for Sunset).
            small[size_t(y0) * FIELD_W + x] = rimCol;
            if (y0 + 1 < FIELD_H) small[size_t(y0 + 1) * FIELD_W + x] = mix(rimCol, baseCol, 0.55f);
            for (int y = y0 + 2; y < FIELD_H; y++) {
                float depth = std::min(1.0f, (y - y0) / (ly.amp * 3.0f + 14.0f));
                small[size_t(y) * FIELD_W + x] = shade(baseCol, 1.0f - 0.22f * depth);
            }
        }
    }
}

void Renderer::buildSky(const Game& g) {
    skyKey = skyKeyFor(g, mode, resolution, atmosphere);
    sky.assign(size_t(W) * H, 0);
    Sky s = g.roundSky;
    uint32_t top = rgb(40, 90, 200), mid = top, bot = rgb(150, 200, 255);
    switch (s) {
    case Sky::Plain:  top = rgb(22, 62, 156); mid = rgb(72, 142, 224); bot = rgb(178, 218, 255); break;
    case Sky::Stormy: top = rgb(14, 16, 26);  mid = rgb(42, 46, 62);   bot = rgb(96, 102, 118); break;
    case Sky::Stars:  top = rgb(2, 2, 14);    mid = rgb(10, 12, 42);   bot = rgb(26, 30, 74); break;
    case Sky::Shaded: top = rgb(56, 18, 116); mid = rgb(92, 72, 178);  bot = rgb(84, 190, 224); break;
    case Sky::Sunset: top = rgb(36, 16, 76);  mid = rgb(166, 56, 86);  bot = rgb(255, 168, 68); break;
    case Sky::Cavern: top = rgb(12, 8, 8);    mid = rgb(44, 30, 24);   bot = rgb(92, 64, 42); break;
    default: top = mid = bot = rgb(0, 0, 0); break;
    }
    int bands = mode == GfxMode::Classic ? 24 : 0;
    bool enh = mode == GfxMode::Enhanced;
    // Static sky is built at logical resolution (640x360) and expanded SxS into the framebuffer:
    // identical smooth gradients at a fraction of the cost on HD/FHD (9x fewer pixels at FHD).
    std::vector<uint32_t> small(size_t(FIELD_W) * FIELD_H);
    for (int y = 0; y < FIELD_H; y++) {
        float t = float(y) / FIELD_H;
        if (bands) t = std::floor(t * bands) / bands;
        uint32_t c = t < 0.55f ? mix(top, mid, t / 0.55f) : mix(mid, bot, (t - 0.55f) / 0.45f);
        float v = float(y) / FIELD_H;
        for (int x = 0; x < FIELD_W; x++) {
            uint32_t cc = c;
            float u = float(x) / FIELD_W;
            if (enh && atmosphere && t < 0.18f) {
                float edge = std::fabs(u - 0.5f) * 2.0f;
                cc = shade(cc, 1.0f - 0.10f * edge * (1.0f - t / 0.18f));
            }
            float h = cellNoise[size_t(y) * FIELD_W + x];
            if (s == Sky::Stars || s == Sky::Black) {
                if (s == Sky::Stars && h > 0.9965f) { int vv = 140 + int(h * 100) % 115; cc = rgb(vv, vv, vv); }
                if (enh && atmosphere && s == Sky::Stars) {
                    float band = std::exp(-std::pow((v - (0.22f + 0.13f * std::sin(u * 3.4f))) * 7.0f, 2));
                    float n = smoothNoise(u * 9.0f, v * 9.0f);
                    if (band * n > 0.06f) cc = mix(cc, rgb(70, 62, 130), std::min(0.45f, band * n * 0.55f));
                }
            } else if (s == Sky::Stormy && enh) {
                float n = std::sin(x * 0.022f + std::sin(y * 0.04f) * 2) * 0.5f + std::sin(x * 0.054f - y * 0.026f) * 0.3f;
                cc = shade(cc, 0.85f + n * 0.18f);
            } else if (s == Sky::Cavern && enh) {
                cc = shade(cc, 0.8f + 0.3f * cellNoise[size_t(y / 3) * FIELD_W + x / 3]);
            } else if (enh && atmosphere && s == Sky::Shaded) {
                float y0f = 0.16f + 0.06f * std::sin(u * 7.0f);
                if (v >= y0f && v < y0f + 0.13f) {
                    float a = (1.0f - (v - y0f) / 0.13f) * 0.12f * (0.5f + 0.5f * smoothNoise(u * 12.0f, 1.7f));
                    cc = mix(cc, rgb(90, 255, 190), a);
                }
            }
            small[size_t(y) * FIELD_W + x] = cc;
        }
    }
    if (enh && atmosphere) paintSkyOrb(small, s);
    paintDistantScenery(small, s, enh, atmosphere);
    for (int y = 0; y < FIELD_H; y++) {
        const uint32_t* src = small.data() + size_t(y) * FIELD_W;
        for (int x = 0; x < FIELD_W; x++) {
            uint32_t c = src[x];
            for (int sy = 0; sy < S; sy++) {
                uint32_t* row = sky.data() + size_t(y * S + sy) * W + x * S;
                for (int sx = 0; sx < S; sx++) row[sx] = c;
            }
        }
    }
    if (enh && atmosphere) {
        if (s == Sky::Cavern) {
            // Stalactites along the ceiling (visual only).
            uint32_t rock = rgb(26, 18, 14);
            for (int cx = 0; cx < FIELD_W; cx += 9) {
                float len = 6 + hash2(cx, 77) * 26;
                for (int k = 0; k < int(len); k++) {
                    float half = (1.0f - k / len) * 4.5f;
                    int bx0 = std::max(0, int((cx - half) * S)), bx1 = std::min(W, int((cx + half) * S));
                    for (int sy = 0; sy < S; sy++) {
                        int y = k * S + sy; if (y >= H) break;
                        uint32_t* row = sky.data() + size_t(y) * W;
                        for (int x = bx0; x < bx1; x++) row[x] = rock;
                    }
                }
            }
        }
    }
}

// Animated sky elements (volumetric clouds, twinkling stars, aurora, distant lightning,
// floating dust/embers). Drawn only where the sky is visible, so terrain silhouettes stay crisp.
void Renderer::drawAtmosphere(const Game& g) {
    if (!atmosphere || mode == GfxMode::Classic || fxQuality == FxQuality::Low) return;
    Sky s = g.roundSky;
    auto skyDisc = [&](float x, float y, float r, uint32_t c, float a) {
        if (x < -r || x > FIELD_W + r || y < -r || y > FIELD_H + r) return;
        if (g.terrain.solid(int(x), int(y))) return;
        disc(x, y, r, c, a);
    };
    auto skyGlow = [&](float x, float y, float r, uint32_t c, float a) {
        if (x < -r || x > FIELD_W + r || y < -r || y > FIELD_H + r) return;
        if (g.terrain.solid(int(x), int(y))) return;
        glow(x, y, r, c, a);
    };
    // Low-frequency sky puffs (clouds / dust) are evaluated once per logical pixel and
    // expanded SxS with integer alpha: same soft volume at a fraction of the FHD cost.
    auto skyPuff = [&](float x, float y, float r, uint32_t c, float a) {
        if (x < -r || x > FIELD_W + r || y < -r || y > FIELD_H + r) return;
        if (g.terrain.solid(int(x), int(y))) return;
        int ia = int(a * 256);
        if (ia <= 0) return;
        float inner2 = (r - 0.5f) * (r - 0.5f), outer2 = (r + 0.5f) * (r + 0.5f);
        int rr = cr(c), gg = cg(c), bb = cb(c);
        int y0 = std::max(0, int(std::floor(y - r - 1))), y1 = std::min(FIELD_H - 1, int(std::ceil(y + r + 1)));
        int x0 = std::max(0, int(std::floor(x - r - 1))), x1 = std::min(FIELD_W - 1, int(std::ceil(x + r + 1)));
        for (int ly = y0; ly <= y1; ly++) {
            float ay = ly + 0.5f - y, ay2 = ay * ay;
            for (int lx = x0; lx <= x1; lx++) {
                float ax = lx + 0.5f - x, d2 = ax * ax + ay2;
                if (d2 > outer2) continue;
                int aa = (d2 <= inner2) ? ia : int(ia * std::clamp(r - std::sqrt(d2) + 0.5f, 0.0f, 1.0f));
                if (aa <= 0) continue;
                uint32_t* row = px.data() + size_t(ly * S) * W + lx * S;
                for (int sy = 0; sy < S; sy++) {
                    uint32_t* dst = row + sy * W;
                    for (int sx = 0; sx < S; sx++) {
                        uint32_t d = dst[sx];
                        dst[sx] = 0xFF000000u
                                | ((cr(d) + (((rr - cr(d)) * aa) >> 8)) << 16)
                                | ((cg(d) + (((gg - cg(d)) * aa) >> 8)) << 8)
                                | (cb(d) + (((bb - cb(d)) * aa) >> 8));
                    }
                }
            }
        }
    };
    auto skyLine = [&](float x0, float y0, float x1, float y1, uint32_t c, float w, float a) {
        if (g.terrain.solid(int(x0), int(y0)) || g.terrain.solid(int(x1), int(y1))) return;
        line(x0, y0, x1, y1, c, w, a);
    };
    bool clouds = (s == Sky::Plain || s == Sky::Stormy || s == Sky::Sunset || s == Sky::Shaded);
    if (clouds) {
        bool hi = fxQuality == FxQuality::High;
        int banks = hi ? 4 : 3;
        int puffSpan = 1;
        uint32_t bright = (s == Sky::Stormy) ? rgb(74, 80, 96)
                        : (s == Sky::Sunset) ? rgb(255, 205, 150)
                        : (s == Sky::Shaded) ? rgb(195, 200, 255) : rgb(242, 248, 255);
        uint32_t shadow = (s == Sky::Stormy) ? rgb(28, 31, 42)
                        : (s == Sky::Sunset) ? rgb(145, 74, 92)
                        : (s == Sky::Shaded) ? rgb(96, 92, 165) : rgb(158, 182, 214);
        float alpha = (s == Sky::Stormy) ? 0.30f : 0.20f;
        for (int b = 0; b < banks; b++) {
            float speed = 1.2f + b * 0.62f;   // parallax: higher banks drift faster
            float bx = std::fmod(time * speed + b * 173.0f, FIELD_W + 220.0f) - 110.0f;
            float by = 32.0f + b * 22.0f + 4.0f * std::sin(time * 0.25f + b);
            float w = (hi ? 36.0f : 30.0f) + b * 6.5f;
            // Soft underside shadow then sunlit crown give each cloud bank volume.
            for (int k = -puffSpan; k <= puffSpan; k++) {
                float px = bx + k * w * 0.45f;
                float py = by + std::sin(k * 1.4f + b) * 2.6f;
                float r = w * (0.56f - 0.07f * std::fabs(k));
                skyPuff(px, py + r * 0.22f, r, shadow, alpha * 0.75f);
                skyPuff(px, py, r * 0.92f, bright, alpha);
                if (hi && s != Sky::Stormy && k == 0)
                    skyPuff(px - r * 0.2f, py - r * 0.25f, r * 0.48f, bright, alpha * 0.55f);
            }
        }
    }
    if (s == Sky::Stars) {
        for (int i = 0; i < (fxQuality == FxQuality::High ? 26 : 12); i++) {
            float sx = hash2(i, 911) * FIELD_W, sy = hash2(i, 1777) * (FIELD_H * 0.58f);
            float pulse = 0.35f + 0.65f * (0.5f + 0.5f * std::sin(time * (1.3f + hash2(i, 3) * 2.5f) + i));
            skyDisc(sx, sy, 0.8f, rgb(230, 240, 255), 0.7f * pulse);
            if (fxQuality == FxQuality::High) {
                skyGlow(sx, sy, 3.2f, rgb(150, 180, 255), 0.26f * pulse);
                if (pulse > 0.85f) {
                    float gl = 1.6f + pulse;
                    skyLine(sx - gl, sy, sx + gl, sy, rgb(215, 230, 255), 0.45f, 0.25f * pulse);
                    skyLine(sx, sy - gl, sx, sy + gl, rgb(215, 230, 255), 0.45f, 0.25f * pulse);
                }
            }
        }
        // Occasional shooting star: deterministic periodic visual, never touches game RNG.
        if (fxQuality == FxQuality::High) {
            float ph = std::fmod(time, 11.0f);
            if (ph < 0.7f) {
                float u = ph / 0.7f;
                float sx = 120.0f + u * 220.0f, sy = 24.0f + u * 76.0f;
                float a = std::sin(u * PI) * 0.75f;
                skyLine(sx - 14, sy - 5, sx, sy, rgb(230, 240, 255), 0.8f, a);
                skyDisc(sx, sy, 0.9f, rgb(255, 255, 255), a);
            }
        }
    }
    if (s == Sky::Shaded && fxQuality == FxQuality::High) {
        // Drifting aurora veils: soft translucent curtains above the distant ridges.
        for (int c = 0; c < 4; c++) {
            float base = 110.0f + c * 122.0f + 18.0f * std::sin(time * 0.35f + c);
            uint32_t ac = (c & 1) ? rgb(110, 255, 195) : rgb(150, 165, 255);
            for (int k = 0; k < 5; k++) {
                float x = base + k * 13.0f;
                float y = 40.0f + 12.0f * std::sin(time * 0.6f + k * 0.8f + c) + k * 2.0f;
                skyDisc(x, y, 11.0f, ac, 0.045f);
            }
        }
    }
    if (s == Sky::Stormy && fxQuality == FxQuality::High) {
        // Distant sheet lightning and a brief forked bolt: deterministic, purely visual.
        float ph = std::fmod(time, 9.0f);
        if (ph < 0.16f) {
            float a = (1.0f - ph / 0.16f) * 0.13f;
            rect(0, 0, FIELD_W, FIELD_H * 0.65f, rgb(190, 205, 255), a);
            float bx = 420.0f, by = 18.0f;
            for (int seg = 0; seg < 7 && by < 160.0f; seg++) {
                float nx = bx + (hash2(seg, 317) - 0.5f) * 28.0f;
                float ny = by + 18.0f + hash2(seg, 331) * 10.0f;
                skyLine(bx, by, nx, ny, rgb(225, 235, 255), 0.8f, a * 3.2f);
                if (seg == 3) skyLine(nx, ny, nx + 16.0f, ny + 22.0f, rgb(200, 220, 255), 0.5f, a * 2.0f);
                bx = nx; by = ny;
            }
        }
    }
    // Slow drifting dust motes / embers give depth to the scene (Black stays a pure void).
    if (s != Sky::Black && fxQuality == FxQuality::High) {
        uint32_t mote = (s == Sky::Sunset || s == Sky::Cavern) ? rgb(255, 175, 80) : rgb(220, 230, 255);
        for (int i = 0; i < 14; i++) {
            float mx = std::fmod(hash2(i, 41) * FIELD_W + time * (2.0f + hash2(i, 42) * 4.0f), FIELD_W);
            float my = std::fmod(hash2(i, 43) * FIELD_H - time * (1.0f + hash2(i, 44) * 2.0f) + FIELD_H, FIELD_H * 0.72f);
            skyDisc(mx, my, 0.5f, mote, 0.16f + 0.14f * std::sin(time * 2 + i));
        }
    }
}

// Renders sky + terrain shading for a logical-cell rectangle [cx0,cx1) x [cy0,cy1).
// Used for both full rebuilds and small dirty rectangles after craters.
// Precompute a smooth per-cell relief / lighting field for the high-detail terrain path.
// It is later bilinearly interpolated at framebuffer resolution, removing coarse SxS blocks
// without touching the 640x360 collision grid or terrain cell values.
void Renderer::computeCellShade(const Terrain& t, int cx0, int cy0, int cx1, int cy1) {
    cx0 = std::max(0, cx0); cy0 = std::max(0, cy0);
    cx1 = std::min(FIELD_W, cx1); cy1 = std::min(FIELD_H, cy1);
    const int mw = FIELD_W / 4 + 2;
    for (int cy = cy0; cy < cy1; cy++) {
        for (int cx = cx0; cx < cx1; cx++) {
            size_t idx = size_t(cy) * FIELD_W + cx;
            if (!t.cell[idx]) { cellShade[idx] = 0.0f; continue; }
            bool top = !t.solid(cx, cy - 1), top2 = !t.solid(cx, cy - 2);
            bool left = !t.solid(cx - 1, cy), right = !t.solid(cx + 1, cy), bot = !t.solid(cx, cy + 1);
            float f = top ? 1.24f : (top2 ? 1.08f : 1.0f);
            if (left && !top) f *= 0.93f;
            if (right && !top) f *= 0.93f;
            if (bot && cy + 1 < FIELD_H) f *= 0.86f;
            // Directional slope lighting (light from upper left).
            int solidUL = t.solid(cx - 1, cy - 1) + t.solid(cx - 2, cy - 1);
            int solidUR = t.solid(cx + 1, cy - 1) + t.solid(cx + 2, cy - 1);
            f *= 1.0f + (solidUL - solidUR) * 0.024f;
            // Natural warped soil strata + coarse relief.
            int mx = cx / 4, my = cy / 4;
            float u = cx * 0.25f - mx, v = cy * 0.25f - my;
            const float* m = macroNoise.data() + size_t(my) * mw + mx;
            float macro = (m[0] * (1 - u) + m[1] * u) * (1 - v) + (m[mw] * (1 - u) + m[mw + 1] * u) * v;
            f *= 0.97f + 0.08f * macro;
            // Crater rims, cavity shadows and broken-earth darkening (visual only).
            bool rim = top && (t.solid(cx - 2, cy) || t.solid(cx + 2, cy))
                     && !t.solid(cx - 3, cy - 1) && !t.solid(cx + 3, cy - 1);
            if (rim) f *= 1.09f;
            if (left && right && !t.solid(cx - 2, cy - 2) && !t.solid(cx + 2, cy - 2)) f *= 0.89f;
            if (!bot && (t.solid(cx, cy + 1) && (!t.solid(cx - 1, cy + 1) || !t.solid(cx + 1, cy + 1)))) f *= 0.91f;
            cellShade[idx] = f;
        }
    }
}

// Cached topmost solid row per column: after a crater/earth update only the affected
// columns are re-scanned around the previous top, so the surface-detail pass stays O(W).
void Renderer::updateSurfaceRow(const Terrain& t, int cx0, int cx1) {
    if (surfaceRow.size() != FIELD_W) surfaceRow.assign(FIELD_W, -1);
    cx0 = std::max(0, cx0); cx1 = std::min(FIELD_W, cx1);
    for (int cx = cx0; cx < cx1; cx++) {
        int y = surfaceRow[cx];
        if (y < 0) {
            for (int cy = 0; cy < FIELD_H; cy++) if (t.cell[size_t(cy) * FIELD_W + cx]) { y = cy; break; }
        } else {
            while (y > 0 && t.cell[size_t(y - 1) * FIELD_W + cx]) y--;
            while (y < FIELD_H && !t.cell[size_t(y) * FIELD_W + cx]) y++;
            if (y >= FIELD_H) y = -1;
        }
        surfaceRow[cx] = y;
    }
}

// Applies one soil texel to a base colour, then the relief factor f.
static inline uint32_t soilShade(uint32_t c, const SoilTexel& m, float f) {
    int red = cr(c), grn = cg(c), blu = cb(c);
    if (m.stone) {   // mineral grey that still carries the surrounding hue (snow, sand, rock, clay)
        const int grey = (red * 3 + grn * 4 + blu * 2) / 9 + 12, a = m.stone;
        red += (grey + 5 - red) * a / 255; grn += (grey - grn) * a / 255; blu += (grey - 7 - blu) * a / 255;
    }
    const float k = f * (1.0f + m.light / 256.0f);
    return rgb(std::clamp(int((red + m.warm) * k), 0, 255), std::clamp(int((grn + m.warm / 4) * k), 0, 255),
               std::clamp(int((blu - m.warm) * k), 0, 255));
}

void Renderer::drawTerrain(const Game& g, int cx0, int cy0, int cx1, int cy1) {
    const Terrain& t = g.terrain;
    const bool enh = mode == GfxMode::Enhanced;
    const bool hi = enh && terrainDetail == DetailQuality::High;
    uint32_t* out = px.data();
    const uint32_t* skyData = sky.data();
    cx0 = std::max(0, cx0); cy0 = std::max(0, cy0);
    cx1 = std::min(FIELD_W, cx1); cy1 = std::min(FIELD_H, cy1);
    if (cx1 <= cx0 || cy1 <= cy0) return;
    const int x0 = cx0 * S, y0 = cy0 * S, x1 = cx1 * S, y1 = cy1 * S;

    const SoilTexel* mat = enh ? soil.get(W, H, S, hi) : nullptr;   // Classic stays flat

    // The stored cells carry random per-cell noise. Averaging the solid neighbours keeps the
    // theme colours and painted earth while the soil texture provides the fine structure.
    auto soilColor = [&](int cx, int cy) {
        int red = 0, grn = 0, blu = 0, n = 0;
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -2; dx <= 2; dx++) {
                const int x = cx + dx, y = cy + dy;
                if (x < 0 || y < 0 || x >= FIELD_W || y >= FIELD_H) continue;
                const uint32_t n2 = t.cell[size_t(y) * FIELD_W + x];
                if (n2) { red += cr(n2); grn += cg(n2); blu += cb(n2); n++; }
            }
        return n ? rgb(red / n, grn / n, blu / n) : 0u;
    };

    const int tx0 = std::max(0, cx0 - 1), ty0 = std::max(0, cy0 - 1);
    const int tw = std::min(FIELD_W, cx1 + 1) - tx0, th = std::min(FIELD_H, cy1 + 1) - ty0;
    std::vector<uint32_t> tone(size_t(tw) * th);   // averaged once per cell
    for (int y = 0; y < th; y++)
        for (int x = 0; x < tw; x++) tone[size_t(y) * tw + x] = t.cell[size_t(ty0 + y) * FIELD_W + tx0 + x] ? soilColor(tx0 + x, ty0 + y) : 0u;
    auto toneAt = [&](size_t i) {
        const int x = std::clamp(int(i % FIELD_W) - tx0, 0, tw - 1), y = std::clamp(int(i / FIELD_W) - ty0, 0, th - 1);
        return tone[size_t(y) * tw + x];
    };

    if (!hi) {
        // Performance path: logical-cell shading expanded SxS (cheap on weak hardware).
        for (int y = y0; y < y1; y++) {
            int cy = y / S;
            for (int x = x0; x < x1; x++) {
                int cx = x / S;
                uint32_t c = t.cell[size_t(cy) * FIELD_W + cx];
                if (!c) {
                    uint32_t bg = skyData[size_t(y) * W + x];
                    if (enh && cy + 1 < FIELD_H && t.solid(cx, cy + 1)) {
                        float cov = 0.32f + 0.14f * ((x + y) & 1);
                        bg = mix(bg, shade(t.at(cx, cy + 1), 0.92f), cov);
                    }
                    out[size_t(y) * W + x] = bg;
                    continue;
                }
                if (enh) {
                    float f = 1.0f;
                    bool top = !t.solid(cx, cy - 1), top2 = !t.solid(cx, cy - 2);
                    bool left = !t.solid(cx - 1, cy), right = !t.solid(cx + 1, cy), bot = !t.solid(cx, cy + 1);
                    if (top) f = (y % S == 0) ? 1.26f : 1.14f;
                    else if (top2) f = 1.07f;
                    if (left && x % S == 0) f *= 0.80f;
                    if (right && x % S == S - 1) f *= 0.80f;
                    if (bot && cy + 1 < FIELD_H) f *= 0.78f;
                    c = soilShade(toneAt(size_t(cy) * FIELD_W + cx), mat[size_t(y) * W + x], f);
                }
                out[size_t(y) * W + x] = c;
            }
        }
        return;
    }

    // High-detail path: shading & tonal interpolation at framebuffer resolution (HD/FHD),
    // sub-cell grain, stones, warped strata and anti-aliased silhouette edges.
    // Only the visual representation is refined: collision cells and heights are read-only.
    computeCellShade(t, std::max(0, cx0 - 3), std::max(0, cy0 - 3), std::min(FIELD_W, cx1 + 3), std::min(FIELD_H, cy1 + 3));
    updateSurfaceRow(t, cx0, cx1);
    const uint32_t* cells = t.cell.data();
    const float* shades = cellShade.data();
    for (int y = y0; y < y1; y++) {
        float v = (y + 0.5f) / S - 0.5f;
        int cy = int(std::floor(v));
        float fv = v - cy;
        float wv0 = 1.0f - fv;
        size_t row0 = size_t(std::clamp(cy, 0, FIELD_H - 1)) * FIELD_W;
        size_t row1 = size_t(std::clamp(cy + 1, 0, FIELD_H - 1)) * FIELD_W;
        uint32_t* row = out + size_t(y) * W;
        const uint32_t* skyRow = skyData + size_t(y) * W;
        for (int x = x0; x < x1; x++) {
            float fu = colFu[x], wu0 = colWu0[x];
            size_t i00 = row0 + colX0[x], i10 = row0 + colX1[x];
            size_t i01 = row1 + colX0[x], i11 = row1 + colX1[x];
            uint32_t c00 = cells[i00] ? toneAt(i00) : 0, c10 = cells[i10] ? toneAt(i10) : 0;
            uint32_t c01 = cells[i01] ? toneAt(i01) : 0, c11 = cells[i11] ? toneAt(i11) : 0;
            float w00 = wu0 * wv0, w10 = fu * wv0, w01 = wu0 * fv, w11 = fu * fv;
            float ws = 0, fs = 0, rs = 0, gs = 0, bs = 0;
            if (c00) { ws += w00; fs += w00 * shades[i00]; rs += w00 * cr(c00); gs += w00 * cg(c00); bs += w00 * cb(c00); }
            if (c10) { ws += w10; fs += w10 * shades[i10]; rs += w10 * cr(c10); gs += w10 * cg(c10); bs += w10 * cb(c10); }
            if (c01) { ws += w01; fs += w01 * shades[i01]; rs += w01 * cr(c01); gs += w01 * cg(c01); bs += w01 * cb(c01); }
            if (c11) { ws += w11; fs += w11 * shades[i11]; rs += w11 * cr(c11); gs += w11 * cg(c11); bs += w11 * cb(c11); }
            if (ws <= 0.0001f) { row[x] = skyRow[x]; continue; }
            float f = fs / ws;
            uint32_t c = rgb(int(rs / ws), int(gs / ws), int(bs / ws));
            const SoilTexel& m = mat[size_t(y) * W + x];
            // Crater broken earth: warm dark rubble tint in shadowed cavities.
            if (f < 0.90f) c = mix(c, rgb(58, 48, 38), 0.12f);
            // Atmospheric depth: high terrain is slightly hazier/cooler.
            if (atmosphere && cy < 135) {
                float heightF = std::clamp((135.0f - cy) / 135.0f, 0.0f, 1.0f);
                c = mix(c, rgb(150, 175, 205), heightF * 0.06f);
            }
            uint32_t lit = soilShade(c, m, f);
            row[x] = (ws >= 0.999f) ? lit : mix(skyRow[x], lit, ws);
        }
    }
    // Surface detail pass (grass tufts / snow glint / pebbles).
    if (atmosphere) {
        uint32_t tuft = (t.theme[0] > t.theme[2]) ? rgb(160, 190, 90) : rgb(205, 220, 235);
        for (int cx = std::max(1, cx0); cx < std::min(FIELD_W - 1, cx1); cx++) {
            int cy = surfaceRow[cx];
            if (cy >= 1 && cy < FIELD_H - 2) {
                float h = hash2(cx, 503);
                if (h > 0.88f) {
                    float len = 0.9f + (h - 0.88f) * 13.0f;
                    line(cx, cy, cx + (h > 0.94f ? 1.0f : -0.7f), cy - len, tuft, 0.55f, 0.35f);
                }
                float st = hash2(cx, 811);
                if (st > 0.90f) {
                    float px0 = cx + (st - 0.90f) * 8.0f;
                    disc(px0, cy - 0.2f, 0.45f, rgb(70, 64, 56), 0.55f);
                    disc(px0 - 0.15f, cy - 0.4f, 0.28f, rgb(195, 188, 172), 0.65f);
                }
            }
        }
    }
}

void Renderer::buildBase(const Game& g) {
    std::copy(sky.begin(), sky.end(), px.begin());
    surfaceRow.assign(FIELD_W, -1);   // fresh terrain: full column top scan
    drawTerrain(g, 0, 0, FIELD_W, FIELD_H);
    std::copy(px.begin(), px.end(), base.begin());
    prevTerrain = g.terrain.cell;
    baseKey = uint64_t(skyKey) * 1315423911ull
            ^ (uint64_t(int(mode) + int(terrainDetail) * 4 + int(resolution) * 16 + int(fxQuality) * 64 + int(atmosphere) * 256) * 97ull);
}

void Renderer::clearTraces() { std::fill(trace.begin(), trace.end(), 0); traceCells.clear(); }

// ------------------------------------------------------------------ animated menu backdrop
void Renderer::drawBackdrop(uint32_t top, uint32_t bottom) {
    // Per-row gradient (H iterations instead of W*H).
    for (int y = 0; y < H; y++) {
        uint32_t c = mix(top, bottom, float(y) / H);
        std::fill(px.begin() + size_t(y) * W, px.begin() + size_t(y) * W + W, c);
    }
    if (atmosphere && mode == GfxMode::Enhanced) {
        // Glowing horizon sun with a soft outer corona.
        float sx = W * 0.74f, sy = H * 0.58f;
        glow(sx, sy, H * 0.30f, mix(bottom, rgb(255, 210, 120), 0.6f), 0.35f);
        ring(sx, sy, H * 0.095f, mix(bottom, rgb(255, 225, 160), 0.7f), 1.0f, 0.18f);
        disc(sx, sy, H * 0.065f, mix(rgb(255, 245, 210), bottom, 0.25f), 0.85f);
        // Drifting two-tone clouds (shadow belly + warm sunlit crest).
        uint32_t lit = mix(bottom, rgb(255, 225, 195), 0.48f);
        uint32_t shd = mix(bottom, rgb(35, 28, 55), 0.45f);
        for (int b = 0; b < 3; b++) {
            float bx = std::fmod(time * (2.5f + b) + b * 211.0f, FIELD_W + 160.0f) - 80.0f;
            float by = 48.0f + b * 36.0f;
            for (int k = -1; k <= 1; k++) {
                float cx = bx + k * (22 + b * 4), cy = by + std::sin(k + b) * 2.5f;
                float r = 20 - std::fabs(k) * 3;
                disc(cx, cy + r * 0.22f, r, shd, 0.09f);
                disc(cx, cy, r * 0.90f, lit, 0.11f);
            }
        }
        // Floating sparks.
        for (int i = 0; i < 18; i++) {
            float ex = std::fmod(hash2(i, 17) * FIELD_W + time * (3.0f + hash2(i, 19) * 6.0f), FIELD_W);
            float ey = FIELD_H - std::fmod(hash2(i, 23) * FIELD_H + time * (5.0f + hash2(i, 29) * 8.0f), FIELD_H * 0.85f);
            disc(ex, ey, 0.6f, rgb(255, 190, 110), 0.25f + 0.2f * std::sin(time * 3 + i));
        }
    }
    // Warm horizon haze ties the sun, ridges and foreground together.
    if (atmosphere && mode == GfxMode::Enhanced) {
        uint32_t hazeCol = mix(bottom, rgb(255, 220, 175), 0.55f);
        for (int i = 0; i < 6; i++)
            rect(0, H * 0.62f + i * 4.0f, FIELD_W, 4.0f, hazeCol, 0.045f * (6 - i));
    }

    // Layered parallax ridges.
    for (int layer = 0; layer < 3; layer++) {
        uint32_t col = mix(bottom, rgb(10, 18, 18), 0.35f + layer * 0.22f);
        uint32_t rim = mix(col, top, 0.20f);
        for (int x = 0; x < W; x++) {
            float u = float(x) / S;
            float h = FIELD_H * (0.72f + layer * 0.08f)
                    + 18 * std::sin(u * 0.012f * (layer + 1) + time * 0.1f * (layer + 1))
                    + 9 * std::sin(u * 0.037f + layer * 2);
            int y0 = std::max(0, int(h * S));
            if (y0 >= H) continue;
            uint32_t* colPtr = px.data() + size_t(y0) * W + x;
            for (int y = y0; y < H; y++) { *colPtr = col; colPtr += W; }
            if (mode == GfxMode::Enhanced) blendPx(x, y0, rim, 0.35f);
        }
    }
    // Soft vignette at screen edges for a modern framed look.
    if (atmosphere && mode == GfxMode::Enhanced) {
        for (int i = 0; i < 10; i++) {
            float a = 0.025f * (10 - i);
            rect(0, i, FIELD_W, 0.5f, rgb(0, 0, 0), a);
            rect(0, FIELD_H - 1 - i, FIELD_W, 0.5f, rgb(0, 0, 0), a);
        }
    }
}

// ------------------------------------------------------------------ tanks
// Visual-only tank scale: 2.5x smaller than the previous artwork. All tank classes,
// barrels, shields, chutes and tank-attached effects share this single factor so
// proportions are preserved. Physics coordinates, turret pivot, muzzle, hitboxes and
// aiming/ballistics are untouched (they live in src/core and are read-only here).
static constexpr float kTankVisualScale = 0.4f;

// Visual-only firing feedback: detect newly spawned projectiles from read-only Game state
// and drive a short muzzle-flash / recoil / smoke timer. Never writes to Game.
void Renderer::updateShotFx(const Game& g, float dt) {
    if (shotFlash.size() != g.tanks.size()) {
        shotFlash.assign(g.tanks.size(), 0.0f);
        prevProjCount = g.projs.size();
    }
    for (float& f : shotFlash) f = std::max(0.0f, f - dt);
    bool newShot = g.projs.size() > prevProjCount;
    prevProjCount = g.projs.size();
    if (!newShot) return;
    for (size_t i = 0; i < g.tanks.size(); i++) {
        const Tank& t = g.tanks[i];
        if (!t.alive) continue;
        Vec2 mz = g.muzzle(int(i), t.angle);
        for (const Proj& p : g.projs) {
            if (p.life < 0 || p.owner != int(i) || p.child) continue;
            if (std::hypot(p.x - mz.x, p.y - mz.y) <= 26.0f) {
                shotFlash[i] = 0.22f;
                break;
            }
        }
    }
}

void Renderer::drawTank(const Game& g, int i) {
    const Tank& t = g.tanks[i];
    const Player& p = g.players[i];
    if (!t.alive) return;
    uint32_t col = p.color;
    if (t.flash > 0) col = mix(col, rgb(255, 255, 255), std::min(1.0f, t.flash * 3));
    uint32_t dark = shade(col, 0.48f), light = shade(col, 1.32f), mid = shade(col, 0.84f);
    uint32_t bright = shade(col, 1.48f);
    uint32_t contour = rgb(18, 20, 26);   // crisp dark rim keeps silhouettes legible on sand/snow
    const float x = t.x, y = t.y, k = kTankVisualScale * t.scale;
    auto vx = [&](float dx) { return x + dx * k; };
    auto vy = [&](float dy) { return y + dy * k; };
    auto vs = [&](float v) { return v * k; };
    auto vw = [&](float thick) { return std::max(0.45f, thick * k); };
    bool enh = mode == GfxMode::Enhanced;
    bool hi = enh && tankDetail == DetailQuality::High;
    int icon = p.icon;
    float sf = (i < int(shotFlash.size())) ? shotFlash[i] : 0.0f;
    float q = sf / 0.22f;                 // 0..1 firing recoil / flash phase
    float a = t.angle * PI / 180.0f;
    float ca = std::cos(a), sa = std::sin(a);
    float recoil = vs(2.0f) * q;          // visual-only barrel recoil along aim axis
    float tx = vx(0) - ca * recoil * 0.45f, ty = vy(-7) + sa * recoil * 0.45f;

    // Contact shadow: compact and grounded, dark enough to separate the hull from light soil.
    if (enh) {
        disc(x, vy(-0.3f), vs(hi ? 8.2f : 7.0f), rgb(0, 0, 0), 0.30f);
        rect(vx(-7.5f), vy(-0.6f), vs(15), vs(1.4f), rgb(0, 0, 0), 0.38f);
    }

    // Barrel(s): drawn behind the turret dome, exact aiming angle, uniformly scaled.
    float blen = (icon == 1 || icon == 9) ? 12.0f
               : (icon == 2 || icon == 6) ? 8.5f
               : (icon == 3) ? 7.0f : 10.5f;
    int nbar = icon == 9 ? 3 : 1;
    for (int b = 0; b < nbar; b++) {
        float aa = a + (nbar == 3 ? (b - 1) * 0.11f : 0);
        float c = std::cos(aa), s = std::sin(aa);
        float bx = tx + c * vs(blen), by = ty - s * vs(blen);
        float sx = tx + c * vs(2.2f), sy = ty - s * vs(2.2f);
        // Dark outer casing gives a hard readable edge against any terrain colour.
        line(sx, sy, bx, by, contour, vw(icon == 3 ? 4.0f : 3.2f), 0.92f);
        line(sx, sy, bx, by, dark, vw(icon == 3 ? 3.2f : 2.6f), 0.95f);
        line(sx, sy, bx, by, light, vw(hi ? 1.9f : 1.5f));
        if (enh) {
            // top-left metallic specular edge
            line(sx + s * vs(0.55f), sy + c * vs(0.55f),
                 bx + s * vs(0.55f), by + c * vs(0.55f), rgb(255, 255, 255), vw(0.6f), 0.42f);
            // recoil collar + muzzle brake with a dark bore
            float cx = tx + c * vs(3.6f), cy = ty - s * vs(3.6f);
            disc(cx, cy, vs(1.6f), contour, 0.9f);
            disc(cx, cy, vs(1.1f), shade(dark, 0.85f), 0.95f);
            rect(bx - vs(1.1f), by - vs(1.1f), vs(2.2f), vs(2.2f), contour, 0.9f);
            rect(bx - vs(0.85f), by - vs(0.85f), vs(1.7f), vs(1.7f), bright, 0.95f);
            disc(bx, by, vs(0.45f), contour, 0.9f);
        }
    }

    if (icon >= 8) {   // fixed emplacement / heavy triple turret base: no treads
        float hw = (icon == 9) ? 9.0f : 8.0f;
        rect(vx(-hw), vy(-6.2f), vs(hw * 2), vs(6.2f), dark);
        rect(vx(-hw + 1.5f), vy(-8.4f), vs((hw - 1.5f) * 2), vs(3.0f), col);
        rect(vx(-3.5f), vy(-9.6f), vs(7), vs(1.6f), light);
        if (enh) {
            frame(vx(-hw), vy(-6.2f), vs(hw * 2), vs(6.2f), contour, 0.95f);
            frame(vx(-hw + 1.5f), vy(-8.4f), vs((hw - 1.5f) * 2), vs(3.0f), contour, 0.7f);
            rect(vx(-hw + 1), vy(-5.8f), vs((hw - 1) * 2), vs(1.1f), rgb(255, 255, 255), 0.22f);
            // concrete ribs / sandbag wings and bolt rivets
            for (int bx = -6; bx <= 6; bx += 4) {
                rect(vx(bx - 1.3f), vy(-5.2f), vs(2.6f), vs(4.4f), shade(dark, 0.8f), 0.75f);
                rect(vx(bx - 0.45f), vy(-5.2f), vs(0.9f), vs(4.4f), rgb(255, 255, 255), 0.16f);
            }
            if (icon == 8) for (int s = -1; s <= 1; s += 2) {
                disc(vx(s * 9.2f), vy(-2.2f), vs(1.9f), mid, 0.95f);
                disc(vx(s * 9.2f), vy(-2.2f), vs(1.9f), contour, 0.55f);
            } else {
                // reinforced triple-turret collar
                rect(vx(-5.5f), vy(-9.2f), vs(11), vs(1.2f), shade(dark, 0.65f), 0.9f);
            }
            if (hi) for (int bx = -6; bx <= 6; bx += 3) disc(vx(bx), vy(-7.2f), vs(0.55f), rgb(220, 220, 210), 0.7f);
        }
    } else if (icon >= 5) {   // wheeled armoured cars (distinct 4x4 / 6x6 / 8x8 hulls)
        float hw = (icon == 6) ? 6.0f : 7.0f;
        float hh = (icon == 6) ? 4.0f : 4.4f;
        rect(vx(-hw), vy(-6.0f), vs(hw * 2), vs(hh), col);
        if (icon == 7) rect(vx(-5.5f), vy(-8.8f), vs(11), vs(3.0f), light);
        else rect(vx(-4.6f), vy(-8.0f), vs(9.2f), vs(2.3f), light);
        if (enh) {
            frame(vx(-hw), vy(-6.0f), vs(hw * 2), vs(hh), contour, 0.92f);
            rect(vx(-hw + 0.6f), vy(-5.6f), vs((hw - 0.6f) * 2), vs(1.0f), rgb(255, 255, 255), 0.25f);
            rect(vx(-hw + 0.8f), vy(-4.5f), vs((hw - 0.8f) * 2), vs(0.8f), shade(dark, 0.7f), 0.45f);
            // sloped visor + side stripe
            line(vx(hw - 4), vy(-7.8f), vx(hw - 2), vy(-6.0f), contour, vw(1.2f), 0.9f);
            line(vx(-hw + 2), vy(-4.4f), vx(hw - 2), vy(-4.4f), bright, vw(0.7f), 0.6f);
            if (icon == 6) {   // scout roll bar + roof rack
                line(vx(-4), vy(-8.0f), vx(-3.2f), vy(-10.6f), contour, vw(0.9f), 0.9f);
                line(vx(3.2f), vy(-10.6f), vx(-3.2f), vy(-10.6f), contour, vw(0.9f), 0.9f);
                line(vx(3.2f), vy(-10.6f), vx(4), vy(-8.0f), contour, vw(0.9f), 0.9f);
            } else if (icon == 7) {   // heavy side armor ribs
                for (int rx = -4; rx <= 4; rx += 4) rect(vx(rx - 0.5f), vy(-5.4f), vs(1.0f), vs(3.2f), shade(dark, 0.75f), 0.7f);
            }
        }
        static constexpr float wheelsScout[] = { -4.2f, 4.2f };
        static constexpr float wheelsHeavy[] = { -5.6f, -1.9f, 1.9f, 5.6f };
        static constexpr float wheelsMedium[] = { -5.0f, 0.0f, 5.0f };
        const float* wheels = (icon == 6) ? wheelsScout
                            : (icon == 7) ? wheelsHeavy : wheelsMedium;
        int nw = (icon == 6) ? 2 : (icon == 7) ? 4 : 3;
        float wr = (icon == 6) ? 2.5f : (icon == 7) ? 2.0f : 2.2f;
        for (int wi = 0; wi < nw; wi++) {
            float wx = wheels[wi];
            disc(vx(wx), vy(-1.5f), vs(wr + 0.35f), contour, 0.95f);
            disc(vx(wx), vy(-1.5f), vs(wr), rgb(56, 59, 66), 0.98f);
            disc(vx(wx), vy(-1.5f), vs(wr * 0.55f), rgb(105, 110, 120), 0.95f);
            disc(vx(wx), vy(-1.5f), vs(wr * 0.26f), rgb(190, 195, 205), 0.9f);
        }
    } else {   // tracked tanks: tread belt, road wheels, sloped hull, per-icon armor
        float belt = (icon == 1 || icon == 4) ? 16.0f : 15.0f;
        float trackH = (icon == 1 || icon == 4) ? 3.8f : 3.4f;
        rect(vx(-belt * 0.5f), vy(-3.2f), vs(belt), vs(trackH), contour);
        rect(vx(-belt * 0.5f + 0.4f), vy(-2.9f), vs(belt - 0.8f), vs(trackH - 0.8f), rgb(38, 41, 48));
        rect(vx(-6.5f), vy(-6.2f), vs(13), vs(3.4f), col);
        rect(vx(-4.5f), vy(-8.2f), vs(9), vs(2.6f), light);
        if (enh) {
            // crisp tread links
            for (int kx = -6; kx <= 6; kx += 3) rect(vx(kx), vy(-3.0f), vs(1.3f), vs(trackH - 0.5f), shade(dark, 0.55f), 0.95f);
            // hull top bevel, glacis and side skirt
            rect(vx(-5.8f), vy(-5.8f), vs(11.6f), vs(1.0f), rgb(255, 255, 255), 0.28f);
            rect(vx(-6.0f), vy(-4.2f), vs(12.0f), vs(0.8f), shade(dark, 0.6f), 0.45f);
            line(vx(6.5f), vy(-6.0f), vx(7.6f), vy(-3.6f), bright, vw(1.1f), 0.8f);
            // road wheels and drive sprockets
            for (int kx = -5; kx <= 5; kx += 2) {
                disc(vx(kx), vy(-1.5f), vs(0.85f), rgb(64, 68, 76), 0.98f);
                disc(vx(kx), vy(-1.5f), vs(0.35f), rgb(165, 170, 180), 0.9f);
            }
            disc(vx(-belt * 0.5f + 0.9f), vy(-1.6f), vs(1.1f), rgb(72, 76, 84), 0.98f);
            disc(vx(belt * 0.5f - 0.9f), vy(-1.6f), vs(1.1f), rgb(72, 76, 84), 0.98f);
            // per-icon structural details (all inside the 0.4 visual envelope)
            if (icon == 1) {   // heavy MBT: thickened bow glacis + twin rear exhausts
                rect(vx(4.6f), vy(-6.3f), vs(2.2f), vs(3.3f), mid, 0.95f);
                rect(vx(-7.8f), vy(-5.4f), vs(1.2f), vs(1.2f), rgb(50, 52, 58), 0.95f);
                rect(vx(-7.8f), vy(-3.9f), vs(1.2f), vs(1.2f), rgb(50, 52, 58), 0.95f);
            } else if (icon == 2) {   // scout: compact rear equipment box + tall whip antenna
                rect(vx(-7.6f), vy(-7.2f), vs(3.0f), vs(1.6f), mid, 0.95f);
                line(vx(-3.2f), vy(-8.2f), vx(-4.2f), vy(-15.0f), rgb(180, 185, 195), vw(0.6f), 0.85f);
            } else if (icon == 3) {   // rocket tank: raised launcher pod with 3 tubes
                rect(vx(-4.2f), vy(-11.2f), vs(6.2f), vs(2.8f), contour, 0.95f);
                rect(vx(-3.8f), vy(-10.9f), vs(5.4f), vs(2.2f), mid, 0.98f);
                for (int rx = -3; rx <= 1; rx += 2) disc(vx(rx), vy(-9.8f), vs(0.6f), contour, 0.85f);
            } else if (icon == 4) {   // armored: side skirts + twin commander cupolas
                rect(vx(-7.8f), vy(-4.2f), vs(15.6f), vs(1.4f), mid, 0.95f);
                rect(vx(-7.8f), vy(-4.2f), vs(15.6f), vs(0.45f), bright, 0.5f);
                disc(vx(-2.4f), vy(-8.9f), vs(1.0f), shade(dark, 0.8f), 0.95f);
                disc(vx(2.4f), vy(-8.9f), vs(1.0f), shade(dark, 0.8f), 0.95f);
            } else {   // icon 0: commander hatch + antenna + armor rivets
                rect(vx(-1.4f), vy(-9.0f), vs(2.8f), vs(1.0f), shade(dark, 0.7f), 0.95f);
                line(vx(-3.2f), vy(-8.2f), vx(-3.9f), vy(-14.0f), rgb(175, 180, 190), vw(0.6f), 0.85f);
            }
            if (hi) for (int bx = -5; bx <= 5; bx += 2) disc(vx(bx), vy(-5.0f), vs(0.45f), shade(bright, 1.05f), 0.75f);
        }
        frame(vx(-belt * 0.5f), vy(-3.2f), vs(belt), vs(trackH), contour, 0.9f);
        frame(vx(-6.5f), vy(-6.2f), vs(13), vs(3.4f), contour, 0.8f);
    }
    // turret dome: high-contrast rim + top-left specular, recoil-coupled to barrel
    disc(tx, ty + vs(0.5f), vs(3.1f), contour, 0.9f);
    disc(tx, ty + vs(0.5f), vs(2.7f), col);
    if (enh) {
        ring(tx, ty + vs(0.5f), vs(3.0f), shade(dark, 0.72f), vw(0.9f), 0.9f);
        disc(tx - vs(0.9f), ty - vs(0.4f), vs(0.9f), rgb(255, 255, 255), 0.42f);
        disc(tx + vs(1.0f), ty + vs(1.1f), vs(0.55f), shade(dark, 0.8f), 0.55f);
    }
    // shield bubble with animated energy shimmer (scaled with the tank)
    if (t.shieldEnergy > 0) {
        float f = t.shieldEnergy / std::max(1, shieldStrength(t.shieldType));
        uint32_t sc = t.shieldType == FORCE_SHIELD ? rgb(120, 255, 160) : t.shieldType == HEAVY_SHIELD ? rgb(255, 220, 90) : t.shieldType == SUPER_MAG ? rgb(255, 120, 255) : t.shieldType == MAG_DEFLECTOR ? rgb(255, 160, 80) : rgb(100, 170, 255);
        float pulse = 0.92f + 0.08f * std::sin(time * 5 + i);
        float sr = vs(13 * pulse);
        float sy = vy(-5);
        if (enh) disc(x, sy, sr, sc, 0.12f + 0.14f * f);
        ring(x, sy, sr, sc, vw(1.3f), 0.62f + 0.38f * f);
        if (enh) {
            ring(x, sy, vs(14.4f * pulse), sc, vw(0.7f), 0.22f + 0.20f * f);
            ring(x, sy, vs(11.4f * pulse), rgb(255, 255, 255), vw(0.55f), 0.12f + 0.12f * f);
            // rotating energy arcs: larger than sub-pixel so they survive the 0.4 scale
            if (hi) {
                float ang = time * 1.8f + i;
                for (int ka = 0; ka < 3; ka++) {
                    float a0 = ang + ka * 2.094f;
                    ring(x + std::cos(a0) * sr, sy + std::sin(a0) * sr, vs(1.7f), rgb(255, 255, 255), vw(0.7f), 0.45f * f);
                }
            }
        }
    }
    if (t.chuteOpen) {
        float sway = std::sin(time * 2.5f + i) * vs(1.2f);
        float cy = vy(-22);
        disc(x + sway, cy, vs(9), rgb(235, 238, 244), 0.95f);
        ring(x + sway, cy, vs(9), rgb(140, 145, 158), vw(0.8f), 0.8f);
        // canopy panels (segmented so the small parachute reads as a dome, not a blob)
        disc(x + sway - vs(3.5f), cy - vs(1.8f), vs(4.2f), rgb(255, 255, 255), 0.45f);
        disc(x + sway + vs(4.0f), cy - vs(1.0f), vs(3.4f), rgb(185, 192, 205), 0.45f);
        line(vx(-8) + sway, cy, vx(-3), vy(-8), rgb(205, 205, 210), vw(1.1f));
        line(vx(8) + sway, cy, vx(3), vy(-8), rgb(205, 205, 210), vw(1.1f));
        if (enh) {
            line(x + sway, cy - vs(2), x, vy(-8), rgb(225, 225, 230), vw(0.9f), 0.7f);
            line(vx(-4) + sway, cy, vx(-1.5f), vy(-8), rgb(215, 215, 220), vw(0.75f), 0.6f);
            line(vx(4) + sway, cy, vx(1.5f), vy(-8), rgb(215, 215, 220), vw(0.75f), 0.6f);
        }
    }
    // Firing flash, sparks and smoke at the true shot origin (visual only).
    if (sf > 0) {
        Vec2 mz = g.muzzle(i, t.angle);
        if (enh) glow(mz.x, mz.y, (4.0f + 6.0f * q) * t.scale, rgb(255, 205, 115), 0.55f * q);
        for (int r = 0; r < 4; r++) {
            float ra = a + (r - 1.5f) * 0.62f;
            line(mz.x, mz.y, mz.x + std::cos(ra) * (1.8f + 4.5f * q),
                 mz.y - std::sin(ra) * (1.8f + 4.5f * q), rgb(255, 175, 65), vw(1.0f), 0.75f * q);
        }
        disc(mz.x, mz.y, vs(2.2f) + 1.6f * q, rgb(255, 250, 210), 0.85f * q);
        for (int s = 0; s < 3; s++) {
            disc(mz.x + ca * (2.0f + s * 2.2f) - sa * (s - 1) * 1.4f,
                 mz.y - sa * (2.0f + s * 2.2f) - (1.0f - q) * 3.0f,
                 0.8f + 1.3f * q, rgb(185, 185, 190), 0.26f * q);
        }
    }
    // Damage hit glint (only when t.flash > 0, set by the read-only simulation).
    if (t.flash > 0 && enh) {
        float fa = std::min(1.0f, t.flash * 3.0f);
        glow(x, vy(-5), 5.0f, rgb(255, 190, 120), 0.35f * fa);
        disc(x + vs(2), vy(-7), 0.9f, rgb(255, 245, 210), 0.7f * fa);
    }
    // sleek HP bar with outline and sheen (kept legible at the smaller scale)
    float w = vs(16), f = std::clamp(t.hp / 100.0f, 0.0f, 1.0f);
    float bx = x - w * 0.5f, by = y + vs(1.6f);
    roundRect(bx - vs(0.6f), by - vs(0.4f), w + vs(1.2f), vs(3.2f), vs(0.8f), rgb(0, 0, 0), 0.82f);
    rect(bx, by, w, vs(2.0f), rgb(35, 38, 48), 0.95f);
    rect(bx, by, w * f, vs(2.0f), f > 0.5f ? rgb(80, 235, 110) : f > 0.25f ? rgb(245, 215, 70) : rgb(245, 75, 65));
    if (enh) rect(bx, by, w * f, vs(0.6f), rgb(255, 255, 255), 0.25f);

    // Muzzle direction / origin guide: physics fires from Game::muzzle(i, angle)
    // (unchanged), so a short connector from the scaled barrel to the true origin and
    // a dotted sight line make the shot origin readable. Purely visual, read-only.
    // Computer players only: on a human's tank it read as an unwanted continuation of the barrel.
    if (enh && int(i) == g.current && g.state == State::Aiming && p.ai != AiType::Human) {
        Vec2 mz = g.muzzle(i, t.angle);
        float tipx = tx + ca * vs(blen), tipy = ty - sa * vs(blen);
        dashLine(tipx, tipy, mz.x, mz.y, mix(p.color, rgb(255, 255, 255), 0.35f), 1.0f, 0.28f);
        ring(mz.x, mz.y, 1.1f, p.color, 0.5f, 0.65f);
        for (int d = 1; d <= 3; d++) {
            float dist = 2.2f + d * 2.2f;
            disc(mz.x + ca * dist, mz.y - sa * dist, 0.35f, p.color, 0.45f - d * 0.10f);
        }
    }

}

// ------------------------------------------------------------------ projectiles & fluids
void Renderer::drawProjectiles(const Game& g) {
    bool enh = mode == GfxMode::Enhanced;
    int fx = int(fxQuality);
    for (const Proj& p : g.projs) {
        if (p.life < 0) continue;
        // persistent trace layer
        if (g.set.tracePaths || p.item == SMOKE_TRACER) {
            int ix = int(p.x), iy = int(p.y);
            if (ix >= 0 && iy >= 0 && ix < FIELD_W && iy < FIELD_H) {
                size_t ti = size_t(iy) * FIELD_W + ix;
                if (!trace[ti] && p.color) traceCells.push_back(int(ti));
                trace[ti] = p.color;
            }
        }
        // Tapered projectile trail: hot luminous core near the warhead fading into a smoke wake.
        // Entirely visual: p.trail and p.vx/p.vy are read but never modified.
        WKind kind = item(p.item).kind;
        if (p.trail.size() > 1) {
            size_t n = p.trail.size(), from = n > 18 ? n - 18 : 0;
            uint32_t smokeCol = (kind == WKind::Napalm) ? rgb(115, 95, 88)
                              : (p.item == SMOKE_TRACER) ? rgb(200, 200, 205) : rgb(155, 160, 170);
            for (size_t k = from + 1; k < n; k++) {
                float u = float(k - from) / float(n - from);
                float a = 0.08f + 0.58f * u;
                float thick = enh ? (0.45f + 1.05f * u) : 1.0f;
                uint32_t tc = (p.item == SMOKE_TRACER) ? mix(p.color, rgb(190, 190, 195), 0.45f) : p.color;
                line(p.trail[k - 1].x, p.trail[k - 1].y, p.trail[k].x, p.trail[k].y, tc, thick, a);
                if (enh && fx > 0 && u > 0.80f)
                    line(p.trail[k - 1].x, p.trail[k - 1].y, p.trail[k].x, p.trail[k].y,
                         mix(tc, rgb(255, 255, 245), 0.55f), 0.45f, (u - 0.80f) * 1.6f);
                if (enh && fx > 0 && (k & 1) == 0 && u > 0.25f)
                    disc(p.trail[k].x, p.trail[k].y, 0.6f + 1.3f * (1 - u), smokeCol, 0.09f * u);
            }
        }
        if (g.set.bombIcon == BombIcon::Invisible) continue;
        float r = g.set.bombIcon == BombIcon::Big ? 1.9f : 1.0f;
        if (p.mode == PMode::Rolling) r = 3.2f;
        if (p.mode == PMode::Digging || p.mode == PMode::Sandhog) {
            if (enh && fx > 0) glow(p.x, p.y, 6, rgb(255, 180, 60), 0.40f);
            disc(p.x, p.y, 2.0f, rgb(255, 175, 55));
            disc(p.x, p.y, 1.0f, rgb(255, 245, 190));
            continue;
        }
        // Weapon-type visual hint (colour/shape only).
        uint32_t core = rgb(255, 255, 255);
        if (kind == WKind::Napalm) core = rgb(255, 165, 75);
        else if (kind == WKind::DirtBall || kind == WKind::LiquidDirt) core = rgb(190, 150, 100);
        else if (kind == WKind::RiotBomb) core = rgb(210, 215, 220);
        else if (kind == WKind::Roller) core = rgb(255, 220, 120);
        bool rocket = (kind == WKind::Missile || kind == WKind::Mirv || p.item == BABY_NUKE || p.item == NUKE);
        float vlen = std::hypot(p.vx, p.vy);
        if (enh && fx > 0) {
            glow(p.x, p.y, kind == WKind::Napalm ? 8 : 6, p.color, kind == WKind::Napalm ? 0.60f : 0.42f);
            // Rocket motor plume: flickering flame + drifting exhaust puff, aligned with velocity.
            if (rocket && vlen > 1.0f) {
                float ux = p.vx / vlen, uy = p.vy / vlen;
                float flick = 0.65f + 0.35f * std::sin(time * 42 + p.x * 0.3f);
                float ex = p.x - ux * (2.6f + flick * 2.2f), ey = p.y - uy * (2.6f + flick * 2.2f);
                line(p.x - ux * 1.2f, p.y - uy * 1.2f, ex, ey, rgb(255, 140, 45), 1.5f, 0.65f * flick);
                disc(ex, ey, 0.8f + flick * 0.7f, rgb(255, 245, 180), 0.75f * flick);
                if (fx == 2) disc(ex - ux * 3.0f, ey - uy * 3.0f - 0.8f, 1.5f + flick, rgb(150, 150, 160), 0.12f);
            }
        }
        disc(p.x, p.y, r, core);
        if (enh && g.set.bombIcon == BombIcon::Big) {
            ring(p.x, p.y, r + 1.0f, p.color, 0.7f, 0.55f);
            if (rocket && vlen > 1.0f) {
                float ux = p.vx / vlen, uy = p.vy / vlen;
                line(p.x - ux * 2, p.y - uy * 2, p.x - ux * 4 - uy * 2, p.y - uy * 4 + ux * 2, p.color, 0.8f, 0.8f);
                line(p.x - ux * 2, p.y - uy * 2, p.x - ux * 4 + uy * 2, p.y - uy * 4 - ux * 2, p.color, 0.8f, 0.8f);
                // nose highlight toward travel direction
                disc(p.x + ux * r * 0.55f, p.y + uy * r * 0.55f, r * 0.35f, rgb(255, 255, 255), 0.65f);
            }
        }
    }
    for (const Fluid& f : g.fluids) {
        if (f.napalm) {
            float fl = 0.6f + 0.4f * std::sin(time * 30 + f.x * 0.7f + f.age * 0.05f);
            uint32_t hot = mix(rgb(255, 55, 10), rgb(255, 230, 90), fl);
            if (enh && fx > 0) {
                glow(f.x, f.y, 7, rgb(255, 100, 20), 0.38f);
                // layered flame tongues
                line(f.x, f.y, f.x + std::sin(time * 18 + f.x) * 0.9f, f.y - 2.4f - fl * 1.8f, rgb(255, 180, 60), 1.6f, 0.55f);
                line(f.x, f.y, f.x + std::sin(time * 18 + f.x) * 0.5f, f.y - 1.8f - fl * 1.2f, rgb(255, 240, 150), 0.8f, 0.75f);
                if (fxQuality == FxQuality::High) {
                    disc(f.x, f.y - 3.0f - fl, 2.0f, rgb(70, 65, 65), 0.14f);
                    disc(f.x + std::sin(time * 6 + f.x) * 0.8f, f.y - 4.5f - fl * 1.4f, 1.4f, rgb(95, 90, 88), 0.09f);
                }
            }
            disc(f.x, f.y, 1.8f, hot);
        } else {
            // Liquid dirt blob / mud droplet with wet highlight.
            disc(f.x, f.y, f.resting ? 1.5f : 1.2f, f.color);
            if (enh) disc(f.x - 0.3f, f.y - 0.4f, 0.5f, shade(f.color, 1.35f), 0.40f);
        }
    }
}

// ------------------------------------------------------------------ explosions, smoke, debris & effects
void Renderer::drawEffects(const Game& g) {
    bool enh = mode == GfxMode::Enhanced;
    int fx = int(fxQuality);
    // Debris particles: rendered as tumbling shaded chunks with motion streaks (physics untouched).
    for (const Particle& p : g.particles) {
        float a = std::clamp(p.life / std::max(0.001f, p.max), 0.0f, 1.0f);
        float vis = enh ? a : (a > 0.2f ? 1.0f : 0.0f);
        if (vis <= 0) continue;
        float rad = p.size * 0.6f;
        if (enh && fx > 0) {
            float spin = std::atan2(p.vy, p.vx) + (1 - a) * 6.0f;
            float ex = std::cos(spin) * rad, ey = std::sin(spin) * rad;
            line(p.x - ex, p.y - ey, p.x + ex, p.y + ey, shade(p.color, 0.65f), rad * 0.9f, vis * 0.65f);
            disc(p.x, p.y, rad * 0.85f, p.color, vis);
            disc(p.x - rad * 0.25f, p.y - rad * 0.25f, rad * 0.35f, shade(p.color, 1.35f), vis * 0.55f);
        } else disc(p.x, p.y, rad, p.color, vis);
    }
    for (const Effect& e : g.effects) {
        float k = std::clamp(e.age / std::max(0.001f, e.life), 0.0f, 1.0f);
        switch (e.type) {
        case Effect::Explosion: {
            // e.r carries radius; e.x2 carries visual style tag (0 normal, 1 small, 2 large/special).
            int style = int(e.x2 + 0.5f);
            float rk = k < 0.22f ? k / 0.22f : 1.0f;
            float r = e.r * (0.28f + 0.72f * rk);
            float a = std::clamp(1.0f - k, 0.0f, 1.0f);
            uint32_t outer = (style == 1) ? rgb(255, 140, 40) : (style == 2 ? rgb(255, 85, 18) : rgb(255, 100, 25));
            uint32_t mid = (style == 2) ? rgb(255, 225, 95) : rgb(255, 200, 70);
            uint32_t hot = (style == 2) ? rgb(255, 255, 245) : rgb(255, 255, 220);
            if (!enh || fx == 0) {
                if (k < 0.85f) {
                    disc(e.x, e.y, r, rgb(200, 40, 0), a);
                    disc(e.x, e.y, r * 0.7f, rgb(255, 160, 0), a);
                    disc(e.x, e.y, r * 0.35f, rgb(255, 255, 120), a);
                }
                break;
            }
            // Phase 1: blinding detonation flash, radial bloom and light rays.
            float flash = std::clamp(1.0f - k / 0.16f, 0.0f, 1.0f);
            float glowStr = (style == 2 ? 1.05f : (style == 1 ? 0.50f : 0.78f)) * a;
            glow(e.x, e.y, r * (style == 2 ? 2.6f : 2.1f), outer, glowStr);
            if (flash > 0) {
                glow(e.x, e.y, r * 3.2f, rgb(255, 245, 210), 0.55f * flash);
                if (fx == 2) {
                    for (int n = 0; n < 8; n++) {
                        float ang = n * (PI / 4.0f) + hash2(int(e.x), n * 13) * 0.35f;
                        float len = r * (1.4f + 0.9f * hash2(int(e.y), n * 29));
                        line(e.x + std::cos(ang) * r * 0.45f, e.y + std::sin(ang) * r * 0.45f,
                             e.x + std::cos(ang) * len, e.y + std::sin(ang) * len,
                             rgb(255, 240, 185), 0.8f, 0.32f * flash);
                    }
                }
            }
            // Phase 2: turbulent fireball cooling from white-hot to ember red.
            int lobes = fx == 1 ? 4 : 7;
            float turb = 0.35f + 0.65f * k;
            uint32_t fire = mix(mix(hot, mid, std::clamp(k * 2.4f, 0.0f, 1.0f)), outer, std::clamp((k - 0.35f) * 1.5f, 0.0f, 1.0f));
            for (int n = 0; n < lobes; n++) {
                float h1 = hash2(int(e.x * 3) + n * 17, int(e.y * 3) + n * 31);
                float h2 = hash2(int(e.x * 3) + n * 53, int(e.y * 3) + n * 11);
                float ang = h1 * 2 * PI + k * (n & 1 ? 0.3f : -0.3f);
                float dist = r * (0.20f + 0.42f * h2) * turb;
                float lr = r * (0.30f + 0.25f * h1) * (1.0f - 0.35f * k);
                disc(e.x + std::cos(ang) * dist, e.y + std::sin(ang) * dist, lr, mix(fire, outer, 0.35f), 0.55f * a);
            }
            disc(e.x, e.y, r * (0.95f - 0.25f * k), outer, 0.82f * a);
            disc(e.x, e.y, r * (0.68f - 0.22f * k), fire, 0.90f * a);
            if (k < 0.72f) disc(e.x, e.y, r * 0.38f * (1.0f - k), hot, a);
            // Phase 3: expanding shockwave (crisp inner ring + soft outer ripple).
            if (fx >= 1 && k < 0.65f) {
                float wa = 0.55f * (1.0f - k / 0.65f);
                ring(e.x, e.y, r * (0.6f + 1.3f * k), rgb(255, 235, 185), 1.0f, wa);
                if (fx == 2) ring(e.x, e.y, r * (0.8f + 1.8f * k), outer, 1.4f, wa * 0.35f);
            }
            if (style == 2 && k < 0.85f) ring(e.x, e.y, r * (0.8f + 0.5f * k), rgb(255, 240, 180), 1.1f, 0.7f * a);
            // Ground-level crater dust skirt: reads as displaced soil, never touches terrain cells.
            if (style != 1 && k > 0.06f) {
                float gy = float(g.terrain.surfaceY(int(e.x)));
                if (e.y + r * 0.6f >= gy - 6.0f) {
                    uint32_t dust = mix(g.terrain.theme[0], rgb(170, 150, 125), 0.32f);
                    float spread = r * (0.55f + 1.4f * k), da = 0.28f * (1.0f - k);
                    for (int n = -1; n <= 1; n++) {
                        float dh = hash2(int(e.x) + n * 23, int(e.y) + n * 7);
                        disc(e.x + n * spread * 0.48f, gy - 1.0f - std::fabs(float(n)) * 0.8f,
                             r * (0.24f + 0.12f * dh) * (1.0f - 0.3f * k), dust, da);
                    }
                    line(e.x - spread, gy, e.x + spread, gy, shade(dust, 1.25f), 1.0f, da * 0.55f);
                }
            }
            // Rising smoke plume after the fireball fades; large blasts grow a mushroom cap.
            if (style != 1 && k > 0.25f) {
                float sk = (k - 0.25f) / 0.75f;
                int puffs = fx == 1 ? 4 : 8;
                uint32_t smoke = mix(g.terrain.theme[0], rgb(65, 65, 70), 0.68f);
                for (int n = 0; n < puffs; n++) {
                    float h1 = hash2(int(e.x) + n * 29, int(e.y) + n * 13);
                    float h2 = hash2(int(e.x) + n * 7, int(e.y) + n * 41);
                    float sx = e.x + (h1 - 0.5f) * r * (0.9f + 1.1f * sk) + std::sin(time * 0.7f + n) * sk * 3.0f;
                    float sy = e.y - r * 0.3f * sk - h2 * r * (0.6f + 0.9f * sk);
                    float sr = r * (0.18f + 0.28f * h2) * (0.5f + 0.9f * sk);
                    uint32_t sc = mix(smoke, rgb(25, 25, 28), 0.35f * sk);
                    disc(sx, sy, sr, sc, 0.26f * (1.0f - sk) * (1.0f - 0.25f * sk));
                }
                if (style == 2 && fx >= 1) {
                    uint32_t cap = mix(smoke, rgb(30, 28, 32), 0.30f * sk);
                    float ca = 0.22f * (1.0f - sk);
                    for (int n = 0; n < 3; n++) {
                        float yy = e.y - r * (0.45f + sk * (0.55f + n * 0.55f));
                        float rr = r * (0.34f - n * 0.05f) * (0.6f + 0.5f * sk);
                        disc(e.x + std::sin(time * 0.8f + n) * 2.0f * sk, yy, rr, cap, ca);
                    }
                }
                if (fx >= 2) glow(e.x, e.y - r * 0.4f * sk, r * 1.3f, rgb(255, 110, 30), 0.18f * (1.0f - sk));
            }
            // Ember sparks flung outward with gravity.
            if (fx >= 1 && k < 0.8f) {
                int sparks = fx == 1 ? 6 : 14;
                for (int n = 0; n < sparks; n++) {
                    float h1 = hash2(int(e.x) + n * 19, int(e.y) + n * 37);
                    float h2 = hash2(int(e.x) + n * 43, int(e.y) + n * 23);
                    float ang = h1 * 2 * PI;
                    float speed = r * (1.1f + h2 * 1.6f);
                    float sx = e.x + std::cos(ang) * speed * k;
                    float sy = e.y + std::sin(ang) * speed * k + 45.0f * k * k;
                    float sa = (1.0f - k / 0.8f) * (0.45f + 0.45f * h2);
                    line(sx, sy, sx - std::cos(ang) * 1.8f, sy - std::sin(ang) * 1.8f, rgb(255, 210, 100), 0.7f, sa);
                }
            }
            break;
        }
        case Effect::Puff: {
            float r = e.r * (0.4f + 0.8f * k);
            float a = enh ? 0.55f * (1 - k) : (k < 0.7f ? 1.0f : 0.0f);
            float rise = enh ? k * r * 0.35f : 0.0f;   // drifting smoke, visual only
            disc(e.x, e.y - rise, r, shade(e.color, 0.82f), a * 0.85f);
            if (enh && fx > 0 && e.r >= 8) {
                for (int n = 0; n < 3; n++) {
                    float h = hash2(int(e.x) + n * 17, int(e.y) + n * 29);
                    disc(e.x + (h - 0.5f) * r, e.y - rise - h * r * 0.4f, r * (0.4f + 0.3f * h),
                         mix(e.color, rgb(190, 195, 205), 0.45f), a * 0.45f);
                }
            }
            break;
        }
        case Effect::Ring: {
            float a = std::clamp(1.0f - k, 0.0f, 1.0f);
            float r = e.r * (0.6f + 1.2f * k);
            ring(e.x, e.y, r, e.color, enh ? 1.5f : 1.0f, a);
            if (enh && fx > 0) {
                ring(e.x, e.y, r * 0.82f, rgb(255, 255, 255), 0.5f, 0.28f * a);
                glow(e.x, e.y, r * 0.8f, e.color, 0.18f * a);
                if (fx == 2) ring(e.x, e.y, r * 1.12f, e.color, 0.8f, 0.20f * a);
            }
            break;
        }
        case Effect::Plasma: {
            float r = e.r * std::min(1.0f, k * 3);
            if (enh) glow(e.x, e.y, r * 1.5f, e.color, 0.8f * (1 - k));
            disc(e.x, e.y, r, e.color, 0.5f * (1 - k));
            ring(e.x, e.y, r, rgb(220, 255, 220), 1.5f, 1 - k);
            if (enh && fx >= 2) ring(e.x, e.y, r * 1.3f, rgb(180, 255, 255), 0.8f, 0.4f * (1 - k));
            break;
        }
        case Effect::Beam: {
            float a = 1 - k;
            if (enh) { line(e.x, e.y, e.x2, e.y2, e.color, 6.0f, 0.32f * a); line(e.x, e.y, e.x2, e.y2, rgb(255, 255, 255), 2.2f, a); }
            else line(e.x, e.y, e.x2, e.y2, e.color, 1.0f);
            break;
        }
        case Effect::Lightning: {
            float x = e.x, y = e.y; uint32_t seed = uint32_t(e.x * 17);
            while (y < e.y2) { seed = seed * 1103515245u + 12345u; float nx = e.x + ((seed >> 16) % 21) - 10.0f, ny = y + 14; line(x, y, nx, std::min(ny, e.y2), rgb(240, 240, 255), 1.5f, 1 - k); x = nx; y = ny; }
            if (enh) {
                rect(0, 0, FIELD_W, FIELD_H, rgb(210, 225, 255), 0.22f * (1 - k));
                if (fx >= 1) line(e.x, e.y, e.x2, e.y2, rgb(140, 180, 255), 5.0f, 0.20f * (1 - k));
            }
            break;
        }
        case Effect::Wedge: {
            float a0 = e.x2 * PI / 180.0f, half = e.y2 * PI / 180.0f;
            for (int s = -6; s <= 6; s++) { float aa = a0 + half * s / 6.0f; line(e.x, e.y, e.x + std::cos(aa) * e.r * std::min(1.0f, k * 4), e.y - std::sin(aa) * e.r * std::min(1.0f, k * 4), e.color, 1.0f, 0.5f * (1 - k)); }
            break;
        }
        case Effect::Chute: break;
        case Effect::Text: break;   // bubbles are drawn by drawHud(), clear of the name labels
        }
    }
}

void Renderer::drawScene(const Game& g, float dt) {
    weight = Typeface::Light;
    time += dt;
    // Compare against the last shaded terrain while computing a checksum; derive a dirty rectangle
    // so small craters only re-shade their neighbourhood instead of all 2M framebuffer pixels.
    const bool havePrev = prevTerrain.size() == g.terrain.cell.size();
    const bool changed = havePrev && std::memcmp(prevTerrain.data(), g.terrain.cell.data(),
                                                 g.terrain.cell.size() * sizeof(uint32_t)) != 0;
    int dx0 = FIELD_W, dy0 = FIELD_H, dx1 = 0, dy1 = 0;
    if (changed || !havePrev) {
        uint64_t th = 1469598103934665603ull;
        const uint32_t* cells = g.terrain.cell.data();
        for (size_t i = 0; i < g.terrain.cell.size(); i++) {
            uint32_t c = cells[i];
            th ^= c; th *= 1099511628211ull;
            if (changed && c != prevTerrain[i]) {
                int cx = int(i % FIELD_W), cy = int(i / FIELD_W);
                dx0 = std::min(dx0, cx); dy0 = std::min(dy0, cy);
                dx1 = std::max(dx1, cx + 1); dy1 = std::max(dy1, cy + 1);
            }
        }
        terrainHash = th;
    }
    int wantSky = skyKeyFor(g, mode, resolution, atmosphere);
    if (skyKey != wantSky) { buildSky(g); prevTerrain.clear(); }
    uint64_t want = uint64_t(skyKey) * 1315423911ull
                  ^ (uint64_t(int(mode) + int(terrainDetail) * 4 + int(resolution) * 16 + int(fxQuality) * 64 + int(atmosphere) * 256) * 97ull);
    if (baseKey != want || base.size() != px.size() || prevTerrain.size() != g.terrain.cell.size()) buildBase(g);
    else {
        std::copy(base.begin(), base.end(), px.begin());
        if (dx1 > dx0 && dy1 > dy0) {
            int area = (dx1 - dx0) * (dy1 - dy0);
            if (area > 12000 || (dx1 - dx0) > FIELD_W / 2 || (dy1 - dy0) > FIELD_H / 2) buildBase(g);
            else {
                // Expand by 3 cells to cover edge/slope/tonal shading dependencies.
                int bx0 = std::max(0, dx0 - 3), by0 = std::max(0, dy0 - 3);
                int bx1 = std::min(FIELD_W, dx1 + 3), by1 = std::min(FIELD_H, dy1 + 3);
                drawTerrain(g, bx0, by0, bx1, by1);
                for (int y = by0 * S; y < by1 * S; y++) {
                    int off = y * W + bx0 * S, len = (bx1 - bx0) * S;
                    std::copy(px.begin() + off, px.begin() + off + len, base.begin() + off);
                }
                prevTerrain = g.terrain.cell;
            }
        }
    }
    drawAtmosphere(g);
    // traces (persistent paths): iterate only active cells instead of the full logical grid
    for (int ti : traceCells) {
        uint32_t c = trace[ti]; if (!c) continue;
        int x = ti % FIELD_W, y = ti / FIELD_W;
        for (int sy = 0; sy < S; sy++) for (int sx = 0; sx < S; sx++) if (!g.terrain.solid(x, y)) px[size_t(y * S + sy) * W + x * S + sx] = c;
    }
    updateShotFx(g, dt);
    for (size_t i = 0; i < g.tanks.size(); i++) drawTank(g, int(i));
    drawProjectiles(g);
    drawEffects(g);
    // wall indicator: coloured edges as in the original
    uint32_t wc = wallsColor(g.roundWalls);
    float wa = 0.55f + (g.wallFlash > 0 ? 0.45f : 0.0f);
    rect(0, HUD_H, 1, FIELD_H - HUD_H, wc, wa); rect(FIELD_W - 1, HUD_H, 1, FIELD_H - HUD_H, wc, wa);
    if (g.roundWalls != Walls::None && g.roundWalls != Walls::Wrap) rect(0, HUD_H, FIELD_W, 1, wc, wa);
    // subtle screen-edge vignette for depth
    if (atmosphere && fxQuality != FxQuality::Low && mode == GfxMode::Enhanced) {
        for (int i = 0; i < 6; i++) {
            float a = 0.020f * (6 - i);
            rect(0, i, FIELD_W, 0.5f, rgb(0, 0, 0), a);
            rect(0, FIELD_H - 1 - i, FIELD_W, 0.5f, rgb(0, 0, 0), a);
        }
    }
}

// ------------------------------------------------------------------ HUD
// Speech bubbles use the tank-name size and move up (or below) until they cover no name or tank.
void Renderer::drawSpeech(const Game& g, std::vector<Box> taken) {
    const float f = face ? tankTextScale : 1.0f;
    textScale = tankTextScale;
    for (const Tank& t : g.tanks) if (t.alive) taken.push_back(tankBounds(t));
    for (const Effect& e : g.effects) {
        if (e.type != Effect::Text) continue;
        const float age = e.life > 0 ? e.age / e.life : 1.0f;
        const float a = age > 0.8f ? (1.0f - age) / 0.2f : 1.0f;
        const float w = textW(e.text, 1) + 12 * f, h = 14 * f;
        Box b{std::clamp(e.x - w / 2, 2.0f, std::max(2.0f, FIELD_W - w - 2)), std::max(float(HUD_H) + 12.0f, e.y - 8.0f), w, h};
        auto hit = [&] { for (const Box& o : taken) if (b.overlaps(o)) return &o; return static_cast<const Box*>(nullptr); };
        const float start = b.y;
        for (const Box* o = hit(); o && b.y > HUD_H + 2; o = hit()) b.y = o->y - h - 1.5f;
        if (b.y <= HUD_H + 2 || hit()) { b.y = start; for (const Box* o = hit(); o && b.y + h < FIELD_H; o = hit()) b.y = o->y + o->h + 1.5f; }
        taken.push_back(b);
        roundRect(b.x + 1, b.y + 1, w, h, 3.0f * f, rgb(0, 0, 0), 0.35f * a);
        roundRect(b.x, b.y, w, h, 3.0f * f, rgb(255, 255, 235), 0.94f * a);
        frame(b.x, b.y, w, h, rgb(60, 65, 80), 0.6f * a);
        text(b.x + 6 * f, b.y + 3 * f - 3.5f * (1 - f), e.text, rgb(20, 20, 28), 1, 0, false);
    }
}

void Renderer::drawHud(const Game& g, int hover, const std::vector<Box>& extraBlocked) {
    weight = Typeface::Light;
    const float callerScale = textScale;
    textScale = hudTextScale;
    // Modern translucent glass bar with player-colour accent and subtle two-tone gradient.
    rect(0, HUD_H, FIELD_W, 2.5f, rgb(0, 0, 0), 0.30f);
    rect(0, HUD_H + 2.5f, FIELD_W, 2.0f, rgb(0, 0, 0), 0.12f);
    for (int y = 0; y < HUD_H; y++) rect(0, y, FIELD_W, 1, mix(rgb(10, 13, 30), rgb(20, 26, 52), float(y) / HUD_H));
    uint32_t accent = (g.current >= 0 && g.current < int(g.players.size())) ? g.players[g.current].color : rgb(90, 140, 240);
    float pulse = 0.78f + 0.22f * std::sin(time * 4.0f);
    rect(0, 0, FIELD_W, 1.2f, accent, 0.85f * pulse);
    rect(0, HUD_H - 1, FIELD_W, 1, mix(accent, rgb(90, 110, 170), 0.65f), 0.75f);
    uint32_t lab = rgb(155, 180, 225), val = rgb(255, 255, 255);
    auto iname=[&](int id){ return (getI18n() && getI18n()->has("item."+std::to_string(id))) ? tr("item."+std::to_string(id)) : std::string(item(id).name); };

    if (g.current >= 0 && g.current < int(g.tanks.size()) && (g.state == State::Aiming || g.state == State::Projectiles || g.state == State::Settling || g.state == State::TurnDelay)) {
        const Tank& t = g.tanks[g.current]; const Player& p = g.players[g.current];
        // Left player colour tab + name plate
        rect(2, 3, 2.5f, 19, p.color, 0.95f);
        rect(4.5f, 3, 1.0f, 19, shade(p.color, 1.45f), 0.35f * pulse);
        char buf[256];
        std::string sh = t.shieldType >= 0 ? iname(t.shieldType) + " " + std::to_string(int(100 * t.shieldEnergy / std::max(1, shieldStrength(t.shieldType)))) + "%" : tr("common.none");
        std::string gd = t.guidance >= 0 ? iname(t.guidance) : tr("common.none");
        auto num = [](int v) { return std::to_string(v); };
        std::vector<std::string> fields{
            tr("hud.max") + ":" + num(t.maxPower()), tr("hud.bat") + ":" + num(p.inv[BATTERY]),
            tr("hud.para") + ":" + num(p.inv[PARACHUTE]) + (p.inv[PARACHUTE] ? tr(t.chute ? "hud.on" : "hud.off") : ""),
            tr("hud.shield") + ":" + sh, tr("hud.guid") + ":" + gd,
            tr("hud.trig") + ":" + num(p.inv[CONTACT_TRIGGER]) + (t.trigger ? tr("hud.on") : ""),
            tr("hud.fuel") + ":" + num(t.fuel)};
        for (const RowItem& f : layoutRow(fields, 8, FIELD_W - 16.0f, face ? textScale : 1.0f)) text(f.x, 14, f.text, rgb(195, 210, 240));

        // Fixed columns, pushed right only when a translation or a large value needs the room.
        auto after = [&](float column, float x, const std::string& str) { return std::max(column, x + textW(str, 1) + 4.0f); };
        const std::string powS = num(t.power), angS = num(t.angle), hpS = num(std::max(0, int(std::lround(t.hp)))) + "%", money = "$" + std::to_string(p.money);
        const float powX = after(48, 8, tr("hud.power")), angL = after(86, powX, powS), angX = after(128, angL, tr("hud.angle"));
        const float hpL = after(166, angX, angS), hpX = after(186, hpL, tr("hud.hp")), monX = after(228, hpX, hpS);
        text(8, 3, tr("hud.power"), lab); text(powX, 3, powS, val);
        text(angL, 3, tr("hud.angle"), lab); text(angX, 3, angS, val);
        text(hpL, 3, tr("hud.hp"), lab);
        uint32_t hpCol = t.hp > 50 ? rgb(100, 240, 110) : (t.hp > 25 ? rgb(255, 220, 90) : rgb(255, 100, 100));
        text(hpX, 3, hpS, hpCol);
        text(monX, 3, money, rgb(125, 255, 145));
        // Compact gauges under power / angle / HP readouts
        const float hpW = std::min(38.0f, monX - hpX - 4.0f);   // stop short of the money readout
        float pf = std::clamp(float(t.power) / std::max(1, t.maxPower()), 0.0f, 1.0f);
        float af = std::clamp(float(t.angle) / 180.0f, 0.0f, 1.0f);
        float hpf = std::clamp(t.hp / 100.0f, 0.0f, 1.0f);
        rect(powX, 11, 30, 1.5f, rgb(45, 55, 80), 0.8f); rect(powX, 11, 30 * pf, 1.5f, rgb(255, 195, 80), 0.9f);
        rect(angX, 11, 30, 1.5f, rgb(45, 55, 80), 0.8f); rect(angX, 11, 30 * af, 1.5f, rgb(120, 205, 255), 0.9f);
        rect(hpX, 11, hpW, 1.5f, rgb(45, 55, 80), 0.8f); rect(hpX, 11, hpW * hpf, 1.5f, hpCol, 0.9f);
        // Animated gauge sheen (visual feedback only).
        float shimmer = 0.5f + 0.5f * std::sin(time * 3.0f);
        rect(powX, 10.6f, 30 * pf, 0.5f, rgb(255, 245, 190), 0.25f * shimmer);
        rect(hpX, 10.6f, hpW * hpf, 0.5f, rgb(255, 255, 255), 0.22f * shimmer);
        // Player name plate & weapon pill
        // The plate keeps its centred slot unless the money readout reaches into it.
        const float nameW = float(textW(p.name, 1));
        const float plateX = std::max(FIELD_W / 2.0f - 66, monX + textW(money, 1) + 4.0f);
        const float plateR = std::max(FIELD_W / 2.0f + 66, plateX + nameW + 8);
        roundRect(plateX, 1.8f, plateR - plateX, 9.5f, 2.5f, p.color, 0.16f);
        text(std::max(FIELD_W / 2.0f + 20, plateX + 4 + nameW / 2), 3, p.name, p.color, 1, 1);
        std::string w = iname(t.weapon);
        int cnt = t.weapon == BABY_MISSILE ? 99 : p.inv[t.weapon];
        std::string wlabel = w + "  x" + std::to_string(cnt);
        int ww = textW(wlabel, 1);
        roundRect(FIELD_W - ww - 12, 1.5f, float(ww + 8), 10, 2.5f, rgb(70, 95, 170), 0.32f);
        text(FIELD_W - 6.0f, 3, wlabel, val, 1, 2);
    }

    // Wind indicator + environment badges
    uint32_t wcol = rgb(130, 210, 255);
    {   // thin lettering needs the same dark backing as the other badges on bright skies
        const std::string ws = g.wind == 0 ? tr("hud.no_wind") : tr("hud.wind") + " " + std::to_string(std::abs(g.wind)) + " >>>";
        const float bw = textW(ws, 1) + 4.0f;
        roundRect(FIELD_W - bw - 3, HUD_H + 2, bw, 11, 2.5f, rgb(10, 16, 30), 0.45f);
    }
    if (g.wind == 0) text(FIELD_W - 6.0f, HUD_H + 4, tr("hud.no_wind"), wcol, 1, 2);
    else {
        std::string s = std::string(g.wind < 0 ? "<< " : "") + tr("hud.wind") + " " + std::to_string(std::abs(g.wind)) + (g.wind > 0 ? " >>" : "");
        text(FIELD_W - 6.0f, HUD_H + 4, s, wcol, 1, 2);
        float cx = FIELD_W - 74.0f, cy = HUD_H + 20, lenw = std::min(60.0f, std::abs(g.wind) / 500.0f * 60 + 6) * (g.wind < 0 ? -1 : 1);
        line(cx - lenw / 2, cy, cx + lenw / 2, cy, wcol, 1.5f, 0.85f);
        line(cx + lenw / 2, cy, cx + lenw / 2 - (g.wind < 0 ? -4 : 4), cy - 3, wcol);
        line(cx + lenw / 2, cy, cx + lenw / 2 - (g.wind < 0 ? -4 : 4), cy + 3, wcol);
        // Drifting wind streaks (subtle directional motion, visual only).
        float dir = g.wind < 0 ? -1.0f : 1.0f;
        for (int n = 0; n < 3; n++) {
            float wx = cx - lenw * 0.45f + std::fmod(time * dir * (8 + n * 3) + n * 17.0f + 1000.0f, std::max(8.0f, std::fabs(lenw) * 0.9f));
            line(wx - dir * 2.0f, cy - 2.5f - n * 1.0f, wx + dir * 2.0f, cy - 2.5f - n * 1.0f, wcol, 0.5f, 0.30f);
        }
    }
    char env[96];
    std::snprintf(env, sizeof env, "%s %.2f", tr("hud.gravity").c_str(), g.set.gravity);
    roundRect(4, HUD_H + 2, 96, 11, 2.5f, rgb(10, 16, 30), 0.45f);
    text(8, HUD_H + 4, env, rgb(180, 225, 190));
    roundRect(104, HUD_H + 2, 110, 11, 2.5f, rgb(10, 16, 30), 0.45f);
    text(110, HUD_H + 4, tr("hud.round") + " " + std::to_string(g.round) + "/" + std::to_string(g.set.rounds), rgb(215, 210, 165));
    std::string st = tr(stateKey(g.state));
    int stw = textW(st, 1);
    roundRect(FIELD_W / 2.0f - stw / 2.0f - 6, HUD_H + 2, float(stw + 12), 11, 2.5f, rgb(10, 16, 30), 0.45f);
    roundRect(FIELD_W / 2.0f - stw / 2.0f - 6, HUD_H + 2, float(stw + 12), 11, 2.5f, accent, 0.22f);
    text(FIELD_W / 2.0f, HUD_H + 4, st, rgb(255, 238, 165), 1, 1);
    textScale = 1.0f;   // the message strip at the bottom keeps its size
    if (g.log != lastLog) { lastLog = g.log; logFade = 0.0f; }
    if (!g.log.empty()) {
        logFade = std::min(1.0f, logFade + 0.14f);
        int lw = textW(g.log, 1);
        float lx = std::clamp(FIELD_W / 2.0f - lw / 2.0f - 8.0f, 6.0f, FIELD_W - lw - 22.0f);
        float ly = FIELD_H - 16 + (1.0f - logFade) * 3.0f;
        roundRect(lx, ly, float(lw + 16), 12, 3.0f, rgb(8, 12, 24), 0.72f * logFade);
        frame(lx, ly, float(lw + 16), 12, rgb(120, 140, 200), 0.35f * logFade);
        text(FIELD_W / 2.0f, ly + 3.0f, g.log, rgb(255, 245, 190), 1, 1);
    }

    // name/HP labels over tanks
    std::vector<Box> blocked = hudBoxes(g, face ? hudTextScale : 1.0f);
    blocked.insert(blocked.end(), extraBlocked.begin(), extraBlocked.end());
    if (!g.log.empty()) blocked.push_back({std::clamp(FIELD_W / 2.0f - textW(g.log, 1) / 2.0f - 8.0f, 6.0f, FIELD_W - textW(g.log, 1) - 22.0f), FIELD_H - 16.0f, textW(g.log, 1) + 16.0f, 16});
    const float ts = face ? tankTextScale : 1.0f;
    const std::vector<TankLabel> labels = layoutTankLabels(g, hover, blocked, ts);
    std::vector<Box> speechBlocked = blocked;
    for (const TankLabel& l : labels) speechBlocked.push_back(l.box);
    textScale = tankTextScale;
    for (const TankLabel& l : labels) {
        const Tank& t = g.tanks[l.tank];
        const float x = l.box.x, y = l.plateY, w = l.box.w;
        roundRect(x, y, w, 10 * ts, 2.0f * ts, rgb(8, 10, 20), 0.6f);
        text(x + w / 2, y + ts - 3.5f * (1 - ts), l.text, g.players[l.tank].color, 1, 1);
        if (mode == GfxMode::Enhanced) {
            float hpf = std::clamp(t.hp / 100.0f, 0.0f, 1.0f);
            uint32_t hc = hpf > 0.5f ? rgb(100, 235, 110) : (hpf > 0.25f ? rgb(245, 210, 80) : rgb(245, 85, 75));
            rect(x + 1, y + 9.5f * ts, w - 2, 1.2f * std::max(0.5f, ts), rgb(30, 35, 50), 0.7f);
            rect(x + 1, y + 9.5f * ts, (w - 2) * hpf, 1.2f * std::max(0.5f, ts), hc, 0.85f);
        }
        if (l.tank == g.current && g.state == State::Aiming) {
            float bx = x + w / 2, by = y - 6 + 2 * std::sin(time * 6);
            line(bx - 3, by - 4, bx, by, rgb(255, 255, 255), 1.2f, 0.9f);
            line(bx + 3, by - 4, bx, by, rgb(255, 255, 255), 1.2f, 0.9f);
            ring(bx, by, 3.0f + 0.6f * std::sin(time * 6), g.players[l.tank].color, 0.7f, 0.6f);
        }
    }
    drawSpeech(g, speechBlocked);
    textScale = callerScale;
}

} // namespace se
