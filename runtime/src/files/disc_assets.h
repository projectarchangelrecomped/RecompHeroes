// Reading the player's disc files: .one archives (PRS) and RenderWare texture dictionaries.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace sh::disc {

struct Tex {
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> rgba;
};

std::vector<uint8_t> ReadAll(const std::filesystem::path& p);  // empty on error
bool Prs(const uint8_t* src, size_t n, std::vector<uint8_t>& out);
bool OneFile(const std::vector<uint8_t>& one, const char* name, std::vector<uint8_t>& out);
bool TxdTexture(const std::vector<uint8_t>& txd, const char* name, Tex& out);  // not CMPR
// Also the GX texels as the game uploads them: the texture hook knows a texture by their hash.
bool TxdTexels(const std::vector<uint8_t>& txd, const char* name, Tex& out, std::vector<uint8_t>& texels);
// A title word's colours onto the reference title palette.
bool TitleNormalize(std::vector<uint8_t>& rgba);  // menu_title_font.cpp

}  // namespace sh::disc
