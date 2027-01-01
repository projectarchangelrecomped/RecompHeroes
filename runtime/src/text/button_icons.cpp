// The game's button prompts (GameCube art, found by texture hash) show the player's own button or key. Every
// button has one image, menu/buttons/btn_*.png in SonicHeroes.pak, for the menus and the stages alike.
// Notas: docs/notas_codigo.md#button_icons
#include <array>
#include <atomic>
#include <aurora/key_prompt.hpp>
#include <aurora/pad_prompt.hpp>
#include "runtime.h"

#ifdef _WIN32
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#else
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#endif
#define STBTT_STATIC
#define STB_TRUETYPE_IMPLEMENTATION
#include "imstb_truetype.h"  // ImGui's stb_truetype (static here: no clash with imgui_draw.cpp's)
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif
#endif

#include <dolphin/pad.h>

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <vector>

namespace gxruntime::gxcore {
using TextureReplaceFn = bool (*)(std::uint64_t, std::uint32_t, std::uint32_t, const std::uint8_t*,
                                  std::vector<std::uint8_t>&, std::uint32_t&, std::uint32_t&);
extern TextureReplaceFn g_texture_replace;
using PromptKeyFn = std::uint64_t (*)(std::uint64_t, std::uint64_t);
extern PromptKeyFn g_prompt_key;
using TextureDrawScaleFn = float (*)(std::uint64_t, float*);
extern TextureDrawScaleFn g_texture_draw_scale;
}  // namespace gxruntime::gxcore

namespace sh {
namespace {

#ifdef _WIN32
using namespace Gdiplus;
#endif

struct Slot {
    uint64_t hash;
    uint32_t button;  // the GameCube button it stands for
    int input;        // the controller input that button is on, unless the player changes it
};

constexpr uint64_t kCapsuleHash = 0x1dbc624c4f4a5ddcull;   // the menus' blue capsule with a button inside (61x38)
constexpr uint64_t kShoulderHash = 0x21a880eda0fe8354ull;  // Team Blast (32x16)

// GameCube button art seen in the game: XXH3 of the texels only (palettes vary between runs).
const Slot kSlots[] = {
    {0xcb8650ce2252de5bull, PAD_BUTTON_B, SDL_GAMEPAD_BUTTON_WEST},   // red round prompt (32x32)
    {0x6dcc6e71ce1bbb46ull, PAD_BUTTON_Y, SDL_GAMEPAD_BUTTON_NORTH},  // team switch, stages (16x32)
    {0x3cb280f903c2d007ull, PAD_BUTTON_X, SDL_GAMEPAD_BUTTON_EAST},   // team switch, stages (16x32)
    {0x4ee2a6bccc7fe0aeull, PAD_BUTTON_Y, SDL_GAMEPAD_BUTTON_NORTH},  // team switch, split screen (16x32)
    {0xb3d308420e42821full, PAD_BUTTON_X, SDL_GAMEPAD_BUTTON_EAST},   // team switch, split screen (16x32)
    {kCapsuleHash, PAD_BUTTON_Y, SDL_GAMEPAD_BUTTON_NORTH},
    {kShoulderHash, PAD_TRIGGER_Z, SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER},
};

// Behind the Team Blast prompt the game flashes two pills of the Z button's shape (32x16): a white
// glow and a dark shadow. They take the silhouette of the shoulder art in use instead.
const uint64_t kShoulderBacks[] = {0x3b7e3de870fe60f2ull, 0x6af5870b36c742a3ull};

const Slot* SlotOf(uint64_t hash) {
    for (const Slot& s : kSlots)
        if (s.hash == hash)
            return &s;
    return nullptr;
}

constexpr int kKeyboard = 5;  // the style while player 1 is on the keyboard
int g_style = 0;  // resolved: 1 GameCube, 2 Xbox, 3 PlayStation, 4 Switch, kKeyboard
// Only the render thread reads/writes resolved prompts. The game publishes
// the actual input routing used at the SI latch, never a borrowed PAD pointer.
bool g_menu = false;  // the menus' fixed buttons and keys (PADSetMenuScheme): their prompts
std::atomic_uint g_route{0};
std::atomic_int g_requested_style{0};
std::atomic_bool g_refresh{true};
std::array<int, 4> g_native{-2, -2, -2, -2};
uint64_t g_prompt_state = 0;  // PromptKey: hash of what the prompts are drawn from (UpdatePromptState)
#ifdef _WIN32
ULONG_PTR g_gdiplus = 0;
#else
bool g_hooked = false;
#endif
std::mutex g_draw_mutex;
constexpr uint32_t kPromptButtons[] = {PAD_BUTTON_B, PAD_BUTTON_X, PAD_BUTTON_Y, PAD_TRIGGER_Z};
using KeyLabels = std::array<std::string, 4>;
KeyLabels g_key_labels;

int ResolveStyleForIndex(int setting, int32_t pad_index) {
    if (setting != 0)
        return setting;
    if (pad_index < 0)
        return 1;
    switch (PADGetControllerTypeForIndex(static_cast<uint32_t>(pad_index))) {
    case PAD_TYPE_XBOX360:
    case PAD_TYPE_XBOXONE:
    case PAD_TYPE_STANDARD:
        return 2;
    case PAD_TYPE_PS3:
    case PAD_TYPE_PS4:
    case PAD_TYPE_PS5:
        return 3;
    case PAD_TYPE_SWITCH_PROCON:
    case PAD_TYPE_JOYCON_PAIR:
        return 4;
    case PAD_TYPE_UNKNOWN: {
        if (pad_index != 0)
            return 1;
        // No known pad yet: the controller RecompLauncher saw (RECOMPLAUNCHER_PAD), else GameCube.
        static const int launcher_pad = [] {
            const char* p = std::getenv("RECOMPLAUNCHER_PAD");
            if (p == nullptr)
                return 1;
            return std::strcmp(p, "xbox") == 0 ? 2 : std::strcmp(p, "playstation") == 0 ? 3 : 1;
        }();
        return launcher_pad;
    }
    default:
        return 1;
    }
}

constexpr uint32_t kKeyInk = 0x101016;  // key name on the keyboard caps (as the PC menu's)

#ifdef _WIN32
Color Argb(uint32_t rgb, int a = 255) {
    return Color((BYTE)a, (BYTE)(rgb >> 16), (BYTE)(rgb >> 8), (BYTE)rgb);
}

using Gfx = Graphics;

// Key name on a key cap (keyboard prompts): dark ink, centred in the rect.
void DrawKeyText(Graphics& g, const std::string& s, float em, float x, float y, float w, float h) {
    const int count = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), nullptr, 0);
    if (count <= 0)
        return;
    std::wstring ws(size_t(count), L'\0');
    MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), int(s.size()), ws.data(), count);
    FontFamily family(L"Segoe UI");
    StringFormat fmt;
    fmt.SetFormatFlags(StringFormatFlagsNoWrap);
    Font probe(&family, em, FontStyleBold, UnitPixel);
    RectF extent;
    g.MeasureString(ws.c_str(), count, &probe, PointF(0, 0), &fmt, &extent);
    if (extent.Width > w * 0.9f)
        em *= w * 0.9f / extent.Width;
    Font font(&family, em, FontStyleBold, UnitPixel);
    fmt.SetAlignment(StringAlignmentCenter);
    fmt.SetLineAlignment(StringAlignmentCenter);
    SolidBrush brush(Argb(kKeyInk));
    g.DrawString(ws.c_str(), (INT)ws.size(), &font, RectF(x, y, w, h), &fmt, &brush);
}

// Renders into a 32-bit ARGB bitmap and copies out as RGBA8.
template <typename Fn>
std::vector<uint8_t> Render(uint32_t w, uint32_t h, const uint8_t* background_rgba, Fn&& draw) {
    Bitmap bmp((INT)w, (INT)h, PixelFormat32bppARGB);
    {
        Graphics g(&bmp);
        g.SetSmoothingMode(SmoothingModeAntiAlias);
        g.SetTextRenderingHint(TextRenderingHintAntiAlias);
        g.SetPixelOffsetMode(PixelOffsetModeHalf);
        g.Clear(Color(0, 0, 0, 0));
        if (background_rgba != nullptr) {
            BitmapData bd;
            Rect all(0, 0, (INT)w, (INT)h);
            Bitmap bg((INT)w, (INT)h, PixelFormat32bppARGB);
            bg.LockBits(&all, ImageLockModeWrite, PixelFormat32bppARGB, &bd);
            for (uint32_t y = 0; y < h; y++) {
                auto* row = (uint8_t*)bd.Scan0 + y * bd.Stride;
                for (uint32_t x = 0; x < w; x++) {
                    const uint8_t* s = background_rgba + (size_t(y) * w + x) * 4;
                    row[x * 4 + 0] = s[2];
                    row[x * 4 + 1] = s[1];
                    row[x * 4 + 2] = s[0];
                    row[x * 4 + 3] = s[3];
                }
            }
            bg.UnlockBits(&bd);
            g.DrawImage(&bg, 0, 0, (INT)w, (INT)h);
        }
        draw(g);
    }
    std::vector<uint8_t> out(size_t(w) * h * 4);
    BitmapData bd;
    Rect all(0, 0, (INT)w, (INT)h);
    bmp.LockBits(&all, ImageLockModeRead, PixelFormat32bppARGB, &bd);
    for (uint32_t y = 0; y < h; y++) {
        const auto* row = (const uint8_t*)bd.Scan0 + y * bd.Stride;
        for (uint32_t x = 0; x < w; x++) {
            uint8_t* d = out.data() + (size_t(y) * w + x) * 4;
            d[0] = row[x * 4 + 2];
            d[1] = row[x * 4 + 1];
            d[2] = row[x * 4 + 0];
            d[3] = row[x * 4 + 3];
        }
    }
    bmp.UnlockBits(&bd);
    return out;
}
#else
// Linux: the same drawing on a float canvas.
struct Rgba {
    float r, g, b, a;  // straight colour, 0..1
};

Rgba Argb(uint32_t rgb, int a = 255) {
    return {((rgb >> 16) & 255) / 255.f, ((rgb >> 8) & 255) / 255.f, (rgb & 255) / 255.f, a / 255.f};
}

class Canvas {
public:
    Canvas(uint32_t w, uint32_t h) : w_(w), h_(h), px_(size_t(w) * h * 4, 0.f) {}

    void Background(const uint8_t* rgba) {  // straight RGBA8, w x h
        for (size_t i = 0; i < size_t(w_) * h_; i++) {
            const float a = rgba[i * 4 + 3] / 255.f;
            for (int c = 0; c < 3; c++)
                px_[i * 4 + c] = rgba[i * 4 + c] / 255.f * a;
            px_[i * 4 + 3] = a;
        }
    }

    // Source-over (premultiplied inside) of colour c at coverage cov.
    void Blend(int x, int y, const Rgba& c, float cov) {
        if (x < 0 || y < 0 || x >= (int)w_ || y >= (int)h_)
            return;
        const float a = c.a * cov;
        if (a <= 0.f)
            return;
        float* p = &px_[(size_t(y) * w_ + x) * 4];
        p[0] = c.r * a + p[0] * (1.f - a);
        p[1] = c.g * a + p[1] * (1.f - a);
        p[2] = c.b * a + p[2] * (1.f - a);
        p[3] = a + p[3] * (1.f - a);
    }

    std::vector<uint8_t> Rgba8() const {
        std::vector<uint8_t> out(size_t(w_) * h_ * 4);
        for (size_t i = 0; i < size_t(w_) * h_; i++) {
            const float a = px_[i * 4 + 3];
            for (int c = 0; c < 3; c++)
                out[i * 4 + c] = a > 0.f ? (uint8_t)std::lround(std::clamp(px_[i * 4 + c] / a, 0.f, 1.f) * 255.f) : 0;
            out[i * 4 + 3] = (uint8_t)std::lround(std::clamp(a, 0.f, 1.f) * 255.f);
        }
        return out;
    }

private:
    uint32_t w_, h_;
    std::vector<float> px_;
};

using Gfx = Canvas;

struct TtFont {
    std::vector<uint8_t> bytes;
    stbtt_fontinfo info{};
    bool ok = false;
};

// Letters: Liberation Sans Bold (SIL OFL, SonicHeroes.pak) where Windows uses Segoe UI Bold.
const TtFont& LabelFont() {
    static const TtFont* font = [] {
        auto* f = new TtFont;
        if (PakFile("fonts/LiberationSans-Bold.ttf", f->bytes) && !f->bytes.empty())
            f->ok = stbtt_InitFont(&f->info, f->bytes.data(), stbtt_GetFontOffsetForIndex(f->bytes.data(), 0)) != 0;
        if (!f->ok)
            Log("button icons: fonts/LiberationSans-Bold.ttf no esta en SonicHeroes.pak (iconos sin letras)");
        return f;
    }();
    return *font;
}

// Text of em size `em` (pixels) centred in the rect like GDI+ StringAlignmentCenter: centred on its
// advance width; vertically GDI+ centres Segoe UI's line (ascent 2210, line 2724 per 2048 em), which
// puts the capitals' middle 0.064 em below the rect's centre.
void DrawLabel(Canvas& g, const char* s, float em, float rx, float ry, float rw, float rh, const Rgba& col) {
    const TtFont& f = LabelFont();
    if (!f.ok)
        return;
    std::vector<int> glyphs;
    while (*s) {
        const int cp = int(SDL_StepUTF8(&s, nullptr));
        glyphs.push_back(stbtt_FindGlyphIndex(&f.info, cp) ? cp : '?');
    }
    if (glyphs.empty())
        return;
    glyphs.push_back(0);
    float scale = stbtt_ScaleForMappingEmToPixels(&f.info, em);
    float adv = 0.f;
    for (const int* p = glyphs.data(); *p; ++p) {
        int a = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&f.info, *p, &a, &lsb);
        adv += a;
        if (p[1])
            adv += stbtt_GetCodepointKernAdvance(&f.info, p[0], p[1]);
    }
    if (adv * scale > rw * 0.9f) {
        const float k = rw * 0.9f / (adv * scale);
        em *= k;
        scale *= k;
    }
    adv *= scale;
    int hx0 = 0, hy0 = 0, hx1 = 0, hy1 = 0;
    stbtt_GetCodepointBox(&f.info, 'H', &hx0, &hy0, &hx1, &hy1);
    const float base = ry + rh * 0.5f + 0.064f * em + hy1 * scale * 0.5f;
    float x = rx + (rw - adv) * 0.5f;
    const float fy = std::floor(base);
    for (const int* p = glyphs.data(); *p; ++p) {
        const float fx = std::floor(x);
        int x0 = 0, y0 = 0, x1 = 0, y1 = 0;
        stbtt_GetCodepointBitmapBoxSubpixel(&f.info, *p, scale, scale, x - fx, base - fy, &x0, &y0, &x1, &y1);
        const int gw = x1 - x0, gh = y1 - y0;
        if (gw > 0 && gh > 0) {
            std::vector<unsigned char> bm(size_t(gw) * gh);
            stbtt_MakeCodepointBitmapSubpixel(&f.info, bm.data(), gw, gh, gw, scale, scale, x - fx, base - fy, *p);
            for (int j = 0; j < gh; j++)
                for (int i = 0; i < gw; i++)
                    if (const unsigned char v = bm[size_t(j) * gw + i])
                        g.Blend((int)fx + x0 + i, (int)fy + y0 + j, col, v / 255.f);
        }
        int a = 0, lsb = 0;
        stbtt_GetCodepointHMetrics(&f.info, *p, &a, &lsb);
        x += a * scale;
        if (p[1])
            x += stbtt_GetCodepointKernAdvance(&f.info, p[0], p[1]) * scale;
    }
}

// Key name on a key cap (keyboard prompts): dark ink, centred in the rect.
void DrawKeyText(Canvas& g, const std::string& s, float em, float x, float y, float w, float h) {
    DrawLabel(g, s.c_str(), em, x, y, w, h, Argb(kKeyInk));
}

template <typename Fn>
std::vector<uint8_t> Render(uint32_t w, uint32_t h, const uint8_t* background_rgba, Fn&& draw) {
    Canvas g(w, h);
    if (background_rgba != nullptr)
        g.Background(background_rgba);
    draw(g);
    return g.Rgba8();
}
#endif

// Bilinear upscale of the original art (the capsule behind the button).
std::vector<uint8_t> Upscale(const uint8_t* src, uint32_t w, uint32_t h, uint32_t k) {
    std::vector<uint8_t> out(size_t(w) * k * h * k * 4);
    for (uint32_t y = 0; y < h * k; y++)
        for (uint32_t x = 0; x < w * k; x++) {
            const float fx = std::clamp((x + 0.5f) / k - 0.5f, 0.f, (float)w - 1.f);
            const float fy = std::clamp((y + 0.5f) / k - 0.5f, 0.f, (float)h - 1.f);
            const uint32_t x0 = (uint32_t)fx, y0 = (uint32_t)fy;
            const uint32_t x1 = (std::min)(x0 + 1, w - 1), y1 = (std::min)(y0 + 1, h - 1);
            const float ax = fx - x0, ay = fy - y0;
            for (int c = 0; c < 4; c++) {
                auto at = [&](uint32_t xx, uint32_t yy) { return (float)src[(size_t(yy) * w + xx) * 4 + c]; };
                const float v = (at(x0, y0) * (1 - ax) + at(x1, y0) * ax) * (1 - ay) +
                                (at(x0, y1) * (1 - ax) + at(x1, y1) * ax) * ay;
                out[(size_t(y) * w * k + x) * 4 + c] = (uint8_t)std::lround(v);
            }
        }
    return out;
}

// The controller input player 1 has on a GameCube button (Controles remap; aurora's default mapping
// otherwise): SDL_GamepadButton, PAD_NATIVE_TRIGGER_*, or -1 if none.
int NativeFor(uint32_t pad_button) {
    for (size_t i = 0; i < g_native.size(); ++i)
        if (kPromptButtons[i] == pad_button)
            return g_native[i];
    return -2;
}

int InputOf(const Slot& s) {
    const int input = NativeFor(s.button);
    return input == -2 ? s.input : input;  // -2: no controller connected
}

bool IsShoulder(int input) {
    return input == SDL_GAMEPAD_BUTTON_LEFT_SHOULDER || input == SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER ||
           input == PAD_NATIVE_TRIGGER_LEFT || input == PAD_NATIVE_TRIGGER_RIGHT;
}

// GameCube prompts with the button where the game has it: the game's own art stays.
bool KeepsGameArt(const Slot& s) { return g_style == 1 && InputOf(s) == s.input; }

// Keyboard prompt: the PC menu's blank key cap (menu/buttons/btn_kb_blank.png, also used by
// Controles) with the key's name, height ch centred at (cx, cy) on a W x H canvas (over bg if given).
// Long names stretch the cap's middle; its ends keep their shape. With `art`, that button's image (empty: not in the pak).
std::vector<uint8_t> KeyCap(uint32_t W, uint32_t H, const uint8_t* bg, float cx, float cy, float ch,
                            const std::string& label, const char* art = nullptr) {
    // The key's own art when the pak has it (btn_kb_hud_e, btn_kb_hud_esc...: key_prompt::art), else the blank
    // cap with the name written on it.
    static std::map<std::string, std::vector<uint8_t>> s_art;
    static std::map<std::string, std::pair<uint32_t, uint32_t>> s_size;
    const std::string own = art ? art : key_prompt::art(label);
    auto load = [&](const std::string& n) {
        if (!s_size.count(n)) {
            uint32_t w = 0, h = 0;
            if (!sh::PakLoad("menu/buttons/" + n + ".png", s_art[n], w, h))
                w = h = 0;
            s_size[n] = {w, h};
        }
        return s_size[n].first > 0;
    };
    const bool has_own = !own.empty() && load(own);
    if (art && !has_own)
        return {};
    if (!has_own)
        load("btn_kb_blank");
    const std::string art_name = has_own ? own : std::string("btn_kb_blank");
    const std::vector<uint8_t>& blank = s_art[art_name];
    const uint32_t bw = s_size[art_name].first, bh = s_size[art_name].second;
    std::vector<uint8_t> canvas(size_t(W) * H * 4, 0);
    // Pixel-exact when it fits: the GPU filters once, without resampling the glyph on the CPU first.
    if (has_own && !bg && bw <= W && bh <= H) {
        const uint32_t left = uint32_t(cx) - bw / 2, top = uint32_t(cy) - bh / 2;
        for (uint32_t row = 0; row < bh; ++row)
            std::copy_n(blank.data() + row * bw * 4, bw * 4, canvas.data() + ((row + top) * W + left) * 4);
        return canvas;
    }
    if (bg != nullptr)
        canvas.assign(bg, bg + canvas.size());
    if (has_own) {
        const float room = 2.f * (std::min)(cx, W - cx);
        ch = (std::min)(ch, (std::min)(room * bh / bw, 2.f * (std::min)(cy, H - cy)));
    }
    const size_t chars = SDL_utf8strlen(label.c_str());
    const float em = ch * (chars <= 1 ? 0.40f : 0.26f);
    float cw = bw > 0 ? ch * bw / bh : ch;
    if (!has_own)
        cw = (std::max)(cw, em * 0.62f * chars + ch * 0.5f);
    cw = (std::min)(cw, 2.f * (std::min)(cx, W - cx));
    const float x0 = cx - cw * 0.5f, y0 = cy - ch * 0.5f;
    if (bw > 0) {
        const float end = (std::min)(ch * bw / bh * 0.3f, cw * 0.5f);  // one end on screen
        constexpr int kSide = 4, kSamples = kSide * kSide;  // per pixel: a reduced image keeps clean edges
        for (uint32_t y = 0; y < H; y++)
            for (uint32_t x = 0; x < W; x++) {
                float sum[4] = {};  // colour by its alpha, alpha
                for (int i = 0; i < kSamples; i++) {
                    const float px = x + (i % kSide + 0.5f) / kSide - x0;
                    const float v = (y + (i / kSide + 0.5f) / kSide - y0) / ch;
                    if (px < 0.f || px >= cw || v < 0.f || v >= 1.f)
                        continue;
                    float u;  // texture x (0..1): ends 1:1 (30 % of the art each), middle stretched
                    if (has_own)
                        u = px / cw;
                    else if (px < end)
                        u = px / end * 0.3f;
                    else if (px > cw - end)
                        u = 0.7f + (px - (cw - end)) / end * 0.3f;
                    else
                        u = 0.3f + (px - end) / (std::max)(cw - 2 * end, 1.f) * 0.4f;
                    const uint32_t sx = (std::min)(uint32_t(u * bw), bw - 1), sy = (std::min)(uint32_t(v * bh), bh - 1);
                    const uint8_t* s = &blank[(size_t(sy) * bw + sx) * 4];
                    const float a = s[3] / 255.f / kSamples;
                    for (int c = 0; c < 3; c++)
                        sum[c] += s[c] * a;
                    sum[3] += a;
                }
                uint8_t* d = &canvas[(size_t(y) * W + x) * 4];
                const float under = d[3] / 255.f * (1.f - sum[3]), oa = sum[3] + under;
                for (int c = 0; c < 3; c++)
                    d[c] = oa > 0.f ? uint8_t((sum[c] + d[c] * under) / oa + 0.5f) : 0;
                d[3] = uint8_t(oa * 255.f + 0.5f);
            }
    }
    if (has_own)
        return canvas;
    return Render(W, H, canvas.data(),
                  [&](Gfx& g) { DrawKeyText(g, label, em, x0, y0 - ch * 0.04f, cw, ch); });
}

// Team-switch prompts beside the gameplay team icons: the GameCube art is a tall kidney
// button filling its 16x32 quad, hugging the icon; a round button fits only the quad's width,
// so it is drawn a little larger (scaled about its centre).
constexpr float kFormationScale = 1.25f;
// The Team Blast prompt too; the pills behind it a little more, to show around it.
constexpr float kBlastScale = 1.294f, kBlastBackScale = 1.429f;

// GameCube formation (team switch, left Y / right X): the game's own art, captured when the game
// uploads it. A slot bound to the other face button shows the other button's art mirrored
// horizontally, so its curve still hugs the portraits. Render thread only.
int FormationSide(uint64_t hash) {  // 0 left (Y), 1 right (X), -1 another prompt
    return hash == 0x6dcc6e71ce1bbb46ull || hash == 0x4ee2a6bccc7fe0aeull   ? 0
           : hash == 0x3cb280f903c2d007ull || hash == 0xb3d308420e42821full ? 1
                                                                            : -1;
}
struct FormationArt {
    std::vector<uint8_t> rgba;
    uint32_t w = 0, h = 0;
};
FormationArt g_formation[2];

// The prompts' cache key: a hash of everything they are drawn from. Going back to a style already
// shown (player 1 moving between pad and keyboard) finds its textures in the cache: no decode,
// upload or recycled texture per switch. A counter here made every switch new content, and a few
// dozen switches recycled old prompt textures (the dark Team Blast back) into the prompt.
void UpdatePromptState() {
    uint64_t h = 0x84222325cbf29ce4ull;
    const auto mix = [&h](uint64_t v) {
        h = (h ^ v) * 0x9e3779b97f4a7c15ull;
        h ^= h >> 29;
    };
    mix(uint64_t(g_style));
    mix(g_menu ? 1u : 0u);
    for (const int v : g_native)
        mix(uint64_t(uint32_t(v)));
    for (const std::string& label : g_key_labels) {
        for (const unsigned char c : label)
            mix(c);
        mix(0x100u);
    }
    mix((g_formation[0].w != 0 ? 1u : 0u) | (g_formation[1].w != 0 ? 2u : 0u));
    g_prompt_state = h;
}

// Which original a formation slot shows: 0 the game's Y, 1 its X; -1 another input (drawn as usual).
int GameCubeSide(const Slot& s) {
    if (g_style != 1 || FormationSide(s.hash) < 0)
        return -1;
    const int input = InputOf(s);
    return input == SDL_GAMEPAD_BUTTON_NORTH ? 0 : input == SDL_GAMEPAD_BUTTON_EAST ? 1 : -1;
}

// ReplaceEditable, GameCube style: false keeps the game's texture as it is.
bool GameCubeFormation(const Slot& s, uint32_t w, uint32_t h, const uint8_t* rgba, std::vector<uint8_t>& out,
                       uint32_t& out_w, uint32_t& out_h, bool* handled) {
    *handled = false;
    const int own = FormationSide(s.hash);
    if (own < 0)
        return false;
    FormationArt& mine = g_formation[own];
    if (mine.w == 0) {
        mine.rgba.assign(rgba, rgba + size_t(w) * h * 4);
        mine.w = w, mine.h = h;
        UpdatePromptState();  // the other slot may be waiting for this art: both are drawn again (once)
    }
    const int show = GameCubeSide(s);
    *handled = show >= 0;
    if (show < 0 || show == own)
        return false;
    const FormationArt& src = g_formation[show];
    if (src.w == 0)
        return false;  // not seen yet: drawn again once it is (UpdatePromptState)
    out_w = src.w, out_h = src.h;
    out.resize(size_t(out_w) * out_h * 4);
    for (uint32_t y = 0; y < out_h; ++y)
        for (uint32_t x = 0; x < out_w; ++x)
            std::copy_n(&src.rgba[(size_t(y) * out_w + (out_w - 1 - x)) * 4], 4, &out[(size_t(y) * out_w + x) * 4]);
    return true;
}

float DrawScale(uint64_t hash, float* shift_x) {
    *shift_x = 0.f;
    const bool back = hash == kShoulderBacks[0] || hash == kShoulderBacks[1];
    const Slot* s = SlotOf(back ? kShoulderHash : hash);
    if (g_style < 1 || s == nullptr || KeepsGameArt(*s))
        return 1.f;
    if (s->hash == kShoulderHash)
        return back ? kBlastBackScale : kBlastScale;
    return FormationSide(s->hash) >= 0 && GameCubeSide(*s) < 0 ? kFormationScale : 1.f;
}

bool Draw(const Slot& slot, uint32_t w, uint32_t h, const uint8_t* rgba, std::vector<uint8_t>& out, uint32_t& out_w,
          uint32_t& out_h);

// Glow / shadow pill behind the prompt: the active art's silhouette in the pill's own colour and
// opacity, so it keeps following the button's shape.
bool ShoulderBack(const uint8_t* rgba, uint32_t w, uint32_t h, std::vector<uint8_t>& out, uint32_t& out_w,
                  uint32_t& out_h) {
    double sum[3] = {0, 0, 0};
    uint32_t n = 0;
    uint8_t amax = 0;
    for (size_t i = 0; i < size_t(w) * h; i++) {
        const uint8_t* p = rgba + i * 4;
        amax = (std::max)(amax, p[3]);
        if (p[3] > 128)
            sum[0] += p[0], sum[1] += p[1], sum[2] += p[2], ++n;
    }
    if (n == 0)
        return false;
    const Slot& shoulder = *SlotOf(kShoulderHash);
    std::vector<uint8_t> art;
    uint32_t aw = 0, ah = 0;
    if (KeepsGameArt(shoulder) || !Draw(shoulder, w, h, rgba, art, aw, ah))
        return false;
    out_w = aw, out_h = ah;
    out.assign(size_t(aw) * ah * 4, 0);
    for (size_t i = 0; i < size_t(aw) * ah; i++) {
        uint8_t* d = &out[i * 4];
        d[0] = uint8_t(sum[0] / n + 0.5), d[1] = uint8_t(sum[1] / n + 0.5), d[2] = uint8_t(sum[2] / n + 0.5);
        d[3] = uint8_t(art[i * 4 + 3] * amax / 255);
    }
    return true;
}

// A prompt with the player's own input: the controller button's image, or the key. False: the game's texture stays.
bool Draw(const Slot& slot, uint32_t w, uint32_t h, const uint8_t* rgba, std::vector<uint8_t>& out, uint32_t& out_w,
          uint32_t& out_h) {
    std::lock_guard lk(g_draw_mutex);
    std::string key;
    const char* art = nullptr;
    if (g_style == kKeyboard) {
        for (size_t i = 0; i < g_key_labels.size(); ++i)
            if (kPromptButtons[i] == slot.button)
                key = g_key_labels[i];
        if (key.empty())
            key = "-";
    } else {
        art = pad_prompt::pad_art(g_style, uint32_t(InputOf(slot)));
    }
    if (slot.hash == kCapsuleHash) {
        // The game's own capsule. In its texels: its button's box, painted over row by row with the colour of a
        // column beside it, and the middle of the player's.
        constexpr uint32_t kLeft = 23, kRight = 36, kTop = 4, kBottom = 33, kBeside = 21, k = 4;
        constexpr float kPadX = 27.f, kKeyX = 30.f, kMiddleY = 18.5f, kPadHeight = 26.f, kKeyHeight = 24.3f;
        std::vector<uint8_t> capsule(rgba, rgba + size_t(w) * h * 4);
        for (uint32_t y = kTop; y <= kBottom; ++y)
            for (uint32_t x = kLeft; x <= kRight; ++x)
                std::copy_n(&rgba[(size_t(y) * w + kBeside) * 4], 4, &capsule[(size_t(y) * w + x) * 4]);
        out_w = w * k;
        out_h = h * k;
        out = KeyCap(out_w, out_h, Upscale(capsule.data(), w, h, k).data(), (art ? kPadX : kKeyX) * k, kMiddleY * k,
                     (art ? kPadHeight : kKeyHeight) * k, key, art);
        return !out.empty();
    }
    constexpr uint32_t kSide = 128;  // the images' height, which then go in as they are
    constexpr float kKeyHeight = kSide * 0.92f;
    if (slot.hash == kShoulderHash) {
        // At the bottom: the yellow banner is above. The shoulders' images are wide and low (200x120): shown larger.
        const bool shoulder = art && IsShoulder(InputOf(slot));
        // Switch shoulders fill their image from top to bottom: smaller, to stay clear of the banner.
        const float height = shoulder && g_style == 4 ? kKeyHeight * 0.9f : kKeyHeight;
        out_w = shoulder ? 264 : 288;
        out_h = out_w / 2;
        out = KeyCap(out_w, out_h, nullptr, out_w / 2.f, float(out_h - (shoulder ? 60 : kSide / 2)), height, key, art);
        return !out.empty();
    }
    const uint32_t k = (std::max)(kSide / (std::min)(w, h), 1u);
    out_w = w * k;
    out_h = h * k;
    out = KeyCap(out_w, out_h, nullptr, out_w / 2.f, out_h / 2.f, kKeyHeight, key, art);
    return !out.empty();
}

// The image shown instead of one of the game's: our words, titles and buttons.
bool ReplaceEditable(uint64_t hash, uint32_t w, uint32_t h, const uint8_t* rgba, std::vector<uint8_t>& out,
                     uint32_t& out_w, uint32_t& out_h) {
    if (sh::MainExitReplace(w, h, rgba, out, out_w, out_h))  // main menu EXIT card (main_menu_exit.cpp)
        return true;
    if (sh::OptionsPcReplace(w, h, rgba, out, out_w, out_h))  // Options PC hexagon title (options_hex.cpp)
        return true;
    if (sh::AchievementsReplace(w, h, rgba, out, out_w, out_h))  // EXTRA Achievements card (extra_achievements.cpp)
        return true;
    if (sh::StageLangReplace(hash, w, h, out, out_w, out_h))  // language changed in a stage (stage_language.cpp)
        return true;
    if (sh::MenuWordsReplace(hash, w, h, rgba, out, out_w, out_h))  // HD menu words (menu_words.cpp)
        return true;
    for (const uint64_t b : kShoulderBacks)
        if (b == hash)
            return ShoulderBack(rgba, w, h, out, out_w, out_h);
    const Slot* slot = SlotOf(hash);
    if (slot == nullptr)
        return false;
    if (g_style == 1) {
        bool handled = false;
        const bool drawn = GameCubeFormation(*slot, w, h, rgba, out, out_w, out_h, &handled);
        if (handled)
            return drawn;
        if (KeepsGameArt(*slot))
            return false;
    }
    return Draw(*slot, w, h, rgba, out, out_w, out_h);
}

// The keyboard player's prompt of a GameCube button in the stages: its mouse input, or its key.
std::string PromptNameFor(uint32_t button) {
    s32 input = PAD_KEY_INVALID;
    return PADGetPcMouseBinding(PADButton(button), &input) ? key_prompt::mouse_label(input) : KeyNameFor(button);
}

void RefreshPrompts() {
    const unsigned route = g_route.load();
    const bool keyboard = (route & 1u) != 0;
    const bool menu = (route & 2u) != 0;
    KeyLabels labels;
    std::array<int, 4> inputs{-2, -2, -2, -2};
    int style = kKeyboard;
    {
        std::lock_guard lock{aurora::input::g_GameControllersMutex};
        if (keyboard) {
            // The menus' keys (pad.cpp menu_keyboard): Esc is Back, U / I are X / Y; no Z there.
            static constexpr SDL_Scancode kMenuKeys[] = {SDL_SCANCODE_ESCAPE, SDL_SCANCODE_U, SDL_SCANCODE_I,
                                                         SDL_SCANCODE_UNKNOWN};
            for (size_t i = 0; i < labels.size(); ++i)
                labels[i] = !menu ? PromptNameFor(kPromptButtons[i])
                            : kMenuKeys[i] != SDL_SCANCODE_UNKNOWN ? key_prompt::label(kMenuKeys[i])
                                                                   : std::string();
        } else {
            const int index = PADGetIndexForPort(0);
            style = ResolveStyleForIndex(g_requested_style.load(), index < 0 ? 0 : index);
            u32 count = 0;
            const auto* map = menu ? PADGetMenuButtonMappings(0, &count) : PADGetButtonMappings(0, &count);
            for (u32 j = 0; map && j < count; ++j)
                for (size_t i = 0; i < inputs.size(); ++i)
                    if (uint32_t(map[j].padButton) == kPromptButtons[i])
                        inputs[i] = int(map[j].nativeButton);
        }
    }
    if (style == g_style && menu == g_menu && inputs == g_native && labels == g_key_labels)
        return;
    if (style != g_style)
        Log("button icons: %s", style == kKeyboard ? "teclado" : style == 2 ? "xbox" : style == 3 ? "playstation" : style == 4 ? "switch" : "gamecube");
    g_style = style;
    g_menu = menu;
    g_native = inputs;
    g_key_labels.swap(labels);
    UpdatePromptState();
}

uint64_t PromptKey(uint64_t hash, uint64_t frame) {
    if (hash != kShoulderBacks[0] && hash != kShoulderBacks[1] && SlotOf(hash) == nullptr)
        return 0;
    static uint64_t last = ~uint64_t(0);
    static unsigned s_bindings = ~0u, s_layout = ~0u;
    if (frame != last || frame == 0) {
        last = frame;
        // A remap in Controles or a keyboard layout switch redraws the prompts at once.
        const unsigned bindings = pad_prompt::g_bindings_generation.load(), layout = key_prompt::generation();
        if (bindings != s_bindings || layout != s_layout) {
            s_bindings = bindings, s_layout = layout;
            g_refresh.store(true);
        }
        if (g_refresh.exchange(false))
            RefreshPrompts();
    }
    return g_prompt_state;
}

}  // namespace

bool MenuEastIsBackForPort(uint32_t port) {
    std::lock_guard lock{aurora::input::g_GameControllersMutex};
    u32 count = 0;
    const PADButtonMapping* map = PADGetMenuButtonMappings(port, &count);
    for (u32 i = 0; map != nullptr && i < count; ++i)
        if (map[i].padButton == PAD_BUTTON_B)
            return map[i].nativeButton == SDL_GAMEPAD_BUTTON_EAST;
    return false;
}

bool MenuEastIsBack() {
    // Player 1's pad; port 0 may be the keyboard alone (coop.cpp): then player 2's.
    std::lock_guard lock{aurora::input::g_GameControllersMutex};
    return MenuEastIsBackForPort(PADGetMenuButtonMappings(0, nullptr) != nullptr ? 0u : 1u);
}

void ButtonIconsInit() {
#ifdef _WIN32
    if (g_gdiplus == 0) {
        GdiplusStartupInput input;
        if (GdiplusStartup(&g_gdiplus, &input, nullptr) != Ok)
            return;
        gxruntime::gxcore::g_texture_replace = &ReplaceEditable;
        gxruntime::gxcore::g_texture_draw_scale = &DrawScale;
    }
#else
    if (!g_hooked) {
        g_hooked = true;
        gxruntime::gxcore::g_texture_replace = &ReplaceEditable;
        gxruntime::gxcore::g_texture_draw_scale = &DrawScale;
    }
#endif
    gxruntime::gxcore::g_prompt_key = &PromptKey;
}

void RequestButtonIcons() { g_refresh.store(true); }

void ButtonIconsUpdate() {
    g_requested_style.store(g_settings.button_style);
    RequestButtonIcons();
}

void ButtonIconsDevice(bool keyboard, bool menu) {
    // Player 1's controller too (index and type): switching pads or reconnecting one redraws the
    // prompts at once instead of on the next once-a-second refresh.
    unsigned pad = 0;
    if (!keyboard) {
        std::lock_guard lock{aurora::input::g_GameControllersMutex};
        if (const int32_t index = PADGetIndexForPort(0); index >= 0)
            pad = (unsigned(index + 1) & 0xFFu) | (unsigned(PADGetControllerTypeForIndex(u32(index))) & 0xFFu) << 8;
    }
    const unsigned route = unsigned(keyboard) | (unsigned(menu) << 1) | (pad << 2);
    if (g_route.load() != route) {
        g_route.store(route);
        RequestButtonIcons();
    }
}

}  // namespace sh
