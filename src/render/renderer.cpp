#include "renderer.h"
#include "font5x7.h"
#include "font.h"
#include "../core/i18n.h"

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

void Renderer::setMode(GfxMode m) {
    setPresentation(m, resolution, fontQuality, tankDetail, terrainDetail);
}

void Renderer::setPresentation(GfxMode m, ScreenRes res, FontQuality font, DetailQuality tank, DetailQuality terrain) {
    mode = m;
    resolution = res;
    fontQuality = font;
    tankDetail = tank;
    terrainDetail = terrain;
    // Logical world remains 640x360. Output framebuffer scales by integer factor:
    // HD => 1280x720 (S=2), Full HD => 1920x1080 (S=3). Physics/world coords unchanged.
    S = (resolution == ScreenRes::FHD1080) ? 3 : 2;
    W = FIELD_W * S; H = FIELD_H * S;
    px.assign(size_t(W) * H, 0xFF000000);
    skyKey = -1;
    trace.assign(size_t(FIELD_W) * FIELD_H, 0);
}

void Renderer::clear(uint32_t c) { std::fill(px.begin(), px.end(), c); }

void Renderer::blendPx(int x, int y, uint32_t c, float a) {
    if (x < 0 || y < 0 || x >= W || y >= H || a <= 0) return;
    uint32_t& d = px[size_t(y) * W + x];
    if (a >= 0.999f) { d = c | 0xFF000000u; return; }
    int ia = int(a * 256);
    int r = cr(d) + (((cr(c) - cr(d)) * ia) >> 8), g = cg(d) + (((cg(c) - cg(d)) * ia) >> 8), b = cb(d) + (((cb(c) - cb(d)) * ia) >> 8);
    d = 0xFF000000u | (r << 16) | (g << 8) | b;
}

void Renderer::rect(float x, float y, float w, float h, uint32_t c, float alpha) {
    int x0 = std::max(0, int(std::lround(x * S))), y0 = std::max(0, int(std::lround(y * S)));
    int x1 = std::min(W, int(std::lround((x + w) * S))), y1 = std::min(H, int(std::lround((y + h) * S)));
    for (int yy = y0; yy < y1; yy++) for (int xx = x0; xx < x1; xx++) blendPx(xx, yy, c, alpha);
}
void Renderer::frame(float x, float y, float w, float h, uint32_t c, float a) {
    float t = 1.0f / S * std::max(1, S);
    rect(x, y, w, t, c, a); rect(x, y + h - t, w, t, c, a); rect(x, y, t, h, c, a); rect(x + w - t, y, t, h, c, a);
}

void Renderer::line(float x0, float y0, float x1, float y1, uint32_t c, float thick, float alpha) {
    float dx = (x1 - x0) * S, dy = (y1 - y0) * S;
    int n = std::max(1, int(std::max(std::fabs(dx), std::fabs(dy))));
    float rad = std::max(0.5f, thick * S * 0.5f);
    for (int i = 0; i <= n; i++) {
        float x = x0 * S + dx * i / n, y = y0 * S + dy * i / n;
        if (rad <= 0.75f) blendPx(int(x), int(y), c, alpha);
        else for (int yy = int(y - rad); yy <= int(y + rad); yy++) for (int xx = int(x - rad); xx <= int(x + rad); xx++)
            if ((xx - x) * (xx - x) + (yy - y) * (yy - y) <= rad * rad) blendPx(xx, yy, c, alpha);
    }
}

void Renderer::disc(float cx, float cy, float r, uint32_t c, float alpha) {
    float R = r * S, X = cx * S, Y = cy * S;
    for (int y = int(std::floor(Y - R)); y <= int(std::ceil(Y + R)); y++)
        for (int x = int(std::floor(X - R)); x <= int(std::ceil(X + R)); x++) {
            float d = std::sqrt((x + 0.5f - X) * (x + 0.5f - X) + (y + 0.5f - Y) * (y + 0.5f - Y));
            if (mode == GfxMode::Classic) { if (d <= R) blendPx(x, y, c, alpha); }
            else { float cov = std::clamp(R - d + 0.5f, 0.0f, 1.0f); if (cov > 0) blendPx(x, y, c, alpha * cov); }
        }
}

void Renderer::ring(float cx, float cy, float r, uint32_t c, float thick, float alpha) {
    float R = r * S, X = cx * S, Y = cy * S, T = std::max(1.0f, thick * S);
    for (int y = int(Y - R - T); y <= int(Y + R + T); y++)
        for (int x = int(X - R - T); x <= int(X + R + T); x++) {
            float d = std::sqrt((x + 0.5f - X) * (x + 0.5f - X) + (y + 0.5f - Y) * (y + 0.5f - Y));
            float cov = std::clamp(T * 0.5f + 0.5f - std::fabs(d - R), 0.0f, 1.0f);
            if (cov > 0) blendPx(x, y, c, alpha * cov);
        }
}

void Renderer::glow(float cx, float cy, float r, uint32_t c, float strength) {
    float R = r * S, X = cx * S, Y = cy * S;
    for (int y = std::max(0, int(Y - R)); y <= std::min(H - 1, int(Y + R)); y++)
        for (int x = std::max(0, int(X - R)); x <= std::min(W - 1, int(X + R)); x++) {
            float d = std::sqrt(float((x - X) * (x - X) + (y - Y) * (y - Y))) / R;
            if (d < 1) { float a = (1 - d) * (1 - d) * strength; uint32_t& p = px[size_t(y) * W + x];
                p = rgb(std::min(255, cr(p) + int(cr(c) * a)), std::min(255, cg(p) + int(cg(c) * a)), std::min(255, cb(p) + int(cb(c) * a))); }
        }
}

int Renderer::textW(const std::string& s, int scale) const {
    return textWidth5x7(s, scale);
}

void Renderer::text(float x, float y, const std::string& s, uint32_t c, int scale, int align, bool shadow) {
    int w = textW(s, scale);
    float x0 = align == 1 ? x - w / 2.0f : (align == 2 ? x - w : x);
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

// ------------------------------------------------------------------ sky & terrain
static float hash2(int x, int y) {
    uint32_t h = uint32_t(x) * 374761393u + uint32_t(y) * 668265263u; h = (h ^ (h >> 13)) * 1274126177u;
    return ((h ^ (h >> 16)) & 0xFFFF) / 65535.0f;
}

void Renderer::buildSky(const Game& g) {
    skyKey = g.round * 16 + int(g.roundSky) + int(mode) * 1000;
    sky.assign(size_t(W) * H, 0);
    Sky s = g.roundSky;
    uint32_t top, bot;
    switch (s) {
    case Sky::Plain: top = rgb(40, 90, 200); bot = rgb(150, 200, 255); break;
    case Sky::Stormy: top = rgb(25, 28, 38); bot = rgb(90, 95, 110); break;
    case Sky::Stars: top = rgb(0, 0, 12); bot = rgb(12, 14, 50); break;
    case Sky::Shaded: top = rgb(60, 20, 120); bot = rgb(60, 170, 220); break;
    case Sky::Sunset: top = rgb(50, 20, 90); bot = rgb(255, 150, 50); break;
    case Sky::Cavern: top = rgb(20, 12, 8); bot = rgb(80, 56, 36); break;
    default: top = bot = rgb(0, 0, 0); break;
    }
    int bands = mode == GfxMode::Classic ? 24 : 0;
    for (int y = 0; y < H; y++) {
        float t = float(y) / H;
        if (bands) t = std::floor(t * bands) / bands;
        uint32_t c = mix(top, bot, t);
        for (int x = 0; x < W; x++) {
            uint32_t cc = c;
            if (s == Sky::Stars || s == Sky::Black) {
                float h = hash2(x / S, y / S);
                if (s == Sky::Stars && h > 0.9965f) { int v = 140 + int(h * 100) % 115; cc = rgb(v, v, v); }
            } else if (s == Sky::Stormy && mode == GfxMode::Enhanced) {
                float n = std::sin(x * 0.011f + std::sin(y * 0.02f) * 2) * 0.5f + std::sin(x * 0.027f - y * 0.013f) * 0.3f;
                cc = shade(cc, 0.85f + n * 0.18f);
            } else if (s == Sky::Cavern && mode == GfxMode::Enhanced) {
                cc = shade(cc, 0.8f + 0.3f * hash2(x / (3 * S), y / (3 * S)));
            }
            sky[size_t(y) * W + x] = cc;
        }
    }
    if (s == Sky::Sunset) {   // sun disc
        float cx = W * 0.72f, cy = H * 0.72f, R = H * 0.09f;
        for (int y = int(cy - R); y <= int(cy + R); y++) for (int x = int(cx - R); x <= int(cx + R); x++)
            if (x >= 0 && y >= 0 && x < W && y < H && (x - cx) * (x - cx) + (y - cy) * (y - cy) <= R * R) sky[size_t(y) * W + x] = rgb(255, 235, 150);
    }
}

void Renderer::drawTerrain(const Game& g) {
    const Terrain& t = g.terrain;
    const bool enh = mode == GfxMode::Enhanced;
    const bool hi = enh && terrainDetail == DetailQuality::High;
    for (int y = 0; y < H; y++) {
        int cy = y / S;
        for (int x = 0; x < W; x++) {
            int cx = x / S;
            uint32_t c = t.cell[size_t(cy) * FIELD_W + cx];
            if (!c) {
                uint32_t bg = sky[size_t(y) * W + x];
                if (hi) {
                    // Visual-only edge softening near terrain silhouette/craters; does not affect terrain map/collisions.
                    if (cy + 1 < FIELD_H && t.solid(cx, cy + 1)) {
                        float cov = 0.32f + 0.14f * ((x + y) & 1);
                        uint32_t edge = t.at(cx, cy + 1);
                        bg = mix(bg, shade(edge, 0.92f), cov);
                    } else if (cy > 0 && t.solid(cx, cy - 1)) {
                        // subtle shadow under overhangs
                        bg = mix(bg, rgb(20, 20, 20), 0.10f);
                    } else if ((cx > 0 && t.solid(cx - 1, cy)) || (cx + 1 < FIELD_W && t.solid(cx + 1, cy))) {
                        uint32_t edge = (cx > 0 && t.solid(cx - 1, cy)) ? t.at(cx - 1, cy) : t.at(cx + 1, cy);
                        bg = mix(bg, shade(edge, 0.75f), 0.10f);
                    }
                }
                px[size_t(y) * W + x] = bg;
                continue;
            }
            if (enh) {
                float f = 1.0f;
                bool top = !t.solid(cx, cy - 1);
                bool top2 = !t.solid(cx, cy - 2);
                bool left = !t.solid(cx - 1, cy);
                bool right = !t.solid(cx + 1, cy);
                bool bot = !t.solid(cx, cy + 1);
                if (top) f = (y % S == 0) ? 1.38f : 1.18f;
                else if (top2) f = 1.10f;
                if (left && x % S == 0) f *= 0.80f;
                if (right && x % S == S - 1) f *= 0.80f;
                if (bot && cy + 1 < FIELD_H) f *= 0.78f;
                if (hi) {
                    // Deterministic micro-texture and relief cues (visual only).
                    float n = hash2(cx, cy);
                    float n2 = hash2(cx / 2, cy / 2);
                    f *= 0.94f + 0.10f * n;
                    // strata / soil layering
                    if (((cy + (cx / 7)) % 9) == 0) f *= 0.94f;
                    if (((cy + (cx / 5)) % 23) == 0) f *= 1.04f;
                    // exposed rim highlight and small grass specks on top surface
                    if (top) {
                        if (((cx + cy) % 5) == 0) f *= 1.10f;
                        if (n > 0.82f) c = mix(c, shade(c, 1.25f), 0.20f);
                    }
                    // slope shading: compare nearby surface openness
                    int openL = (!t.solid(cx - 1, cy - 1)) + (!t.solid(cx - 2, cy - 1));
                    int openR = (!t.solid(cx + 1, cy - 1)) + (!t.solid(cx + 2, cy - 1));
                    f *= 1.0f + (openL - openR) * 0.015f;
                    // cavity/crater shadowing
                    if (!bot && (t.solid(cx, cy + 1) && (!t.solid(cx - 1, cy + 1) || !t.solid(cx + 1, cy + 1)))) f *= 0.96f;
                    // pebbles / darker grains
                    if (n > 0.93f && !top) f *= 0.88f;
                    if (n2 < 0.06f && !top) c = mix(c, rgb(40, 30, 20), 0.12f);
                    // soften interior diagonal jaggies visually
                    if (top && left) f *= 1.05f;
                    if (top && right) f *= 1.05f;
                }
                c = shade(c, f);
            }
            px[size_t(y) * W + x] = c;
        }
    }
}

void Renderer::clearTraces() { std::fill(trace.begin(), trace.end(), 0); }

void Renderer::drawBackdrop(uint32_t top, uint32_t bottom) {
    for (int y = 0; y < H; y++) {
        uint32_t c = mix(top, bottom, float(y) / H);
        for (int x = 0; x < W; x++) px[size_t(y) * W + x] = c;
    }
    // soft drifting hills so the menu is not flat
    for (int layer = 0; layer < 3; layer++) {
        uint32_t col = mix(bottom, rgb(10, 20, 10), 0.35f + layer * 0.2f);
        for (int x = 0; x < W; x++) {
            float u = float(x) / S;
            float h = FIELD_H * (0.72f + layer * 0.08f) + 18 * std::sin(u * 0.012f * (layer + 1) + time * 0.1f * (layer + 1)) + 9 * std::sin(u * 0.037f + layer * 2);
            for (int y = int(h * S); y < H; y++) px[size_t(y) * W + x] = col;
        }
    }
}

// ------------------------------------------------------------------ tanks
void Renderer::drawTank(const Game& g, int i) {
    const Tank& t = g.tanks[i];
    const Player& p = g.players[i];
    if (!t.alive) return;
    uint32_t col = p.color;
    if (t.flash > 0) col = mix(col, rgb(255, 255, 255), std::min(1.0f, t.flash * 3));
    uint32_t dark = shade(col, 0.52f), light = shade(col, 1.30f), mid = shade(col, 0.88f);
    float x = t.x, y = t.y;
    bool enh = mode == GfxMode::Enhanced;
    bool hi = enh && tankDetail == DetailQuality::High;
    if (enh) { disc(x, y - 0.2f, hi ? 8.5f : 7.5f, rgb(0,0,0), 0.18f); rect(x - 8, y - 0.5f, 16, 1.5f, rgb(0, 0, 0), 0.25f); }
    // barrel
    float a = t.angle * PI / 180.0f;
    float tx = t.turretX(), ty = t.turretY();
    int icon = p.icon;
    int nbar = icon == 9 ? 3 : 1;
    for (int b = 0; b < nbar; b++) {
        float aa = a + (nbar == 3 ? (b - 1) * 0.10f : 0);
        float bx = tx + std::cos(aa) * 10.5f, by = ty - std::sin(aa) * 10.5f;
        line(tx, ty, bx, by, light, hi ? 2.4f : 1.6f);
        if (hi) {
            line(tx, ty, bx, by, shade(dark, 0.75f), 0.9f, 0.45f); // shadow edge
            line(tx + std::sin(aa)*0.4f, ty + std::cos(aa)*0.4f, bx + std::sin(aa)*0.4f, by + std::cos(aa)*0.4f, rgb(255,255,255), 0.6f, 0.18f);
            rect(bx - 0.8f, by - 0.8f, 1.6f, 1.6f, shade(light, 1.05f), 0.95f); // muzzle brake
            ring(bx, by, 0.7f, shade(dark, 0.8f), 0.4f, 0.7f);
        }
    }
    if (icon >= 8) {   // fixed emplacement / triple turret base: no treads
        rect(x - 8, y - 6, 16, 6, dark); rect(x - 6, y - 8, 12, 3, col); rect(x - 3, y - 9, 6, 1.5f, light);
        if (hi) {
            frame(x - 8, y - 6, 16, 6, shade(dark, 0.65f), 0.9f);
            rect(x - 7, y - 5.5f, 14, 1.0f, rgb(255,255,255), 0.10f);
            for (int bx = -6; bx <= 6; bx += 4) { rect(x + bx - 0.5f, y - 5, 1, 4, shade(dark, 0.85f), 0.5f); }
        }
    } else if (icon >= 5) {   // wheeled
        rect(x - 7, y - 6, 14, 4, col); rect(x - 5, y - 8, 10, 3, light);
        if (hi) { rect(x - 6.5f, y - 5.5f, 13, 1.0f, mid, 0.35f); frame(x - 7, y - 6, 14, 4, shade(dark, 0.8f), 0.6f); }
        disc(x - 5, y - 1.5f, 2.1f, dark); disc(x, y - 1.5f, 1.8f, dark); disc(x + 5, y - 1.5f, 2.1f, dark);
        if (hi) {
            for (float wx : {-5.0f, 0.0f, 5.0f}) {
                disc(x + wx, y - 1.5f, wx == 0 ? 1.0f : 1.2f, rgb(95,95,95), 0.95f);
                disc(x + wx, y - 1.5f, wx == 0 ? 0.45f : 0.55f, rgb(160,160,160), 0.9f);
                line(x + wx - 0.8f, y - 1.5f, x + wx + 0.8f, y - 1.5f, rgb(60,60,60), 0.4f, 0.8f);
            }
        }
    } else {   // tracked
        rect(x - 7.5f, y - 3.2f, 15, 3.4f, dark);
        rect(x - 6.5f, y - 6.2f, 13, 3.4f, col);
        rect(x - 4.5f, y - 8.2f, 9, 2.6f, light);
        if (enh) { for (int k = -6; k <= 6; k += 3) rect(x + k, y - 3, 1, 3, shade(dark, 0.72f)); }
        if (hi) {
            frame(x - 7.5f, y - 3.2f, 15, 3.4f, rgb(35,35,35), 0.65f);
            frame(x - 6.5f, y - 6.2f, 13, 3.4f, shade(dark, 0.85f), 0.45f);
            rect(x - 5.8f, y - 5.8f, 11.6f, 0.9f, rgb(255,255,255), 0.16f); // hull highlight
            rect(x - 6.0f, y - 4.2f, 12.0f, 0.7f, shade(dark, 0.7f), 0.25f);
            for (int k = -5; k <= 5; k += 2) { disc(x + k, y - 1.5f, 0.55f, rgb(78,78,78), 0.9f); disc(x + k, y - 1.5f, 0.2f, rgb(130,130,130), 0.8f); }
            disc(x - 6.8f, y - 1.6f, 0.8f, rgb(70,70,70), 0.9f); disc(x + 6.8f, y - 1.6f, 0.8f, rgb(70,70,70), 0.9f);
        }
    }
    // turret base
    disc(tx, ty + 0.5f, 2.4f, col);
    if (hi) {
        ring(tx, ty + 0.5f, 2.4f, shade(dark, 0.8f), 0.7f, 0.8f);
        disc(tx - 0.7f, ty - 0.2f, 0.7f, rgb(255,255,255), 0.20f);
        disc(tx + 0.8f, ty + 1.0f, 0.45f, shade(dark, 0.9f), 0.35f);
    }
    // shield bubble
    if (t.shieldEnergy > 0) {
        float f = t.shieldEnergy / std::max(1, shieldStrength(t.shieldType));
        uint32_t sc = t.shieldType == FORCE_SHIELD ? rgb(120, 255, 160) : t.shieldType == HEAVY_SHIELD ? rgb(255, 220, 90) : t.shieldType == SUPER_MAG ? rgb(255, 120, 255) : t.shieldType == MAG_DEFLECTOR ? rgb(255, 160, 80) : rgb(100, 170, 255);
        if (enh) disc(x, y - 5, 13, sc, 0.10f + 0.12f * f);
        ring(x, y - 5, 13, sc, 1.0f, 0.5f + 0.5f * f);
        if (hi) { ring(x, y - 5, 14.4f, sc, 0.6f, 0.18f + 0.18f * f); ring(x, y - 5, 11.6f, rgb(255,255,255), 0.4f, 0.06f + 0.08f * f); }
    }
    if (t.chuteOpen) {
        disc(x, y - 22, 9, rgb(240, 240, 240), 0.9f);
        line(x - 8, y - 22, x - 3, y - 8, rgb(200, 200, 200));
        line(x + 8, y - 22, x + 3, y - 8, rgb(200, 200, 200));
        if (hi) { line(x, y - 24, x, y - 8, rgb(220,220,220), 0.8f, 0.5f); ring(x, y - 22, 9, rgb(180,180,180), 0.6f, 0.5f); line(x-4,y-22,x-1.5f,y-8,rgb(210,210,210),0.6f,0.4f); line(x+4,y-22,x+1.5f,y-8,rgb(210,210,210),0.6f,0.4f); }
    }
    // health bar
    if (enh || true) {
        float w = 16, f = std::clamp(t.hp / 100.0f, 0.0f, 1.0f);
        rect(x - 8, y + 2, w, 2, rgb(0, 0, 0), 0.6f);
        rect(x - 8, y + 2, w * f, 2, f > 0.5f ? rgb(80, 230, 80) : f > 0.25f ? rgb(240, 220, 60) : rgb(240, 70, 60));
        if (hi) { frame(x - 8, y + 2, w, 2, rgb(0,0,0), 0.35f); rect(x - 8, y + 2, w * f, 0.6f, rgb(255,255,255), 0.18f); }
    }
}

// ------------------------------------------------------------------ projectiles & effects
void Renderer::drawProjectiles(const Game& g) {
    bool enh = mode == GfxMode::Enhanced;
    for (const Proj& p : g.projs) {
        if (p.life < 0) continue;
        // persistent trace layer
        if (g.set.tracePaths || p.item == SMOKE_TRACER) {
            int ix = int(p.x), iy = int(p.y);
            if (ix >= 0 && iy >= 0 && ix < FIELD_W && iy < FIELD_H) trace[size_t(iy) * FIELD_W + ix] = p.color;
        }
        // Projectile trail: use existing trail points (visual only, no physics).
        if (p.trail.size() > 1) {
            size_t n = p.trail.size(), from = n > 18 ? n - 18 : 0;
            for (size_t k = from + 1; k < n; k++) {
                float a = 0.10f + 0.55f * float(k - from) / float(n - from);
                float thick = enh ? 1.2f : 1.0f;
                uint32_t tc = (p.item == SMOKE_TRACER) ? mix(p.color, rgb(180,180,180), 0.4f) : p.color;
                line(p.trail[k - 1].x, p.trail[k - 1].y, p.trail[k].x, p.trail[k].y, tc, thick, a);
            }
        }
        if (g.set.bombIcon == BombIcon::Invisible) continue;
        float r = g.set.bombIcon == BombIcon::Big ? 1.9f : 1.0f;
        if (p.mode == PMode::Rolling) r = 3.2f;
        if (p.mode == PMode::Digging || p.mode == PMode::Sandhog) {
            if (enh) glow(p.x, p.y, 5, rgb(255, 180, 60), 0.35f);
            disc(p.x, p.y, 1.8f, rgb(255, 180, 60));
            disc(p.x, p.y, 1.0f, rgb(255, 240, 180));
            continue;
        }
        // Weapon-type visual hint (color/shape only).
        uint32_t core = rgb(255, 255, 255);
        if (item(p.item).kind == WKind::Napalm) core = rgb(255, 170, 80);
        else if (item(p.item).kind == WKind::DirtBall || item(p.item).kind == WKind::LiquidDirt) core = rgb(190, 150, 100);
        else if (item(p.item).kind == WKind::RiotBomb) core = rgb(210, 210, 210);
        else if (item(p.item).kind == WKind::Roller) core = rgb(255, 220, 120);
        if (enh) glow(p.x, p.y, item(p.item).kind == WKind::Napalm ? 8 : 6, p.color, item(p.item).kind == WKind::Napalm ? 0.65f : 0.45f);
        disc(p.x, p.y, r, core);
        if (enh && g.set.bombIcon == BombIcon::Big) ring(p.x, p.y, r + 1.2f, p.color, 0.8f, 0.5f);
    }
    for (const Fluid& f : g.fluids) {
        if (f.napalm) {
            float fl = 0.6f + 0.4f * std::sin(time * 30 + f.x * 0.7f + f.age * 0.05f);
            uint32_t hot = mix(rgb(255, 60, 10), rgb(255, 230, 90), fl);
            disc(f.x, f.y, 1.7f, hot);
            if (enh) {
                glow(f.x, f.y, 6, rgb(255, 100, 20), 0.35f);
                // small flame tongue (visual only)
                line(f.x, f.y, f.x + std::sin(time * 18 + f.x) * 0.8f, f.y - 2.2f - fl * 1.5f, rgb(255, 220, 120), 1.0f, 0.35f);
            }
        } else {
            // Liquid dirt blob / mud droplet.
            disc(f.x, f.y, f.resting ? 1.4f : 1.2f, f.color);
            if (enh) disc(f.x, f.y - 0.4f, 0.5f, shade(f.color, 1.3f), 0.35f);
        }
    }
}

void Renderer::drawEffects(const Game& g) {
    bool enh = mode == GfxMode::Enhanced;
    // Particles are visual-only (spawned by game logic events), rendered here.
    for (const Particle& p : g.particles) {
        float a = std::clamp(p.life / std::max(0.001f, p.max), 0.0f, 1.0f);
        disc(p.x, p.y, p.size * 0.6f, p.color, enh ? a : (a > 0.2f ? 1.0f : 0.0f));
    }
    for (const Effect& e : g.effects) {
        float k = std::clamp(e.age / std::max(0.001f, e.life), 0.0f, 1.0f);
        switch (e.type) {
        case Effect::Explosion: {
            // e.r carries radius; e.x2 carries visual style tag (0 normal, 1 small, 2 large/special).
            int style = int(e.x2 + 0.5f);
            float rk = k < 0.25f ? k / 0.25f : 1.0f;
            float r = e.r * (0.30f + 0.70f * rk);
            float a = std::clamp(1.0f - k, 0.0f, 1.0f);
            uint32_t outer = (style == 1) ? rgb(255, 140, 40) : (style == 2 ? rgb(255, 90, 20) : rgb(255, 100, 25));
            uint32_t mid = (style == 2) ? rgb(255, 220, 90) : rgb(255, 200, 70);
            uint32_t hot = (style == 2) ? rgb(255, 255, 245) : rgb(255, 255, 220);
            if (enh) {
                float glowStr = (style == 2 ? 1.15f : (style == 1 ? 0.55f : 0.85f)) * a;
                glow(e.x, e.y, r * (style == 2 ? 2.6f : 2.1f), outer, glowStr);
                disc(e.x, e.y, r, outer, 0.85f * a);
                disc(e.x, e.y, r * 0.72f, mid, 0.9f * a);
                disc(e.x, e.y, r * 0.40f, hot, a);
                if (style == 2) ring(e.x, e.y, r * (0.8f + 0.5f * k), rgb(255, 240, 180), 1.2f, 0.7f * a);
            } else if (k < 0.85f) {
                disc(e.x, e.y, r, rgb(200, 40, 0));
                disc(e.x, e.y, r * 0.7f, rgb(255, 160, 0));
                disc(e.x, e.y, r * 0.35f, rgb(255, 255, 120));
            }
            // smoke puff lingers slightly after fireball (visual only)
            if (enh && style != 1 && k > 0.35f) {
                float smokeA = 0.18f * (1.0f - (k - 0.35f) / 0.65f);
                disc(e.x, e.y - r * 0.25f * k, r * (0.45f + 0.5f * k), rgb(90, 90, 90), smokeA);
            }
            break;
        }
        case Effect::Puff: { float r = e.r * (0.4f + 0.8f * k); disc(e.x, e.y, r, e.color, enh ? 0.6f * (1 - k) : 1.0f * (k < 0.7f)); break; }
        case Effect::Ring: {
            float a = std::clamp(1.0f - k, 0.0f, 1.0f);
            float r = e.r * (0.6f + 1.2f * k);
            ring(e.x, e.y, r, e.color, enh ? 1.5f : 1.0f, a);
            if (enh) glow(e.x, e.y, r * 0.8f, e.color, 0.18f * a);
            break;
        }
        case Effect::Plasma: { float r = e.r * std::min(1.0f, k * 3); if (enh) glow(e.x, e.y, r * 1.5f, e.color, 0.8f * (1 - k)); disc(e.x, e.y, r, e.color, 0.5f * (1 - k)); ring(e.x, e.y, r, rgb(220, 255, 220), 1.5f, 1 - k); break; }
        case Effect::Beam: { float a = 1 - k; line(e.x, e.y, e.x2, e.y2, rgb(255, 255, 255), 2.5f, a); if (enh) line(e.x, e.y, e.x2, e.y2, e.color, 6.0f, 0.35f * a); else line(e.x, e.y, e.x2, e.y2, e.color, 1.0f); break; }
        case Effect::Lightning: {
            float x = e.x, y = e.y; uint32_t seed = uint32_t(e.x * 17);
            while (y < e.y2) { seed = seed * 1103515245u + 12345u; float nx = e.x + ((seed >> 16) % 21) - 10.0f, ny = y + 14; line(x, y, nx, std::min(ny, e.y2), rgb(240, 240, 255), 1.5f, 1 - k); x = nx; y = ny; }
            if (enh) rect(0, 0, FIELD_W, FIELD_H, rgb(255, 255, 255), 0.25f * (1 - k));
            break;
        }
        case Effect::Wedge: {
            float a0 = e.x2 * PI / 180.0f, half = e.y2 * PI / 180.0f;
            for (int s = -6; s <= 6; s++) { float aa = a0 + half * s / 6.0f; line(e.x, e.y, e.x + std::cos(aa) * e.r * std::min(1.0f, k * 4), e.y - std::sin(aa) * e.r * std::min(1.0f, k * 4), e.color, 1.0f, 0.5f * (1 - k)); }
            break;
        }
        case Effect::Chute: break;
        case Effect::Text: {
            int w = textW(e.text, 1) + 8;
            float bx = std::clamp(e.x - w / 2.0f, 2.0f, FIELD_W - w - 2.0f), by = std::max(HUD_H + 14.0f, e.y - 6 - 0.0f);
            rect(bx, by, float(w), 13, rgb(255, 255, 230), 0.92f); frame(bx, by, float(w), 13, rgb(30, 30, 30));
            text(bx + 4, by + 3, e.text, rgb(20, 20, 20), 1, 0, false);
            break;
        }
        }
    }
}

void Renderer::drawScene(const Game& g, float dt) {
    time += dt;
    if (skyKey != g.round * 16 + int(g.roundSky) + int(mode) * 1000) buildSky(g);
    drawTerrain(g);
    // traces (persistent paths)
    if (g.set.tracePaths || true) for (int y = 0; y < FIELD_H; y++) for (int x = 0; x < FIELD_W; x++) {
        uint32_t c = trace[size_t(y) * FIELD_W + x]; if (!c) continue;
        for (int sy = 0; sy < S; sy++) for (int sx = 0; sx < S; sx++) if (!g.terrain.solid(x, y)) px[size_t(y * S + sy) * W + x * S + sx] = c;
    }
    for (size_t i = 0; i < g.tanks.size(); i++) drawTank(g, int(i));
    drawProjectiles(g);
    drawEffects(g);
    // wall indicator: coloured edges as in the original
    uint32_t wc = wallsColor(g.roundWalls);
    float wa = 0.55f + (g.wallFlash > 0 ? 0.45f : 0.0f);
    rect(0, HUD_H, 1, FIELD_H - HUD_H, wc, wa); rect(FIELD_W - 1, HUD_H, 1, FIELD_H - HUD_H, wc, wa);
    if (g.roundWalls != Walls::None && g.roundWalls != Walls::Wrap) rect(0, HUD_H, FIELD_W, 1, wc, wa);
}

static const char* stateKey(State s) {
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

// ------------------------------------------------------------------ HUD
void Renderer::drawHud(const Game& g, int hover) {
    rect(0, 0, FIELD_W, HUD_H, rgb(10, 10, 24), 0.86f);
    rect(0, HUD_H - 1, FIELD_W, 1, rgb(80, 90, 140));
    uint32_t lab = rgb(170, 190, 230), val = rgb(255, 255, 255);
    auto iname=[&](int id){ return (getI18n() && getI18n()->has("item."+std::to_string(id))) ? tr("item."+std::to_string(id)) : std::string(item(id).name); };

    if (g.current >= 0 && g.current < int(g.tanks.size()) && (g.state == State::Aiming || g.state == State::Projectiles || g.state == State::Settling || g.state == State::TurnDelay)) {
        const Tank& t = g.tanks[g.current]; const Player& p = g.players[g.current];
        text(6, 3, tr("hud.power"), lab); text(48, 3, std::to_string(t.power), val);
        text(86, 3, tr("hud.angle"), lab); text(128, 3, std::to_string(t.angle), val);
        text(166, 3, tr("hud.hp"), lab);
        uint32_t hpCol = t.hp > 50 ? rgb(100, 240, 100) : (t.hp > 25 ? rgb(255, 220, 90) : rgb(255, 100, 100));
        text(186, 3, std::to_string(std::max(0, int(std::lround(t.hp)))) + "%", hpCol);
        text(228, 3, "$" + std::to_string(p.money), rgb(120, 255, 140));
        text(FIELD_W / 2.0f + 20, 3, p.name, p.color, 1, 1);
        std::string w = iname(t.weapon);
        int cnt = t.weapon == BABY_MISSILE ? 99 : p.inv[t.weapon];
        text(FIELD_W - 6.0f, 3, w + "  x" + std::to_string(cnt), val, 1, 2);

        std::string sh = t.shieldType >= 0 ? iname(t.shieldType) + " " + std::to_string(int(100 * t.shieldEnergy / std::max(1, shieldStrength(t.shieldType)))) + "%" : tr("common.none");
        std::string gd = t.guidance >= 0 ? iname(t.guidance) : tr("common.none");
        char buf[256];
        std::snprintf(buf, sizeof buf, "%s:%d  %s:%d  %s:%d%s  %s:%s  %s:%s  %s:%d%s  %s:%d",
            tr("hud.max").c_str(), t.maxPower(), tr("hud.bat").c_str(), p.inv[BATTERY], tr("hud.para").c_str(), p.inv[PARACHUTE], (p.inv[PARACHUTE] ? (t.chute ? tr("hud.on").c_str() : tr("hud.off").c_str()) : ""),
            tr("hud.shield").c_str(), sh.c_str(), tr("hud.guid").c_str(), gd.c_str(), tr("hud.trig").c_str(), p.inv[CONTACT_TRIGGER], t.trigger ? tr("hud.on").c_str() : "", tr("hud.fuel").c_str(), t.fuel);
        text(6, 14, buf, rgb(200, 210, 240));
    }

    // wind indicator + environment
    uint32_t wcol = rgb(120, 200, 255);
    if (g.wind == 0) text(FIELD_W - 6.0f, HUD_H + 4, tr("hud.no_wind"), wcol, 1, 2);
    else {
        std::string s = std::string(g.wind < 0 ? "<< " : "") + tr("hud.wind") + " " + std::to_string(std::abs(g.wind)) + (g.wind > 0 ? " >>" : "");
        text(FIELD_W - 6.0f, HUD_H + 4, s, wcol, 1, 2);
        float cx = FIELD_W - 74.0f, cy = HUD_H + 20, lenw = std::min(60.0f, std::abs(g.wind) / 500.0f * 60 + 6) * (g.wind < 0 ? -1 : 1);
        line(cx - lenw / 2, cy, cx + lenw / 2, cy, wcol, 1.5f); line(cx + lenw / 2, cy, cx + lenw / 2 - (g.wind < 0 ? -4 : 4), cy - 3, wcol); line(cx + lenw / 2, cy, cx + lenw / 2 - (g.wind < 0 ? -4 : 4), cy + 3, wcol);
    }
    char env[96];
    std::snprintf(env, sizeof env, "%s %.2f", tr("hud.gravity").c_str(), g.set.gravity);
    text(6, HUD_H + 4, env, rgb(180, 220, 180));
    text(110, HUD_H + 4, tr("hud.round") + " " + std::to_string(g.round) + "/" + std::to_string(g.set.rounds), rgb(200, 200, 160));
    text(FIELD_W / 2.0f, HUD_H + 4, tr(stateKey(g.state)), rgb(255, 235, 150), 1, 1);
    if (!g.log.empty()) text(FIELD_W / 2.0f, FIELD_H - 12.0f, g.log, rgb(255, 255, 200), 1, 1);

    // name/HP labels over tanks
    for (size_t i = 0; i < g.tanks.size(); i++) {
        const Tank& t = g.tanks[i];
        if (!t.alive) continue;
        if (int(i) == hover || int(i) == g.current || g.tanks.size() <= 6) {
            std::string label = g.players[i].name + " " + std::to_string(std::max(0, int(std::lround(t.hp))));
            if (t.shieldEnergy > 0) label += " [" + std::to_string(int(100 * t.shieldEnergy / std::max(1, shieldStrength(t.shieldType)))) + "%]";
            text(t.x, t.y - 22, label, g.players[i].color, 1, 1);
        }
        if (int(i) == g.current && g.state == State::Aiming) { float bx = t.x, by = t.y - 31 + 2 * std::sin(time * 6); line(bx - 3, by - 4, bx, by, rgb(255, 255, 255)); line(bx + 3, by - 4, bx, by, rgb(255, 255, 255)); }
    }
}

} // namespace se
