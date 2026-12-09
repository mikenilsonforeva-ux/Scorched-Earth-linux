#pragma once
#include <cstdint>
#include <string>

namespace se {
struct Glyph5x7 { uint8_t col[5]; };
const Glyph5x7* glyph5x7(uint32_t cp);
int decodeUtf8(const std::string& s, size_t& i, uint32_t& cp);
int textWidth5x7(const std::string& s, int scale);
} // namespace se
