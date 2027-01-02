#pragma once
#include "layout.h"
#include "typeface.h"
#include "soil.h"
#include <memory>
#include "../core/game.h"
#include <string>
#include <vector>

namespace se {

// Software renderer into a 32-bit ARGB framebuffer. All coordinates are logical (FIELD_W x FIELD_H);
// the framebuffer is S times larger (Classic: 1, Enhanced: 2). The SDL layer only uploads the pixels.
// Rendering is strictly read-only with respect to Game: physics, RNG, terrain and AI are never touched.
class Renderer {
public:
    int S = 2, W = FIELD_W * 2, H = FIELD_H * 2;
    GfxMode mode = GfxMode::Enhanced;
    ScreenRes resolution = ScreenRes::HD720;
    FontQuality fontQuality = FontQuality::Standard;
    DetailQuality tankDetail = DetailQuality::Standard;
    DetailQuality terrainDetail = DetailQuality::Standard;
    FxQuality fxQuality = FxQuality::Standard;
    bool atmosphere = true;
    std::vector<uint32_t> px;
    float time = 0;

    Renderer() { setPresentation(GfxMode::Enhanced, ScreenRes::HD720, FontQuality::Standard, DetailQuality::Standard, DetailQuality::Standard); }
    void setMode(GfxMode m); // legacy
    void setPresentation(GfxMode m, ScreenRes res, FontQuality font, DetailQuality tank, DetailQuality terrain,
                         FxQuality fx = FxQuality::Standard, bool atm = true);
    const uint32_t* pixels() const { return px.data(); }

    // primitives
    void clear(uint32_t c);
    void rect(float x, float y, float w, float h, uint32_t c, float alpha = 1.0f);
    void frame(float x, float y, float w, float h, uint32_t c, float alpha = 1.0f);
    void roundRect(float x, float y, float w, float h, float r, uint32_t c, float alpha = 1.0f);
    void line(float x0, float y0, float x1, float y1, uint32_t c, float thick = 1.0f, float alpha = 1.0f);
    void dashLine(float x0, float y0, float x1, float y1, uint32_t c, float dash = 3.0f, float alpha = 1.0f);
    void disc(float cx, float cy, float r, uint32_t c, float alpha = 1.0f);
    void ring(float cx, float cy, float r, uint32_t c, float thick = 1.0f, float alpha = 1.0f);
    void glow(float cx, float cy, float r, uint32_t c, float strength);
    void text(float x, float y, const std::string& s, uint32_t c, int scale = 1, int align = 0, bool shadow = true);
    int textW(const std::string& s, int scale = 1) const;
    void blendPx(int x, int y, uint32_t c, float a);

    // typography
    struct IRect { int x, y, w, h; };
    bool loadFonts(const std::string& dir);          // without fonts the built-in 5x7 bitmap font is used
    Typeface* typeface() const { return face.get(); }
    void setTextWeight(Typeface::Weight w) { weight = w; }
    // User-selected size per group (1 = original). textScale applies to text()/textW() calls made
    // by the caller; drawHud switches to the HUD and tank-name values itself.
    float textScale = 1.0f, hudTextScale = 1.0f, tankTextScale = 1.0f;
    // Optional transparent layer at the on-screen size, so glyphs are never resampled.
    // 0x0 (the default) draws text straight into the framebuffer.
    void setTextLayer(int w, int h);
    void beginText();                                // call once per frame, before any drawing
    const std::vector<uint32_t>& textLayer() const { return layer; }
    std::vector<IRect> textDirty() const;            // layer areas that changed since the last frame
    int layerW() const { return lw; }

    // game scene
    void drawScene(const Game& g, float dt);
    void drawSpeech(const Game& g, std::vector<Box> taken);
    void drawHud(const Game& g, int hoverTank = -1, const std::vector<Box>& extraBlocked = {});
    void clearTraces();
    void drawTank(const Game& g, int i);
    void drawBackdrop(uint32_t top, uint32_t bottom);   // for menu screens: animated sky

private:
    Soil soil;
    std::shared_ptr<Typeface> face;
    Typeface::Weight weight = Typeface::Regular;
    std::vector<uint32_t> layer;
    int lw = 0, lh = 0;
    std::vector<IRect> boxes, oldBoxes;              // text areas of this and the previous frame
    void occludeText(float x, float y, float w, float h, float alpha);
    void vectorText(float x, float y, const std::string& s, uint32_t c, int scale, bool shadow);
    std::vector<uint32_t> sky;          // cached static sky gradient for the current round
    std::vector<uint32_t> base;         // cached sky + terrain; copied each frame (big CPU win)
    std::vector<uint32_t> prevTerrain;  // last rendered terrain cells for dirty-rect updates
    std::vector<float> cellNoise;       // precomputed deterministic noise (logical resolution)
    std::vector<float> macroNoise;      // precomputed coarse smooth noise (1/4 resolution)
    std::vector<float> cellShade;       // per-cell relief/lighting field, interpolated at framebuffer resolution
    std::vector<int> surfaceRow;        // topmost solid cell per column (-1 if empty), cached for surface details
    std::vector<int> traceCells;        // indices of non-zero persistent trace cells
    std::vector<int> colCx, colX0, colX1; // precomputed bilinear column indices at framebuffer resolution
    std::vector<float> colFu, colWu0;   // precomputed bilinear column weights
    std::vector<float> shotFlash;       // visual-only muzzle flash / recoil timer per tank
    std::string lastLog;                // visual-only log toast fade state
    float logFade = 0;
    size_t prevProjCount = 0;           // visual-only projectile count from previous frame
    uint64_t baseKey = 0;
    uint64_t terrainHash = 0;
    std::vector<uint32_t> trace;        // persistent trace layer (logical resolution)
    int skyKey = -1;
    void buildSky(const Game& g);
    void buildBase(const Game& g);
    void drawAtmosphere(const Game& g);
    void computeCellShade(const Terrain& t, int cx0, int cy0, int cx1, int cy1);
    void updateSurfaceRow(const Terrain& t, int cx0, int cx1);
    void updateShotFx(const Game& g, float dt);
    void drawTerrain(const Game& g, int cx0, int cy0, int cx1, int cy1);
    void drawEffects(const Game& g);
    void drawProjectiles(const Game& g);
};

const char* skyName(Sky s);
const char* wallsName(Walls w);
uint32_t wallsColor(Walls w);

} // namespace se
