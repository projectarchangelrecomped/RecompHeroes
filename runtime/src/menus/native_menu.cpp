// Guest-side helpers for native menu additions (native_menu.h).
#include "native_menu.h"

#include <cstring>

#include "ppc_recomp_shared.h"
#include "runtime.h"

namespace sh::menu {
namespace {
constexpr uint32_t kHost = game::menu_host().address;  // the menus' host, who also reads the controllers
constexpr uint32_t kAnyController = 0xFFFFFFFFu;
constexpr game::Value<uint32_t> sound_effects() { return {0x8042C388u}; }  // what plays them
constexpr uint32_t kCallFrame = 0x40u;                                      // stack given to a call into the game
constexpr uint32_t kLabelNameSize = 16u;
}  // namespace

GuestFrame::GuestFrame(PPCContext& c) : ctx(c), sp(c.r[1]) {
    ctx.r[1] = sp - kCallFrame;
    Write32(ctx.r[1], sp);
}
GuestFrame::~GuestFrame() { ctx.r[1] = sp; }

bool IsRam(uint32_t ea) { return IsGuestRam(ea, 0x40u); }

uint32_t ScreenOnShow(const char* class_name) {
    constexpr uint32_t kFirstChild = 0x14u;  // of a TObject, the game's tree of tasks. The first field is its class name
    const uint32_t container = game::menu_host().container();
    const uint32_t screen = IsRam(container) ? Read32(container + kFirstChild) : 0u;
    if (class_name == nullptr)
        return screen;
    const uint32_t name = IsRam(screen) ? Read32(screen) : 0u;
    return IsRam(name) && std::strcmp(reinterpret_cast<const char*>(g_base + name), class_name) == 0 ? screen : 0u;
}

void PutString(uint32_t ea, const char* s) {
    const size_t n = std::strlen(s) + 1;
    std::memcpy(GuestPtr(ea, uint32_t(n)), s, n);
}

bool PadDir(PPCContext& ctx, uint8_t* base, uint32_t mask) {
    GuestFrame f(ctx);
    ctx.r[3] = kHost, ctx.r[4] = mask, ctx.r[5] = 0;
    sub_800A92E0(ctx, base);  // whether one of those directions was pressed
    return ctx.r[3] != 0;
}

Button PadButton(PPCContext& ctx, uint8_t* base) {
    GuestFrame f(ctx);
    ctx.r[3] = kHost, ctx.r[4] = kAnyController;
    sub_800A9398(ctx, base);  // the button pressed, as Button
    return ctx.r[3] <= kHelp ? Button(ctx.r[3]) : kNone;
}

void PlaySe(PPCContext& ctx, uint8_t* base, uint32_t se, int8_t level) {
    const uint32_t sounds = sound_effects();
    if (sounds == 0)
        return;
    GuestFrame f(ctx);
    ctx.r[3] = sounds, ctx.r[4] = se, ctx.r[5] = uint32_t(int32_t(level)), ctx.r[6] = 0;
    sub_800B52E8(ctx, base);
}

uint32_t CurrentTexDict(PPCContext& ctx, uint8_t* base) {
    GuestFrame f(ctx);
    ctx.r[3] = 0;
    sub_801A4C98(ctx, base);  // RwTexDictionaryGetCurrent
    return ctx.r[3];
}

uint32_t FindTexture(PPCContext& ctx, uint8_t* base, uint32_t dict, const char* name, uint32_t scratch) {
    GuestFrame f(ctx);
    PutString(scratch, name);
    ctx.r[3] = dict, ctx.r[4] = scratch;
    sub_801A4BBC(ctx, base);  // RwTexDictionaryFindNamedTexture
    return ctx.r[3];
}

namespace {
// GX RGBA8: 4x4 tiles of 64 bytes, AR pairs then GB pairs.
std::vector<uint8_t> EncodeRgba8(const uint8_t* rgba, uint32_t w, uint32_t h) {
    const uint32_t W = (w + 3) & ~3u, H = (h + 3) & ~3u;
    std::vector<uint8_t> out(size_t(W) * H * 4, 0);
    size_t o = 0;
    for (uint32_t ty = 0; ty < H; ty += 4)
        for (uint32_t tx = 0; tx < W; tx += 4, o += 64)
            for (uint32_t i = 0; i < 16; ++i) {
                const uint32_t x = tx + i % 4, y = ty + i / 4;
                if (x >= w || y >= h)
                    continue;
                const uint8_t* p = &rgba[(size_t(y) * w + x) * 4];
                out[o + i * 2] = p[3];
                out[o + i * 2 + 1] = p[0];
                out[o + 32 + i * 2] = p[1];
                out[o + 32 + i * 2 + 1] = p[2];
            }
    return out;
}
}  // namespace

bool AddTexture(PPCContext& ctx, uint8_t* base, uint32_t dict, uint32_t model, const char* name,
                const std::vector<uint8_t>& rgba, uint32_t w, uint32_t h, uint32_t scratch) {
    GuestFrame f(ctx);
    constexpr uint32_t kBitsPerPixel = 32;
    ctx.r[3] = w, ctx.r[4] = h, ctx.r[5] = kBitsPerPixel, ctx.r[6] = game::rw::Raster::kTypeTexture;
    sub_801A19D4(ctx, base);  // RwRasterCreate
    const game::rw::Raster raster{uint32_t(ctx.r[3])};
    if (!IsRam(raster.address))
        return false;
    ctx.r[3] = raster.address, ctx.r[4] = 0, ctx.r[5] = raster.kLockToWriteRaw;
    sub_801A1AC8(ctx, base);  // RwRasterLock
    const uint32_t pixels = ctx.r[3];
    const uint32_t stride = raster.stride(), height = raster.height();
    const std::vector<uint8_t> tex = EncodeRgba8(rgba.data(), w, h);
    const bool fits = IsRam(pixels) && size_t(stride) * height >= tex.size();
    if (fits)
        std::memcpy(GuestPtr(pixels, uint32_t(tex.size())), tex.data(), tex.size());
    ctx.r[3] = raster.address;
    sub_801A16A0(ctx, base);  // RwRasterUnlock
    if (!fits) {
        Log("menú nativo: ráster de %s inesperado (paso %u, alto %u)", name, stride, height);
        return false;
    }
    ctx.r[3] = raster.address;
    sub_801A4874(ctx, base);  // RwTextureCreate
    const game::rw::Texture texture{uint32_t(ctx.r[3])};
    if (!IsRam(texture.address))
        return false;
    texture.filtering() = game::rw::Texture{model}.filtering();
    PutString(scratch, name);
    ctx.r[3] = texture.address, ctx.r[4] = scratch;
    sub_801A49E4(ctx, base);  // RwTextureSetName
    ctx.r[3] = dict, ctx.r[4] = texture.address;
    sub_801A4B3C(ctx, base);  // RwTexDictionaryAddTexture
    return true;
}

void ExtendLabels(uint32_t table, uint32_t keys, uint32_t strings, const char* const* names, uint32_t count) {
    const game::MenuMovie movie{table};
    const uint32_t n = movie.label_count(), old = movie.labels();
    constexpr uint32_t kLabelSize = game::MenuMovie::kLabelSize;
    std::memcpy(GuestPtr(keys, n * kLabelSize), GuestPtr(old, n * kLabelSize), n * kLabelSize);
    for (uint32_t i = 0; i < count; ++i) {
        const uint32_t s = strings + i * kLabelNameSize;
        PutString(s, names[i]);
        game::label_name(keys, n + i) = s;
        Write32(game::label_frame(keys, n + i).address, 0);  // the game finds it when it loads the movie
    }
    movie.labels() = keys;
    movie.label_count() = n + count;
}

void RestoreLabels(uint32_t table, uint32_t orig_keys, uint32_t orig_count) {
    const game::MenuMovie movie{table};
    movie.label_count() = orig_count;
    movie.labels() = orig_keys;
}

void SetSlotKeys(PPCContext& ctx, uint8_t* base, uint32_t obj, uint32_t slot, uint32_t start, uint32_t loop,
                 uint32_t end) {
    const game::MainMenuScreen screen{obj};
    screen.slot_start(slot) = start;
    screen.slot_loop(slot) = loop;
    screen.slot_end(slot) = end;
    GuestFrame f(ctx);
    ctx.r[3] = obj, ctx.r[4] = slot;
    sub_90004114(ctx, base);  // head to the segment's start
}

void SetSlotCell(PPCContext& ctx, uint8_t* base, uint32_t obj, uint32_t slot, uint32_t cell) {
    GuestFrame f(ctx);
    ctx.r[3] = obj, ctx.r[4] = slot, ctx.r[5] = cell;
    sub_90004144(ctx, base);  // the cell's own segment
    ctx.r[3] = obj, ctx.r[4] = slot;
    sub_90004114(ctx, base);
}

void TickSlot(PPCContext& ctx, uint8_t* base, uint32_t obj, uint32_t slot) {
    GuestFrame f(ctx);
    ctx.r[3] = obj, ctx.r[4] = slot;
    sub_900043C4(ctx, base);  // advance, loop at the segment's end
}

void PlayDecide(uint32_t obj, uint32_t start, uint32_t end, uint32_t next_mode) {
    const game::MenuScreen screen{obj};
    screen.segment_start() = start;
    screen.segment_end() = end;
    screen.mode_after_segment() = next_mode;
    screen.next_mode() = screen.kModePlaySegment;
}

}  // namespace sh::menu
