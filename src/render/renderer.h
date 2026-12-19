#pragma once
#include "../core/game.h"
#include <string>
#include <vector>

namespace se {

// Software renderer into a 32-bit ARGB framebuffer. All coordinates are logical (FIELD_W x FIELD_H);
// the framebuffer is S times larger (Classic: 1, Enhanced: 2). The SDL layer only uploads the pixels.
class Renderer {
public:
    int S = 2, W = FIELD_W * 2, H = FIELD_H * 2;
    GfxMode mode = GfxMode::Enhanced;
    ScreenRes resolution = ScreenRes::HD720;
    FontQuality fontQuality = FontQuality::Standard;
    DetailQuality tankDetail = DetailQuality::Standard;
    DetailQuality terrainDetail = DetailQuality::Standard;
    std::vector<uint32_t> px;
    float time = 0;

    Renderer() { setPresentation(GfxMode::Enhanced, ScreenRes::HD720, FontQuality::Standard, DetailQuality::Standard, DetailQuality::Standard); }
    void setMode(GfxMode m); // legacy
    void setPresentation(GfxMode m, ScreenRes res, FontQuality font, DetailQuality tank, DetailQuality terrain);
    const uint32_t* pixels() const { return px.data(); }

    // primitives
    void clear(uint32_t c);
    void rect(float x, float y, float w, float h, uint32_t c, float alpha = 1.0f);
    void frame(float x, float y, float w, float h, uint32_t c, float alpha = 1.0f);
    void line(float x0, float y0, float x1, float y1, uint32_t c, float thick = 1.0f, float alpha = 1.0f);
    void disc(float cx, float cy, float r, uint32_t c, float alpha = 1.0f);
    void ring(float cx, float cy, float r, uint32_t c, float thick = 1.0f, float alpha = 1.0f);
    void glow(float cx, float cy, float r, uint32_t c, float strength);
    void text(float x, float y, const std::string& s, uint32_t c, int scale = 1, int align = 0, bool shadow = true);
    int textW(const std::string& s, int scale = 1) const;
    void blendPx(int x, int y, uint32_t c, float a);

    // game scene
    void drawScene(const Game& g, float dt);
    void drawHud(const Game& g, int hoverTank = -1);
    void clearTraces();
    void drawTank(const Game& g, int i);
    void drawBackdrop(uint32_t top, uint32_t bottom);   // for menu screens: animated sky

private:
    std::vector<uint32_t> sky;
    std::vector<uint32_t> trace;          // persistent trace layer (logical resolution)
    int skyKey = -1;
    void buildSky(const Game& g);
    void drawTerrain(const Game& g);
    void drawEffects(const Game& g);
    void drawProjectiles(const Game& g);
};

const char* skyName(Sky s);
const char* wallsName(Walls w);
uint32_t wallsColor(Walls w);

} // namespace se
