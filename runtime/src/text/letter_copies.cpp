// The smaller copies of the pictures of the letters. RenderWare makes them every time a stage starts, while the loading
// screen waits: most of a stop of 80 ms. The same sums in the same order, so they come out the same to the last bit.
#include "ppc_recomp_shared.h"
#include "runtime.h"

#include <algorithm>
#include <array>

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

// (counter, picture, weight): adds the colours of a picture to the tree that the palette of its copy comes from. Each branch
// has 16 ways, one bit of red, green, blue and opacity; its leaf keeps the weight, the four sums and that of the squares.
void wrap_fn_801A579C(PPCContext& ctx, uint8_t* base) {
    using namespace sh;
    constexpr uint32_t kDepth = 0x8042BE60u, kSpreadBits = 0x803ED718u;  // of a byte: one bit in each 4
    const Picture picture{ctx.r[4]};
    const uint32_t counter = ctx.r[3], root = Read32(counter + 8u), depth = game::Value<uint8_t>{kDepth}, bits = picture.bits();
    const float weight = float(ctx.f[1]);
    if (bits != 4u && bits != 8u && bits != 32u)
        return;
    const uint32_t width = picture.width(), height = picture.height(), palette = picture.palette();
    for (uint32_t y = 0; y < height; y++) {
        const uint8_t* const row = GuestPtr(picture.pixels() + y * picture.row_size());
        for (uint32_t x = 0; x < width; x++) {
            const uint8_t* const rgba = bits == 32u ? row + x * 4u : GuestPtr(palette + row[x] * 4u);
            uint32_t way = 0;
            for (uint32_t i = 0; i < 4u; i++)
                way |= Read32(kSpreadBits + (rgba[i] >> (8u - depth)) * 4u) << (3u - i);
            uint32_t leaf = root;
            for (uint32_t level = 0; level < depth && leaf != 0; level++)
                leaf = Read32(leaf + (way >> (level * 4u) & 15u) * 4u);
            if (leaf == 0) {  // the game makes it
                ctx.r[3] = counter;
                ctx.r[4] = root;
                ctx.r[5] = way;
                ctx.r[6] = depth;
                sub_801A54BC(ctx, base);
                leaf = ctx.r[3];
            }
            Colour colour = ReadColour(rgba);
            Scale(colour, weight);
            const auto [r, g, b, a] = colour;
            const float squares = float(double(a) * a + float(double(b) * b + float(double(r) * r + g * g)));
            const auto add = [&](uint32_t at, double value) { ppc_stfs(base, leaf + at, ppc_lfs(base, leaf + at) + value); };
            add(0u, weight);
            for (uint32_t i = 0; i < 4u; i++)
                add(4u + i * 4u, colour[i]);
            add(0x14u, double(weight) * squares);
        }
    }
}
