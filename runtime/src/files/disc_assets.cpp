// The player's disc files: .one archives (PRS) and RenderWare texture dictionaries.
#include "disc_assets.h"

#include "bytes.h"
#include "platform.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#ifndef _WIN32
#include <strings.h>
#define _strnicmp strncasecmp
#endif

namespace gxruntime::gxcore {
std::vector<std::uint8_t> decode_texture(std::uint32_t format, std::uint32_t width, std::uint32_t height,
                                         const std::uint8_t* data, std::size_t size);
std::vector<std::uint8_t> decode_ci(std::uint32_t format, std::uint32_t width, std::uint32_t height,
                                    const std::uint8_t* data, std::size_t size, std::uint32_t tlut_format,
                                    std::uint32_t tlut_entries, const std::uint8_t* tlut_data, std::size_t tlut_size);
}  // namespace gxruntime::gxcore

namespace sh::disc {

std::vector<uint8_t> ReadAll(const std::filesystem::path& p) {
    std::vector<uint8_t> v;
    if (FILE* f = sh::plat::Fopen(p, "rb")) {
        std::fseek(f, 0, SEEK_END);
        const long n = std::ftell(f);
        std::fseek(f, 0, SEEK_SET);
        if (n > 0) {
            v.resize(size_t(n));
            if (std::fread(v.data(), 1, v.size(), f) != v.size())
                v.clear();
        }
        std::fclose(f);
    }
    return v;
}

// SEGA PRS (LZ77) decompression.
bool Prs(const uint8_t* s, size_t n, std::vector<uint8_t>& out) {
    size_t i = 0;
    uint32_t bits = 0;
    int nb = 0;
    bool bad = false;
    auto byte = [&]() -> uint32_t {
        if (i >= n) {
            bad = true;
            return 0;
        }
        return s[i++];
    };
    auto bit = [&]() -> uint32_t {
        if (nb == 0)
            bits = byte(), nb = 8;
        const uint32_t b = bits & 1u;
        bits >>= 1, --nb;
        return b;
    };
    while (!bad) {
        if (bit()) {
            out.push_back(uint8_t(byte()));
            continue;
        }
        int64_t off;
        size_t len;
        if (bit()) {
            const uint32_t lo = byte();
            const uint32_t hi = byte();
            const uint32_t v = lo | (hi << 8);
            if (v == 0)
                return !bad;
            off = int64_t(v >> 3) - 0x2000;
            len = v & 7u;
            len = len == 0 ? size_t(byte()) + 1 : len + 2;
        } else {
            const uint32_t b1 = bit();
            const uint32_t b0 = bit();
            len = ((b1 << 1) | b0) + 2;
            off = int64_t(byte()) - 0x100;
        }
        if (-off > int64_t(out.size()))
            return false;
        for (size_t k = 0; k < len; ++k) {
            const uint8_t c = out[size_t(int64_t(out.size()) + off)];
            out.push_back(c);
        }
    }
    return false;
}

namespace {
// The files of a Heroes .one archive (name table, then PRS-compressed entries): their names, up to 64 letters, and what is
// packed, until `fn` returns true.
template <class Fn>
bool EachFile(const std::vector<uint8_t>& one, Fn fn) {
    if (one.size() < 0x18 || Le32(&one[0x0C]) != 1u)
        return false;
    const size_t names = Le32(&one[0x10]);
    size_t p = 0x18 + names;
    while (p + 12 <= one.size()) {
        const uint32_t idx = Le32(&one[p]), size = Le32(&one[p + 4]);
        p += 12;
        if (p + size > one.size())
            return false;
        const size_t at = 0x18 + size_t(idx) * 64;
        if (at + 64 <= 0x18 + names && fn((const char*)&one[at], one.data() + p, size))
            return true;
        p += size;
    }
    return false;
}
}  // namespace

bool OneFile(const std::vector<uint8_t>& one, const char* name, std::vector<uint8_t>& out) {
    bool ok = false;
    EachFile(one, [&](const char* file, const uint8_t* packed, size_t size) {
        if (_strnicmp(file, name, 64) != 0)
            return false;
        ok = Prs(packed, size, out);
        return true;
    });
    return ok;
}

namespace {

// GX's texture formats that the game's dictionaries use.
enum Format : uint32_t { kI4 = 0, kI8 = 1, kIa4 = 2, kRgb565 = 4, kRgb5a3 = 5, kRgba8 = 6, kC4 = 8, kC8 = 9, kCmpr = 14 };

struct Texture {
    uint32_t w, h, format, colours;        // colours: of the palette, 0 without one
    uint32_t tile_w, tile_h;
    const uint8_t *record, *palette, *texels;
    size_t size;                           // of the texels, without the smaller images that follow
};

constexpr size_t kPalette = 0x68;  // of a texture's record

// The records of the textures of a RenderWare dictionary, until `fn` returns true. A chunk is a type, a size and a version,
// then what it has: the dictionary's has a chunk for each texture, and that one a chunk with its record.
template <class Fn>
void EachRecord(const std::vector<uint8_t>& txd, Fn fn) {
    constexpr uint32_t kRecord = 1u, kTexture = 0x15u, kDictionary = 0x16u;
    constexpr size_t kChunkHeader = 12;
    constexpr uint8_t kGameCube = 6;
    for (size_t p = 0; p + kChunkHeader <= txd.size();) {
        const uint32_t type = Le32(&txd[p]), size = Le32(&txd[p + 4]);
        p += kChunkHeader;
        if (type == kDictionary || type == kTexture)
            continue;  // next, the chunks it has
        if (size > txd.size() - p)
            return;
        if (type == kRecord && size > kPalette + 4 && txd[p + 3] == kGameCube && fn(&txd[p], size))
            return;
        p += size;
    }
}

bool Find(const std::vector<uint8_t>& txd, const char* name, Texture* t) {
    constexpr size_t kName = 0x18;
    uint32_t size = 0;
    const uint8_t* record = nullptr;
    EachRecord(txd, [&](const uint8_t* r, uint32_t bytes) {
        if (_strnicmp((const char*)r + kName, name, 32) != 0)
            return false;
        record = r, size = bytes;
        return true;
    });
    if (record == nullptr)
        return false;
    const uint32_t format = record[0x62];
    const bool half = format == kC4 || format == kCmpr;  // a byte has two texels
    const bool direct = format == kRgb565 || format == kRgb5a3;
    if (!half && !direct && format != kC8)
        return false;
    *t = {.w = Be16(record + 0x5C), .h = Be16(record + 0x5E), .format = format,
          .colours = format == kC4 ? 16u : format == kC8 ? 256u : 0u,
          .tile_w = direct ? 4u : 8u, .tile_h = half ? 8u : 4u, .record = record, .palette = record + kPalette};
    const size_t w = (t->w + t->tile_w - 1) / t->tile_w * t->tile_w, h = (t->h + t->tile_h - 1) / t->tile_h * t->tile_h;
    t->size = half ? w * h / 2 : direct ? w * h * 2 : w * h;
    const size_t at = kPalette + size_t(t->colours) * 2;  // the size of all the images, and then they come
    t->texels = record + at + 4;
    return t->size != 0 && at + 4 + t->size <= size && Be32(record + at) >= t->size;
}

void Rgb565(uint32_t v, uint8_t* d) {
    d[0] = uint8_t(((v >> 11) & 31) * 255 / 31);
    d[1] = uint8_t(((v >> 5) & 63) * 255 / 63);
    d[2] = uint8_t((v & 31) * 255 / 31);
    d[3] = 255;
}

void Rgb5a3(uint32_t v, uint8_t* d) {
    if (v & 0x8000u) {
        d[0] = uint8_t(((v >> 10) & 31) * 255 / 31), d[1] = uint8_t(((v >> 5) & 31) * 255 / 31);
        d[2] = uint8_t((v & 31) * 255 / 31), d[3] = 255;
    } else {
        d[0] = uint8_t(((v >> 8) & 15) * 17), d[1] = uint8_t(((v >> 4) & 15) * 17);
        d[2] = uint8_t((v & 15) * 17), d[3] = uint8_t(((v >> 12) & 7) * 255 / 7);
    }
}

bool Decode(const Texture& t, Tex& out) {
    if (t.format == kCmpr)
        return false;
    uint8_t palette[256][4];
    for (uint32_t i = 0; i < t.colours; ++i)
        Rgb5a3(Be16(t.palette + i * 2), palette[i]);
    out.w = t.w, out.h = t.h;
    out.rgba.assign(size_t(t.w) * t.h * 4, 0);
    size_t i = 0;  // the texels are in tiles, one after another
    for (uint32_t ty = 0; ty < t.h; ty += t.tile_h)
        for (uint32_t tx = 0; tx < t.w; tx += t.tile_w)
            for (uint32_t y = ty; y < ty + t.tile_h; ++y)
                for (uint32_t x = tx; x < tx + t.tile_w; ++x, ++i) {
                    if (x >= t.w || y >= t.h)
                        continue;
                    uint8_t* to = &out.rgba[(size_t(y) * t.w + x) * 4];
                    if (t.format == kRgb565)
                        Rgb565(Be16(t.texels + i * 2), to);
                    else if (t.format == kRgb5a3)
                        Rgb5a3(Be16(t.texels + i * 2), to);
                    else if (t.format == kC8)
                        std::memcpy(to, palette[t.texels[i]], 4);
                    else
                        std::memcpy(to, palette[(i & 1) ? t.texels[i / 2] & 15 : t.texels[i / 2] >> 4], 4);
                }
    return true;
}

}  // namespace

uint32_t TexelBytes(uint32_t format, uint32_t w, uint32_t h) {
    if (format > kCmpr)
        return 0;
    const bool half = format == kI4 || format == kC4 || format == kCmpr;  // a byte has two texels
    const bool whole = format == kI8 || format == kIa4 || format == kC8;
    const uint32_t tile_w = half || whole ? 8 : 4, tile_h = half ? 8 : 4;
    return (w + tile_w - 1) / tile_w * ((h + tile_h - 1) / tile_h) * (format == kRgba8 ? 64 : 32);
}

void EachTexture(const std::filesystem::path& file, const std::function<void(const RawTexture&)>& fn) {
    const auto dictionary = [&fn](const std::vector<uint8_t>& txd) {
        EachRecord(txd, [&fn](const uint8_t* record, uint32_t bytes) {
            const uint32_t w = Be16(record + 0x5C), h = Be16(record + 0x5E), format = record[0x62];
            const uint32_t palette = format == kC4 ? 32u : format == kC8 ? 512u : 0u;
            const uint32_t size = TexelBytes(format, w, h);
            const size_t at = kPalette + palette + 4;  // the size of all the images, and then they come
            if (size != 0 && at + size <= bytes)
                fn({w, h, format, record + at, size, palette != 0 ? record + kPalette : nullptr, palette});
            return false;
        });
    };
    const auto extension = file.extension();
    if (extension == ".txd") {
        dictionary(ReadAll(file));
    } else if (extension == ".one") {
        EachFile(ReadAll(file), [&dictionary](const char* name, const uint8_t* packed, size_t size) {
            std::vector<uint8_t> txd;
            const size_t letters = strnlen(name, 64);
            if (letters > 4 && _strnicmp(name + letters - 4, ".txd", 4) == 0 && Prs(packed, size, txd))
                dictionary(txd);
            return false;
        });
    }
}

bool TxdTexture(const std::vector<uint8_t>& txd, const char* name, Tex& out) {
    Texture t;
    return Find(txd, name, &t) && Decode(t, out);
}

// The RGBA is the texture hook's own (gxcore, with the texture's own palette format): its colours differ from
// TxdTexture's by a step here and there, and what is built from it has to match the game's texture exactly.
bool TxdTexels(const std::vector<uint8_t>& txd, const char* name, Tex& out, std::vector<uint8_t>& texels) {
    Texture t;
    if (!Find(txd, name, &t))
        return false;
    texels.assign(t.texels, t.texels + t.size);
    const uint32_t palette_format = std::min<uint32_t>(t.record[0x63], 2u);  // IA8, RGB565, RGB5A3
    std::vector<uint8_t> rgba =
        t.colours != 0 ? gxruntime::gxcore::decode_ci(t.format, t.w, t.h, texels.data(), texels.size(), palette_format,
                                                      t.colours, t.palette, size_t(t.colours) * 2)
                       : gxruntime::gxcore::decode_texture(t.format, t.w, t.h, texels.data(), texels.size());
    if (rgba.size() == size_t(t.w) * t.h * 4)
        out = {t.w, t.h, std::move(rgba)};
    else if (!Decode(t, out))
        out = {t.w, t.h, {}};
    return true;
}

}  // namespace sh::disc
