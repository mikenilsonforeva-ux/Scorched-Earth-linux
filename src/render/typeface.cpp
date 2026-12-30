#include "typeface.h"
#include <ft2build.h>
#include FT_FREETYPE_H

namespace se {

Typeface::~Typeface() {
    for (void* f : face) if (f) FT_Done_Face(static_cast<FT_Face>(f));
    if (lib) FT_Done_FreeType(static_cast<FT_Library>(lib));
}

bool Typeface::load(const std::string& dir) {
    FT_Library l = nullptr;
    if (FT_Init_FreeType(&l)) return false;
    lib = l;
    const char* files[2] = {"/JetBrainsMono-Light.ttf", "/JetBrainsMono-Regular.ttf"};
    for (int i = 0; i < 2; i++) {
        FT_Face f = nullptr;
        if (FT_New_Face(l, (dir + files[i]).c_str(), 0, &f)) return false;
        face[i] = f;
    }
    return true;
}

bool Typeface::has(uint32_t cp) const {
    for (void* f : face) if (!f || !FT_Get_Char_Index(static_cast<FT_Face>(f), cp)) return false;
    return true;
}

const Typeface::Glyph& Typeface::glyph(Weight w, int emPx, uint32_t cp) {
    const uint64_t key = (uint64_t(w) << 48) | (uint64_t(emPx) << 32) | cp;
    auto it = cache.find(key);
    if (it != cache.end()) return it->second;
    Glyph g;
    FT_Face f = static_cast<FT_Face>(face[w]);
    FT_Set_Pixel_Sizes(f, 0, FT_UInt(emPx));
    // Light hinting snaps stems vertically only, so advances and letter shapes are preserved.
    if (!FT_Load_Char(f, cp, FT_LOAD_RENDER | FT_LOAD_TARGET_LIGHT)) {
        const FT_Bitmap& b = f->glyph->bitmap;
        g.left = f->glyph->bitmap_left; g.top = f->glyph->bitmap_top;
        g.w = int(b.width); g.h = int(b.rows);
        for (int y = 0; y < g.h; y++) g.a.insert(g.a.end(), b.buffer + y * b.pitch, b.buffer + y * b.pitch + g.w);
    }
    return cache.emplace(key, std::move(g)).first->second;
}

} // namespace se
