// Reading the player's disc files: .one archives (PRS) and RenderWare texture dictionaries.
#pragma once

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <functional>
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
// A texture as the game has it in memory: its texels, without the smaller images, and its palette.
struct RawTexture {
    uint32_t w, h, format;
    const uint8_t* texels;
    uint32_t size;
    const uint8_t* palette;
    uint32_t palette_size;
};
// The bytes of a texture's texels, which go in tiles. 0: not a format of the console.
uint32_t TexelBytes(uint32_t format, uint32_t w, uint32_t h);
// Every texture of a .txd, or of those in a .one.
void EachTexture(const std::filesystem::path& file, const std::function<void(const RawTexture&)>& fn);
// A title word's colours onto the reference title palette.
bool TitleNormalize(std::vector<uint8_t>& rgba);  // menu_title_font.cpp

}  // namespace sh::disc
