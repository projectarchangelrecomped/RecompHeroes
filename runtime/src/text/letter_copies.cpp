// The smaller copies of the pictures of the letters. RenderWare makes them every time a stage starts, while the loading
// screen waits: most of a stop of 80 ms. The same sums in the same order, so they come out the same to the last bit.
#include "ppc_recomp_shared.h"
#include "runtime.h"

#include <algorithm>
#include <array>
#include <cstring>

namespace sh {
namespace {
using Colour = std::array<float, 4>;  // red, green, blue and opacity, from 0 to 1

constexpr float kByte = 1.0f / 255.0f;
constexpr float kFixed = 1.0f / 65536.0f;  // positions come in 65536ths of a pixel

void Scale(Colour& c, float by) {
    for (float& part : c)
        part *= by;
}

void Add(Colour& c, const Colour& other) {
    for (size_t i = 0; i < c.size(); i++)
        c[i] += other[i];
}

Colour ReadColour(const uint8_t* rgba) { return {rgba[0] * kByte, rgba[1] * kByte, rgba[2] * kByte, rgba[3] * kByte}; }

// The average between two positions of what at(n) gives for each pixel n: those at the ends count for the part inside.
template <class At>
Colour Average(int32_t from, int32_t to, At at) {
    const int32_t first = from >> 16, last = to >> 16;
    const float length = float(to - from) * kFixed;
    Colour sum = at(first);
    Scale(sum, first == last ? length : float(((first + 1) << 16) - from) * kFixed);
    for (int32_t n = first + 1; n < last; n++)
        Add(sum, at(n));
    if (const int32_t rest = to & 0xFFFF; first != last && rest != 0) {
        Colour end = at(last);
        Scale(end, float(rest) * kFixed);
        Add(sum, end);
    }
    Scale(sum, 1.0f / length);
    return sum;
}

// RenderWare's RwImage.
struct Picture {
    uint32_t address;

    game::Value<uint32_t> width() const { return {address + 4u}; }
    game::Value<uint32_t> height() const { return {address + 8u}; }
    game::Value<uint32_t> bits() const { return {address + 0xCu}; }  // of each pixel: 4 and 8 are numbers of the palette
    game::Value<uint32_t> row_size() const { return {address + 0x10u}; }
    game::Value<uint32_t> pixels() const { return {address + 0x14u}; }
    game::Value<uint32_t> palette() const { return {address + 0x18u}; }
};

// Gives do_it each pixel of a picture, row by row: where it is, its 4 bytes and whether the one before had the same.
template <class DoIt>
void ForEachPixel(Picture picture, DoIt do_it) {
    const uint32_t width = picture.width(), height = picture.height(), bits = picture.bits(), palette = picture.palette();
    if (bits != 4u && bits != 8u && bits != 32u)
        return;
    uint32_t before = 0;
    for (uint32_t y = 0; y < height; y++) {
        const uint8_t* const row = GuestPtr(picture.pixels() + y * picture.row_size());
        for (uint32_t x = 0; x < width; x++) {
            const uint8_t* const rgba = bits == 32u ? row + x * 4u : GuestPtr(palette + row[x] * 4u);
            uint32_t colour;
            std::memcpy(&colour, rgba, sizeof colour);
            do_it(x, y, rgba, colour == before && x + y != 0);
            before = colour;
        }
    }
}

// The tree that the palette of a copy comes from: each branch has 16 ways, one bit of red, green, blue and opacity.
struct ColourTree {
    uint32_t counter, root = Read32(counter + 8u), depth = game::Value<uint8_t>{0x8042BE60u};

    uint32_t WayTo(const uint8_t* rgba) const {  // 4 bits for each level, the first the lowest
        constexpr uint32_t kSpreadBits = 0x803ED718u;  // of a byte: one bit in each 4
        uint32_t way = 0;
        for (uint32_t i = 0; i < 4u; i++)
            way |= Read32(kSpreadBits + (rgba[i] >> (8u - depth)) * 4u) << (3u - i);
        return way;
    }
    uint32_t Leaf(uint32_t way) const {
        uint32_t leaf = root;
        for (uint32_t level = 0; level < depth && leaf != 0; level++)
            leaf = Read32(leaf + (way >> (level * 4u) & 15u) * 4u);
        return leaf;
    }
};
}  // namespace
}  // namespace sh

// (picture, left, right, top, bottom, colour): the average of that part of a picture of 32 bits.
void wrap_fn_801A20A4(PPCContext& ctx, uint8_t* base) {
    using namespace sh;
    const Picture picture{ctx.r[3]};
    const int32_t left = int32_t(ctx.r[4]), right = int32_t(ctx.r[5]);
    const uint32_t row_size = picture.row_size(), pixels = picture.pixels();
    const Colour colour = Average(int32_t(ctx.r[6]), int32_t(ctx.r[7]), [&](int32_t y) {
        const uint8_t* const row = GuestPtr(pixels + uint32_t(y) * row_size);
        return Average(left, right, [&](int32_t x) { return ReadColour(row + x * 4); });
    });
    for (uint32_t i = 0; i < 4u; i++)
        ppc_stfs(base, ctx.r[8] + i * 4u, colour[i]);
}

// (counter, picture, weight): adds the colours of a picture to the tree. A leaf keeps the weight, the four sums and that of
// the squares.
void wrap_fn_801A579C(PPCContext& ctx, uint8_t* base) {
    using namespace sh;
    const ColourTree tree{ctx.r[3]};
    const float weight = float(ctx.f[1]);
    uint32_t leaf = 0;
    Colour colour{};
    double squares = 0;
    ForEachPixel(Picture{ctx.r[4]}, [&](uint32_t, uint32_t, const uint8_t* rgba, bool same) {
        if (!same) {
            const uint32_t way = tree.WayTo(rgba);
            leaf = tree.Leaf(way);
            if (leaf == 0) {  // the game makes it
                ctx.r[3] = tree.counter;
                ctx.r[4] = tree.root;
                ctx.r[5] = way;
                ctx.r[6] = tree.depth;
                sub_801A54BC(ctx, base);
                leaf = ctx.r[3];
            }
            colour = ReadColour(rgba);
            Scale(colour, weight);
            const auto [r, g, b, a] = colour;
            squares = double(weight) * float(double(a) * a + float(double(b) * b + float(double(r) * r + g * g)));
        }
        const auto add = [&](uint32_t at, double value) { ppc_stfs(base, leaf + at, ppc_lfs(base, leaf + at) + value); };
        add(0u, weight);
        for (uint32_t i = 0; i < 4u; i++)
            add(4u + i * 4u, colour[i]);
        add(0x14u, squares);
    });
}

// (numbers, bytes of a row, bits of each, two in a byte, counter, picture): the number in the palette of each pixel's colour,
// which its leaf of the tree has.
void wrap_fn_801A7194(PPCContext& ctx, uint8_t*) {
    using namespace sh;
    const uint32_t numbers = ctx.r[3], row_size = ctx.r[4];
    const bool two_in_a_byte = ctx.r[5] == 4u && ctx.r[6] != 0u;
    const ColourTree tree{ctx.r[7]};
    uint8_t number = 0;
    ForEachPixel(Picture{ctx.r[8]}, [&](uint32_t x, uint32_t y, const uint8_t* rgba, bool same) {
        if (!same)
            number = *GuestPtr(tree.Leaf(tree.WayTo(rgba)) + 0x18u);
        uint8_t& out = *GuestPtr(numbers + y * row_size + (two_in_a_byte ? x / 2u : x));
        if (!two_in_a_byte)
            out = number;
        else if (x % 2u == 0)
            out = uint8_t((out & 0xF0) | (number & 0xF));
        else
            out = uint8_t((out & 0xF) | number << 4);
    });
}
