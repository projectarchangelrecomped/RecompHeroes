// PC hexagon in the Options screen, a native entry of its movie (OPTION.ANM, OptionsAfterExpand) on a
// 3+3 grid (fn_1_BF80); A opens the PC menu.
// Notas: docs/notas_codigo.md#options_hex
#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#include <objidl.h>
#include <gdiplus.h>
#else
#include "raster.h"
#endif
#include "platform.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <cstdint>
#include <vector>

#include "bytes.h"
#include "disc_assets.h"
#include "native_menu.h"
#include "ppc_recomp_shared.h"
#include "runtime.h"

extern "C" void aurora_pcmenu_request_open();
extern "C" bool aurora_pcmenu_is_open();
extern "C" void aurora_pcmenu_retake_backdrop();
extern "C" uint32_t aurora_pcmenu_take_sounds();
namespace gxruntime::gxcore {
extern std::uint32_t g_hud_frame;
extern std::uint32_t g_opt_alive_frame;
}  // namespace gxruntime::gxcore

namespace {
using namespace sh::menu;
namespace gxc = gxruntime::gxcore;
#ifdef _WIN32
using namespace Gdiplus;
#endif
namespace game = sh::game;

// The hexagons, by the id the game gives them. The PC one is ours.
enum Hexagon : uint32_t {
    kHexAudio = 0,
    kHexVibration = 1,
    kHexSaveFiles = 2,
    kHexLanguage = 3,
    kHexFlicker = 4,
    kPcId = 5,
};

// ADV_OPTION: the Options screen.
struct OptionsScreen : game::MenuScreen {
    static constexpr uint32_t kModeFirstSubmenu = 7;    // Audio 7, Vibration 8, Language 10
    static constexpr uint32_t kModeFlicker = 11;
    static constexpr uint32_t kModeAskToSave = 12;
    game::Value<uint32_t> selected() const { return {address + 0x94u}; }  // Hexagon
    game::MenuCursor grid() const { return {address + 0x2CCu}; }
};

// Where the menus' module keeps what this screen uses: the movie and its labels in .data, the rest in .rodata.
constexpr uint32_t kOptionsMovie = 0x3AB4u, kOptionsLabels = 0x3984u;
constexpr uint32_t kSelectedLoops = 0xF48u;     // a pair of labels per hexagon: the loop while it is selected
constexpr uint32_t kSubmenuSegments = 0xF70u;   // a pair per hexagon: the way into its submenu
constexpr uint32_t kHexagonHelp = 0x1018u;      // a hint id per hexagon
constexpr uint32_t kLabelFile2 = 0x22u, kLabelFile2End = 0x23u;  // "file2" to "file2ed": the hexagons leave
constexpr uint32_t kSaveGame = 0x803E774Cu;     // the game's progress, as in the save file
constexpr int32_t kNumSaveFiles = 99;
constexpr uint32_t kSaveFilesScreen = 8u;       // the menu host's id for them when opened from here

// OPTION.ANM with the PC hexagon: its label table (38 labels) gets "pc" / "pced" (labels 38 / 39) in
// g_guest_scratch, as the main menu's (main_menu_cards.cpp, which uses scratch 0x000-0x3B0).
constexpr uint32_t kOptOrigLabels = 38;
constexpr uint32_t kLabelPc = kOptOrigLabels, kLabelPcEnd = kOptOrigLabels + 1u;
constexpr uint32_t kScOptKeys = 0x400;    // 40 labels
constexpr uint32_t kScOptLabels = 0x540;  // 2 x 16 B
constexpr uint32_t kScOptPairs = 0x560;   // the game's 5 pairs of kSelectedLoops and ours
constexpr uint32_t kScOptName = 0x590;    // 16 B

uint32_t MenuConstants() { return g_rel_sec[game::kMenuModule][game::kConstants]; }

// The Options movie; address 0 if the menus are not loaded.
game::MenuMovie OptTable() {
    const uint32_t data = game::menu_data();
    const game::MenuMovie movie{data + kOptionsMovie};
    return {data != 0 && movie.kind() == game::kMenuMovieKind ? movie.address : 0u};
}
bool OptExtended(game::MenuMovie movie) {
    return movie.labels() == sh::g_guest_scratch + kScOptKeys && movie.label_count() == kOptOrigLabels + 2u;
}
// The screen's movie has the PC hexagon (this load of OPTION.ANM was patched).
bool PcNative(OptionsScreen screen) {
    const game::MenuMovie movie{screen.movie()};
    return sh::g_guest_scratch != 0 && movie.address != 0 && movie.address == OptTable().address && OptExtended(movie);
}
// Selects hexagon `id`: the game's pairs of labels, or ours with the PC hexagon.
void SelectOption(PPCContext& ctx, uint8_t* base, OptionsScreen screen, uint32_t id, bool native) {
    screen.selected() = id;
    ctx.r[3] = screen.address, ctx.r[4] = native ? sh::g_guest_scratch + kScOptPairs : MenuConstants() + kSelectedLoops,
    ctx.r[5] = id;
    sub_9000B128(ctx, base);  // fn_1_B03C: its selected loop and title
}
// The save file in use, -1 none (a game started without saving).
int32_t SaveFileInUse(PPCContext& ctx, uint8_t* base) {
    ctx.r[3] = kSaveGame;
    sub_80116B68(ctx, base);
    return (int32_t)ctx.r[3];
}
void Back(PPCContext& ctx, uint8_t* base, OptionsScreen screen) {
    const int32_t file = SaveFileInUse(ctx, base);
    if (file >= 0 && file < kNumSaveFiles) {
        screen.next_mode() = OptionsScreen::kModeAskToSave;
    } else {
        screen.goes_forward() = 1;
        screen.next_mode() = OptionsScreen::kModeLeave;
    }
}

// ---- Our art (drawn at run time, nothing shipped) ----

#ifdef _WIN32
void ToRgba(Bitmap& bmp, std::vector<uint8_t>& out) {
    const UINT w = bmp.GetWidth(), h = bmp.GetHeight();
    out.assign(size_t(w) * h * 4, 0);
    BitmapData bd;
    Rect all(0, 0, (INT)w, (INT)h);
    if (bmp.LockBits(&all, ImageLockModeRead, PixelFormat32bppARGB, &bd) != Ok)
        return;
    for (UINT y = 0; y < h; y++) {
        const auto* row = (const uint8_t*)bd.Scan0 + y * bd.Stride;
        for (UINT x = 0; x < w; x++) {
            uint8_t* d = &out[(size_t(y) * w + x) * 4];
            d[0] = row[x * 4 + 2], d[1] = row[x * 4 + 1], d[2] = row[x * 4 + 0], d[3] = row[x * 4 + 3];
        }
    }
    bmp.UnlockBits(&bd);
}

// A combination spanner along +x centred at the origin (drawn into the current transform).
void Spanner(Graphics& g, Brush& fill, Brush& hole, float len, float shaft) {
    const float half = len * 0.5f, head = shaft * 1.55f;
    g.FillRectangle(&fill, -half + head * 0.6f, -shaft * 0.5f, len - head * 1.2f, shaft);
    // Ring end (left): disc with a hole.
    g.FillEllipse(&fill, -half - head * 0.1f, -head * 0.55f, head * 1.1f, head * 1.1f);
    g.FillEllipse(&hole, -half + head * 0.13f, -head * 0.3f, head * 0.6f, head * 0.6f);
    // Open end (right): disc with a jaw notch.
    g.FillEllipse(&fill, half - head * 1.0f, -head * 0.55f, head * 1.1f, head * 1.1f);
    PointF jaw[4] = {PointF(half - head * 0.45f, -head * 0.2f), PointF(half + head * 0.3f, -head * 0.42f),
                     PointF(half + head * 0.3f, head * 0.42f), PointF(half - head * 0.45f, head * 0.2f)};
    g.FillPolygon(&hole, jaw, 4);
}

void MakeIcon(std::vector<uint8_t>& rgba, uint32_t& w, uint32_t& h) {
    w = 160, h = 128;  // 2x the game's 80x64 icon quads
    Bitmap bmp((INT)w, (INT)h, PixelFormat32bppARGB);
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.Clear(Color(0, 255, 239, 173));
    SolidBrush orange(Color(255, 255, 107, 0));
    SolidBrush cream(Color(255, 255, 239, 173));
    const float len = 132.f, shaft = 17.f;
    for (int k = 0; k < 2; k++) {
        g.ResetTransform();
        g.TranslateTransform(80.f, 64.f);
        g.RotateTransform(k == 0 ? 38.f : -38.f);
        if (k == 1)
            g.ScaleTransform(-1.f, 1.f);  // mirrored: ring ends on opposite sides
        Spanner(g, orange, cream, len, shaft);
    }
    // Cut-out background: the holes keep the cream colour, the rest is transparent.
    ToRgba(bmp, rgba);
    for (size_t i = 0; i < rgba.size(); i += 4)
        if (rgba[i + 3] != 0 && rgba[i] == 255 && rgba[i + 1] == 239 && rgba[i + 2] == 173)
            rgba[i + 3] = 255;
}

// Shift the visible part of an image (alpha > 20) to the middle of its canvas (same size).
#else
// Linux: same spanner art with the small rasterizer (raster.h).
void Spanner(sh::raster::Canvas& g, const uint8_t* fill, const uint8_t* hole, float len, float shaft) {
    const float half = len * 0.5f, head = shaft * 1.55f;
    g.FillRect(-half + head * 0.6f, -shaft * 0.5f, len - head * 1.2f, shaft, fill);
    g.FillEllipse(-half - head * 0.1f, -head * 0.55f, head * 1.1f, head * 1.1f, fill);
    g.FillEllipse(-half + head * 0.13f, -head * 0.3f, head * 0.6f, head * 0.6f, hole);
    g.FillEllipse(half - head * 1.0f, -head * 0.55f, head * 1.1f, head * 1.1f, fill);
    g.FillPolygon({{half - head * 0.45f, -head * 0.2f}, {half + head * 0.3f, -head * 0.42f},
                   {half + head * 0.3f, head * 0.42f}, {half - head * 0.45f, head * 0.2f}},
                  hole);
}

void MakeIcon(std::vector<uint8_t>& rgba, uint32_t& w, uint32_t& h) {
    w = 160, h = 128;  // 2x the game's 80x64 icon quads
    static const uint8_t clear[4] = {255, 239, 173, 0}, orange[4] = {255, 107, 0, 255}, cream[4] = {255, 239, 173, 255};
    sh::raster::Canvas g((int)w, (int)h, clear);
    const float len = 132.f, shaft = 17.f;
    for (int k = 0; k < 2; k++) {
        g.ResetTransform();
        g.Translate(80.f, 64.f);
        g.Rotate(k == 0 ? 38.f : -38.f);
        if (k == 1)
            g.Scale(-1.f, 1.f);
        Spanner(g, orange, cream, len, shaft);
    }
    rgba = std::move(g.rgba);
    for (size_t i = 0; i < rgba.size(); i += 4)
        if (rgba[i + 3] != 0 && rgba[i] == 255 && rgba[i + 1] == 239 && rgba[i + 2] == 173)
            rgba[i + 3] = 255;
}

#endif

void CentreArt(std::vector<uint8_t>& rgba, uint32_t w, uint32_t h) {
    int x0 = int(w), y0 = int(h), x1 = -1, y1 = -1;
    for (uint32_t y = 0; y < h; y++)
        for (uint32_t x = 0; x < w; x++)
            if (rgba[(size_t(y) * w + x) * 4 + 3] > 20)
                x0 = std::min(x0, int(x)), y0 = std::min(y0, int(y)), x1 = std::max(x1, int(x)),
                y1 = std::max(y1, int(y));
    if (x1 < 0)
        return;
    const int dx = (int(w) - 1 - x1 - x0) / 2, dy = (int(h) - 1 - y1 - y0) / 2;
    if (dx == 0 && dy == 0)
        return;
    std::vector<uint8_t> out(rgba.size(), 0);
    for (int y = 0; y < int(h); y++)
        for (int x = 0; x < int(w); x++) {
            const int sx = x - dx, sy = y - dy;
            if (sx >= 0 && sy >= 0 && sx < int(w) && sy < int(h))
                std::memcpy(&out[(size_t(y) * w + x) * 4], &rgba[(size_t(sy) * w + sx) * 4], 4);
        }
    rgba.swap(out);
}

// Square icon art (the player's own logo, centred in its file): kept as drawn, so it turns about
// the file's centre, and padded to the game's 5:4 icon quad (80x64) so it is not stretched.
void PadToQuad(std::vector<uint8_t>& rgba, uint32_t& w, uint32_t& h) {
    const uint32_t side = w;
    const uint32_t ch = (side + 3u) & ~3u, cw = (ch * 5u / 4u + 2u) / 4u * 4u;  // whole GX tiles
    std::vector<uint8_t> out(size_t(cw) * ch * 4, 0);
    const uint32_t ox = (cw - side) / 2, oy = (ch - side) / 2;
    for (uint32_t y = 0; y < side; y++)
        std::memcpy(&out[((size_t(y) + oy) * cw + ox) * 4], &rgba[size_t(y) * side * 4], size_t(side) * 4);
    rgba.swap(out);
    w = cw, h = ch;
}

// ---- "PC Settings" title built from the game's own Options title art ----
// The titles are pre-rendered words (white fill, blue outline) in advertise/<lang>/adv_option.one
// of the player's disc. The letters P, C, "Setting" and s are cut from those words at startup and
// set side by side, so the title uses the game's font. Nothing of the disc is shipped.
using namespace sh::disc;

bool IsFill(const uint8_t* p) { return p[3] > 128 && std::min(p[0], p[1]) > 128; }

// The letters whose white fill lies in columns [x0, x1) of a title, with their own share of the
// outline (each outline pixel goes to the nearest letter fill).
struct Glyph {
    int w = 0, h = 0, fill_x = 0, fill_w = 0, top = 0;
    std::vector<uint8_t> rgba;
};
bool Cut(const Tex& t, int x0, int x1, Glyph& g) {
    const int w = int(t.w), h = int(t.h);
    std::vector<uint8_t> lab(size_t(w) * h, 0);
    std::vector<int> q;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (IsFill(&t.rgba[(size_t(y) * w + x) * 4])) {
                lab[size_t(y) * w + x] = x >= x0 && x < x1 ? 1 : 2;
                q.push_back(y * w + x);
            }
    for (size_t k = 0; k < q.size(); k++) {
        const int x = q[k] % w, y = q[k] / w;
        for (int dy = -1; dy <= 1; dy++)
            for (int dx = -1; dx <= 1; dx++) {
                const int X = x + dx, Y = y + dy;
                if (X < 0 || Y < 0 || X >= w || Y >= h || lab[size_t(Y) * w + X] != 0 ||
                    t.rgba[(size_t(Y) * w + X) * 4 + 3] == 0)
                    continue;
                lab[size_t(Y) * w + X] = lab[size_t(y) * w + x];
                q.push_back(Y * w + X);
            }
    }
    int bx0 = w, by0 = h, bx1 = -1, by1 = -1;
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            if (lab[size_t(y) * w + x] == 1)
                bx0 = std::min(bx0, x), by0 = std::min(by0, y), bx1 = std::max(bx1, x), by1 = std::max(by1, y);
    if (bx1 < 0)
        return false;
    g.w = bx1 - bx0 + 1, g.h = by1 - by0 + 1;
    g.fill_x = x0 - bx0, g.fill_w = x1 - x0, g.top = by0;
    g.rgba.assign(size_t(g.w) * g.h * 4, 0);
    for (int y = 0; y < g.h; y++)
        for (int x = 0; x < g.w; x++)
            if (lab[size_t(by0 + y) * w + bx0 + x] == 1)
                std::memcpy(&g.rgba[(size_t(y) * g.w + x) * 4], &t.rgba[(size_t(by0 + y) * w + bx0 + x) * 4], 4);
    return true;
}

void Over(uint8_t* d, const uint8_t* s) {
    const float sa = s[3] / 255.f, da = d[3] / 255.f, oa = sa + da * (1.f - sa);
    if (oa <= 0.f)
        return;
    for (int k = 0; k < 3; k++)
        d[k] = uint8_t((s[k] * sa + d[k] * da * (1.f - sa)) / oa + 0.5f);
    d[3] = uint8_t(oa * 255.f + 0.5f);
}

// Every letter on one palette: the s of "Datos" is darker on the disc.
bool GameTitle(std::vector<uint8_t>& rgba, uint32_t& w, uint32_t& h) {
    struct Part {
        int lang;         // index into kLangs
        const char* tex;  // nullptr: word space
        uint32_t tw, th;  // expected texture size on this disc
        int x0, x1;       // letter fill columns
    };
    static const char* const kLangs[3] = {"E", "F", "S"};
    // P (French "Parametres"), C (Spanish "Configurar"), "Setting" (English "Audio Setting"),
    // s (Spanish "Datos").
    static const Part kParts[] = {
        {1, "option_046", 314, 34, 4, 25},
        {2, "option_046", 288, 34, 4, 25},
        {0, nullptr, 0, 0, 0, 0},
        {0, "option_037", 236, 32, 105, 232},
        {2, "option_043", 256, 34, 86, 103},
    };
    std::vector<uint8_t> txd[3];
    for (int i = 0; i < 3; i++) {
        const auto one = ReadAll(sh::g_game_dir / "files" / "advertise" / kLangs[i] / "adv_option.one");
        if (!OneFile(one, "ADV_OPTION.TXD", txd[i]))
            return false;
    }
    std::vector<Glyph> glyphs;
    std::vector<int> xs;
    int x = 4;
    for (const Part& p : kParts) {
        if (p.tex == nullptr) {
            x += 9;  // 11-pixel word gap (2 already added)
            continue;
        }
        Tex t;
        Glyph g;
        if (!TxdTexture(txd[p.lang], p.tex, t) || t.w != p.tw || t.h != p.th)
            return false;
        TitleNormalize(t.rgba);
        if (!Cut(t, p.x0, p.x1, g))
            return false;
        xs.push_back(x - g.fill_x);
        x += g.fill_w + 2;
        glyphs.push_back(std::move(g));
    }
    w = uint32_t(x - 2 + 4);
    h = 0;
    for (const Glyph& g : glyphs)
        h = std::max(h, uint32_t(g.top + g.h + 1));
    rgba.assign(size_t(w) * h * 4, 0);
    // Outlines first, then every fill on top (letters meet outline to outline, like the game's).
    for (int pass = 0; pass < 2; pass++)
        for (size_t i = 0; i < glyphs.size(); i++) {
            const Glyph& g = glyphs[i];
            for (int y = 0; y < g.h; y++)
                for (int gx = 0; gx < g.w; gx++) {
                    const uint8_t* s = &g.rgba[(size_t(y) * g.w + gx) * 4];
                    const int X = xs[i] + gx, Y = g.top + y;
                    if (s[3] == 0 || X < 0 || X >= int(w) || Y >= int(h))
                        continue;
                    if (pass == 1 && !(s[3] > 128 && std::min(s[0], s[1]) > 64))
                        continue;
                    Over(&rgba[(size_t(Y) * w + X) * 4], s);
                }
        }
    return true;
}

#ifdef _WIN32
void MakeTitle(std::vector<uint8_t>& rgba, uint32_t& w, uint32_t& h, const wchar_t* text = L"PC Settings") {
    h = 64;  // 2x the game's 32-pixel titles
    FontFamily fam(L"Arial Black");
    const FontFamily* f = fam.IsAvailable() ? &fam : FontFamily::GenericSansSerif();
    GraphicsPath path;
    const float em = 50.f;
    path.AddString(text, -1, f, FontStyleBold, em, PointF(0, 0), StringFormat::GenericTypographic());
    RectF b;
    path.GetBounds(&b);
    const float outline = 7.f;
    w = (uint32_t)std::ceil(b.Width + outline * 2.f + 4.f);
    Matrix move(1.f, 0.f, 0.f, 1.f, -b.X + outline + 2.f, -b.Y + (h - b.Height) * 0.5f);
    path.Transform(&move);
    Bitmap bmp((INT)w, (INT)h, PixelFormat32bppARGB);
    Graphics g(&bmp);
    g.SetSmoothingMode(SmoothingModeAntiAlias);
    g.Clear(Color(0, 0, 0, 255));
    Pen blue(Color(255, 0, 0, 255), outline * 2.f);
    blue.SetLineJoin(LineJoinRound);
    g.DrawPath(&blue, &path);
    SolidBrush white(Color(255, 255, 255, 255));
    g.FillPath(&white, &path);
    ToRgba(bmp, rgba);
}

#else
void MakeTitle(std::vector<uint8_t>& rgba, uint32_t& w, uint32_t& h, const wchar_t* = nullptr) {
    w = 8, h = 64;  // no system fonts here: transparent (the title cut from the disc is the normal path)
    rgba.assign(size_t(w) * h * 4, 0);
}
#endif

}  // namespace

namespace sh {
namespace {
// The PC SETTINGS title, plain and HD (into the Options texture dictionary at each load, CurrentTitle).
std::vector<uint8_t> g_title, g_title_hd;
uint32_t g_title_w = 0, g_title_h = 0, g_title_hw = 0, g_title_hh = 0;
// Other languages: the same HD word the PC menu shows as its title (the game's title font cut from
// the disc, menu_title_font.cpp), so both say the same in the same letters. The English one above is
// cut from the disc's title letters (and its HD one is the pak's).
const char* const kTitleText[5] = {"PC Settings", "PC-Einstellungen", "Options PC", "Opciones PC", "Opzioni PC"};
std::vector<uint8_t> g_lang_title[5];
uint32_t g_lang_title_w[5] = {}, g_lang_title_h[5] = {};
// With "Fuente HD" / a texture pack: pc_settings_title_hd_<lang>.png (tools/hd_pc_title_lang.py, the
// English HD title's letters and style), loaded once; the player's own wins.
const char* const kLangCode[5] = {"en", "de", "fr", "es", "it"};
std::vector<uint8_t> g_lang_title_hd[5];
uint32_t g_lang_title_hw[5] = {}, g_lang_title_hh[5] = {};
bool g_lang_title_hd_tried[5] = {};

// The PC hexagon's icon, as it goes into the Options texture dictionary.
std::vector<uint8_t> g_icon;
uint32_t g_icon_w = 0, g_icon_h = 0;

// Width down to maxw (box filter on premultiplied texels), height in proportion.
void FitWidth(std::vector<uint8_t>& rgba, uint32_t& w, uint32_t& h, uint32_t maxw) {
    if (w <= maxw || h == 0)
        return;
    const uint32_t nw = maxw, nh = std::max(1u, uint32_t(std::lround(double(h) * maxw / w)));
    std::vector<uint8_t> out(size_t(nw) * nh * 4u);
    for (uint32_t y = 0; y < nh; ++y)
        for (uint32_t x = 0; x < nw; ++x) {
            const uint32_t x0 = x * w / nw, x1 = std::max(x0 + 1u, (x + 1u) * w / nw);
            const uint32_t y0 = y * h / nh, y1 = std::max(y0 + 1u, (y + 1u) * h / nh);
            double c[4] = {0, 0, 0, 0};
            for (uint32_t sy = y0; sy < y1; ++sy)
                for (uint32_t sx = x0; sx < x1; ++sx) {
                    const uint8_t* q = &rgba[(size_t(sy) * w + sx) * 4u];
                    const double a = q[3] / 255.0;
                    c[0] += q[0] * a, c[1] += q[1] * a, c[2] += q[2] * a, c[3] += a;
                }
            uint8_t* d = &out[(size_t(y) * nw + x) * 4u];
            const double n = double(x1 - x0) * (y1 - y0);
            for (int k = 0; k < 3; ++k)
                d[k] = c[3] > 0 ? uint8_t(std::min(255.0, c[k] / c[3] + 0.5)) : 0;
            d[3] = uint8_t(std::min(255.0, c[3] / n * 255.0 + 0.5));
        }
    rgba.swap(out);
    w = nw, h = nh;
}

// Transparent texels added right and below up to nw x nh (the game's rasters: whole 4x4 tiles).
void PadTo(std::vector<uint8_t>& rgba, uint32_t& w, uint32_t& h, uint32_t nw, uint32_t nh) {
    if (nw <= w && nh <= h)
        return;
    nw = std::max(nw, w), nh = std::max(nh, h);
    std::vector<uint8_t> out(size_t(nw) * nh * 4u, 0);
    for (uint32_t y = 0; y < h; ++y)
        std::memcpy(&out[size_t(y) * nw * 4u], &rgba[size_t(y) * w * 4u], size_t(w) * 4u);
    rgba.swap(out);
    w = nw, h = nh;
}

// The title texture of the language being loaded: plain (in the dictionary) and HD (texture hook),
// and its size in the movie's units (the game's title height).
struct TitleArt {
    std::vector<uint8_t> plain, hd;
    uint32_t w = 0, h = 0, hw = 0, hh = 0;
    float box_w = 0.f, box_h = 0.f;
};
std::mutex g_cur_title_mu;
std::shared_ptr<const TitleArt> g_cur_title;

bool LangTitleHd(int lang);
std::shared_ptr<const TitleArt> CurrentTitle() {
    auto t = std::make_shared<TitleArt>();
    int lang = std::clamp(GameLanguageOr(g_settings.language), 0, 4);
    if (lang != 0 && g_lang_title[lang].empty() &&
        !MenuTitleWordCached(lang, "title", kTitleText[lang], g_lang_title[lang], g_lang_title_w[lang],
                             g_lang_title_h[lang]))
        lang = 0;  // no title font on this disc: the English title
    if (lang != 0) {
        // drawn at the plain title's height, whatever the word's resolution
        t->plain = g_lang_title[lang], t->w = g_lang_title_w[lang], t->h = g_lang_title_h[lang];
        t->box_h = float(g_title_h);
        t->box_w = float(t->w) * float(g_title_h) / float(std::max(1u, t->h));
        if (LangTitleHd(lang))
            t->hd = g_lang_title_hd[lang], t->hw = g_lang_title_hw[lang], t->hh = g_lang_title_hh[lang];
    } else {
        t->plain = g_title, t->w = g_title_w, t->h = g_title_h;
        t->box_w = float(g_title_w), t->box_h = float(g_title_h);
        if (!g_title_hd.empty())
            t->hd = g_title_hd, t->hw = g_title_hw, t->hh = g_title_hh;
    }
    if (t->w > 1024u)  // the dictionary's largest raster; the HD one goes through the texture hook
        FitWidth(t->plain, t->w, t->h, 1024u);
    // The HD titles are 128 rows plus room below for the outline of descenders (p): the plain one and
    // the box get the same transparent rows, so letters keep their size and place.
    constexpr uint32_t kHdTitleRows = 128;
    if (!t->hd.empty() && t->hh > kHdTitleRows) {
        const uint32_t nh = uint32_t(std::lround(double(t->h) * t->hh / kHdTitleRows));
        t->box_h *= float(nh) / float(t->h);
        PadTo(t->plain, t->w, t->h, t->w, nh);
    }
    // Whole 4x4 tiles: the plain one padded right and below, the HD one in proportion, the box too.
    const uint32_t w0 = t->w, h0 = t->h;
    PadTo(t->plain, t->w, t->h, (t->w + 3u) & ~3u, (t->h + 3u) & ~3u);
    t->box_w *= float(t->w) / float(w0), t->box_h *= float(t->h) / float(h0);
    if (!t->hd.empty())
        PadTo(t->hd, t->hw, t->hh, uint32_t(std::lround(double(t->w) * t->hw / w0)),
              uint32_t(std::lround(double(t->h) * t->hh / h0)));
    return t;
}

bool LangTitleHd(int lang) {
    if (!g_lang_title_hd_tried[lang]) {
        g_lang_title_hd_tried[lang] = true;
        const std::string name = std::string("pc_settings_title_hd_") + kLangCode[lang] + ".png";
        if (CustomLoad(name, g_lang_title_hd[lang], g_lang_title_hw[lang], g_lang_title_hh[lang]))
            Log("%s (%ux%u)", name.c_str(), g_lang_title_hw[lang], g_lang_title_hh[lang]);
        else
            g_lang_title_hd[lang].clear();
    }
    return !g_lang_title_hd[lang].empty();
}
}  // namespace

// The player changed the plain image and not the HD one: ours in HD does not cover it.
static bool OnlyPlainReplaced(const char* plain, const char* hd) {
    std::vector<uint8_t> rgba;
    uint32_t w = 0, h = 0;
    return ReplacementLoad(plain, rgba, w, h) && !ReplacementLoad(hd, rgba, w, h);
}

void OptionsHexInit() {
    std::vector<uint8_t> rgba;
    uint32_t w = 0, h = 0;
    if (!CustomLoad("pc_settings_icon.png", rgba, w, h)) {
        MakeIcon(rgba, w, h);
        CustomSave("pc_settings_icon.png", rgba, w, h);
    }
    const uint32_t side = w;
    std::vector<uint8_t> hd;
    uint32_t hw = 0, hh = 0;
    if (w == h) {
        // settings_logo_hd.png: HD version of a square icon.
        if (!OnlyPlainReplaced("pc_settings_icon.png", "settings_logo_hd.png") &&
            CustomLoad("settings_logo_hd.png", hd, hw, hh) && hw == hh && hw > side)
            rgba = std::move(hd), w = hw, h = hh;
        PadToQuad(rgba, w, h);
    } else {
        CentreArt(rgba, w, h);  // generated / non-square art: centred on the hexagon whatever its margins
    }
    // One level in the menu's texture dictionary: about three texels per unit of its 104-unit quad.
    FitWidth(rgba, w, h, 320);
    PadTo(rgba, w, h, (w + 3u) & ~3u, (h + 3u) & ~3u);
    g_icon = std::move(rgba);
    g_icon_w = w, g_icon_h = h;
    // Title: the pak's (drawn from the HD title), else cut from the disc's Options title letters (its C and g are
    // rough), else a plain font.
    if (!CustomLoad("pc_settings_title.png", rgba, w, h)) {
        if (!GameTitle(rgba, w, h))
            MakeTitle(rgba, w, h);  // disc layout not recognised: plain font
        CustomSave("pc_settings_title.png", rgba, w, h);
    }
    // pc_settings_title_hd.png: same title at a multiple of that size, in its place (texture hook), while
    // a texture pack is on (next to the pack's 4x titles) or with "Fuente HD".
    if (!OnlyPlainReplaced("pc_settings_title.png", "pc_settings_title_hd.png") &&
        CustomLoad("pc_settings_title_hd.png", hd, hw, hh) && hw > w && hh > h) {
        g_title_hd = std::move(hd);
        g_title_hw = hw, g_title_hh = hh;
    }
    g_title = std::move(rgba);
    g_title_w = w, g_title_h = h;
}

// HD title over the plain one in the Options movie's texture (button_icons.cpp texture hook), with
// "Fuente HD" or a texture pack on, as the game's own titles.
bool OptionsPcReplace(uint32_t w, uint32_t h, const uint8_t* rgba, std::vector<uint8_t>& out, uint32_t& out_w,
                      uint32_t& out_h) {
    std::shared_ptr<const TitleArt> t;
    {
        std::lock_guard<std::mutex> lock(g_cur_title_mu);
        t = g_cur_title;
    }
    if (!t || t->hd.empty() || w != t->w || h != t->h || !(g_settings.hd_font || ModsTexturePacksLoaded() > 0) ||
        std::memcmp(rgba, t->plain.data(), t->plain.size()) != 0)
        return false;
    out = t->hd;
    out_w = t->hw, out_h = t->hh;
    return true;
}

// After Expand2: OPTION.ANM gets the PC hexagon (maestro_card.cpp AddEntry). Layout 3+3: every
// hexagon and its icons 32 units left (the upper row's third place, 541.2, fits the 640 screen);
// the PC hexagon right of Vibration, cloned from it, icon on the TV's quad (+30 %), title on the
// selected title's place. In the old frames it takes the state of the hexagon on Vibration's place
// (Audio's in Vibration's own submenu frames), leaving and coming back with the others; its selected
// loop 'pc'..'pced' is a copy of Audio's, its icon turning one full turn per loop (spin).
// Notas: docs/notas_codigo.md#options_hex
uint32_t OptionsAfterExpand(PPCContext& ctx, uint8_t* base, uint32_t dst, uint32_t size) {
    using namespace sh::menu;
    if (g_guest_scratch == 0 || size < 0x100u || size > 0x200000u || g_icon.empty() || g_title.empty())
        return size;
    const uint8_t* p = GuestPtr(dst, size);
    if (p == nullptr || !game::IsMenuMovieFile(p))
        return size;
    static constexpr char kTag[] = "vib2eded";  // only OPTION.ANM has it
    if (std::search(p, p + size, kTag, kTag + sizeof kTag) == p + size)
        return size;
    const game::MenuMovie movie = OptTable();
    if (movie.address == 0)
        return size;
    const uint32_t orig_keys = game::menu_data() + kOptionsLabels;
    if (OptExtended(movie))  // reloaded with advertiseD still resident
        RestoreLabels(movie.address, orig_keys, kOptOrigLabels);
    const uint32_t cap = movie.file_room();
    if (movie.label_count() != kOptOrigLabels || movie.labels() != orig_keys || cap < size) {
        Log("opciones: tabla de etiquetas inesperada, sin hexágono PC");
        return size;
    }
    const auto t0 = std::chrono::steady_clock::now();
    const std::shared_ptr<const TitleArt> title = CurrentTitle();
    GuestFrame frame(ctx);
    const uint32_t name = g_guest_scratch + kScOptName;
    const uint32_t dict = CurrentTexDict(ctx, base);
    const uint32_t model = IsRam(dict) ? FindTexture(ctx, base, dict, "option_007", name) : 0u;
    if (!IsRam(model)) {
        Log("opciones: sin diccionario de Opciones al cargar OPTION.ANM");
        return size;
    }
    if ((!IsRam(FindTexture(ctx, base, dict, "option_pc0", name)) &&
         !AddTexture(ctx, base, dict, model, "option_pc0", g_icon, g_icon_w, g_icon_h, name)) ||
        (!IsRam(FindTexture(ctx, base, dict, "option_pc1", name)) &&
         !AddTexture(ctx, base, dict, model, "option_pc1", title->plain, title->w, title->h, name))) {
        Log("opciones: sin texturas del hexágono PC");
        return size;
    }
    // Upper row: Audio 272.8, Vibration 407.0, PC 541.2 (after the shift); 134.2 apart.
    constexpr float kStep = 439.0f - 304.8f;
    const auto follow = [&](float dx, float dy = 0.f) {
        return std::vector<FollowRange>{
            {0, 18, 6, dx, dy, true},        // opt: enters with Vibration
            {19, 174, -1, 0.f, 0.f, false},   // the five selected loops: at rest
            {175, 191, 6, dx, dy, true},     // audio2: leaves with Vibration
            {192, 207, 4, dx + kStep, dy, true},  // vib2: Vibration goes up; Audio's place (o4) leaves
            {208, 228, 2, dx, dy, true},     // lang2: o2 on Vibration's place
            {229, 248, 2, dx, dy, true},     // file2
            {249, 260, 6, dx, dy, true},     // audio2ed: back with Vibration
            {261, 272, 4, dx + kStep, dy, true},  // vib2ed: back with Audio's place
            {273, 284, 6, dx, dy, true},     // lang2ed
        };
    };
    EntrySpec spec;
    for (int32_t o = 2; o <= 15; ++o)
        spec.shift.push_back(o);
    for (int32_t o : {20, 21, 22, 23, 24, 26})
        spec.shift.push_back(o);
    spec.shift_dx = -32.f;
    spec.tpl_labels = {"audio", "audioed"};
    spec.new_labels = {"pc", "pced"};
    spec.objs.push_back({6, nullptr, 0.f, 0.f, false, 33, 2, 2.f * kStep, 0.f, follow(kStep)});
    // Icon: 2 units right and 1 up of the hexagon's centre; turns once over the loop (5 x Audio's, 2.5 s).
    spec.objs.push_back({5, "option_pc0", 104.f, 83.2f, false, 35, 3, 2.f * kStep + 2.f, 1.f, follow(kStep + 2.f, 1.f), true});
    spec.objs.push_back({16, "option_pc1", title->box_w, title->box_h, true, 41, 16, 0.f, -1.07f, {}});
    spec.cursor = 15;
    spec.cdx = 2.f * kStep, spec.cdy = 0.f;
    spec.cursor_depth = 33;
    spec.loops = 5;
    std::string err;
    const size_t n = AddEntry(GuestPtr(dst, cap), size, cap, spec, &err);
    if (n == 0) {
        Log("opciones: OPTION.ANM sin hexágono PC (%s)", err.c_str());
        return size;
    }
    static const char* const kNames[2] = {"pc", "pced"};
    ExtendLabels(movie.address, g_guest_scratch + kScOptKeys, g_guest_scratch + kScOptLabels, kNames, 2);
    const uint32_t pairs = g_guest_scratch + kScOptPairs, games_pairs = MenuConstants() + kSelectedLoops;
    constexpr uint32_t kGamesPairs = 5u;
    for (uint32_t i = 0; i < kGamesPairs * 2u; ++i)
        Write32(pairs + i * 4u, Read32(games_pairs + i * 4u));
    Write32(pairs + kPcId * 8u, kLabelPc);
    Write32(pairs + kPcId * 8u + 4u, kLabelPcEnd);
    {
        std::lock_guard<std::mutex> lock(g_cur_title_mu);
        g_cur_title = title;
    }
    Log("opciones: hexágono PC nativo en OPTION.ANM (%u → %zu B, %.1f ms)", size, n,
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    return uint32_t(n);
}
}  // namespace sh

// fn_1_BF80: Options screen selection (mode 6). With the PC hexagon in the movie: the game's grid
// helper on 3+3 cells (ids 0 1 5 / 2 3 4) and the key pairs with ours; else the game's 2+3.
void hle_fn_1_BF80(PPCContext& ctx, uint8_t* base) {
    const uint32_t lr = ctx.lr;
    const OptionsScreen screen{uint32_t(ctx.r[3])};
    GuestFrame frame(ctx);
    // Sounds of the PC options menu open over this screen, played by the game (cursor, decide, back).
    if (const uint32_t snd = aurora_pcmenu_take_sounds()) {
        if (snd & 1u)
            PlaySe(ctx, base, kSeCursor);
        if (snd & 2u)
            PlaySe(ctx, base, kSeDecide);
        if (snd & 4u)
            PlaySe(ctx, base, kSeBack);
    }
    gxc::g_opt_alive_frame = gxc::g_hud_frame != 0 ? gxc::g_hud_frame : 1;
    const game::MenuCursor grid = screen.grid();
    const bool native = PcNative(screen);
    if (native && grid.count() == 5u) {  // the screen's Create filled 0..4
        static constexpr uint32_t kIds[6] = {kHexAudio, kHexVibration, kPcId, kHexSaveFiles, kHexLanguage, kHexFlicker};
        for (uint32_t i = 0; i < 6u; ++i)
            grid.choice(i) = kIds[i];
        grid.count() = 6;
        ctx.r[3] = grid.address, ctx.r[4] = screen.selected();
        sub_90011ACC(ctx, base);  // the cell of the selected id
    }
    // SetMode(6) (back from the help window) takes the game's pair for the id: for ours that would
    // be another loop. Put ours back before this frame is drawn.
    if (native && screen.selected() == kPcId &&
        (screen.loop_start() != kLabelPc || screen.loop_end() != kLabelPcEnd))
        SelectOption(ctx, base, screen, kPcId, true);
    ctx.r[3] = screen.address;
    sub_800A8120(ctx, base);  // the movie goes round its loop
    // Columns of its first and second row; any controller.
    ctx.r[3] = grid.address, ctx.r[4] = native ? 3u : 2u, ctx.r[5] = 3, ctx.r[6] = 0xFFFFFFFFu;
    sub_90011B94(ctx, base);  // the id the cursor moves to, -1 if it stays
    if (const int32_t moved = (int32_t)ctx.r[3]; moved != -1 && (uint32_t)moved != screen.selected()) {
        PlaySe(ctx, base, kSeCursor);
        SelectOption(ctx, base, screen, (uint32_t)moved, native);
    }

    const Button button = PadButton(ctx, base);
    const uint32_t id = screen.selected();
    if (button == kBack) {
        Back(ctx, base, screen);
    } else if (button == kDecide) {
        PlaySe(ctx, base, kSeDecide);
        if (id == kPcId) {
            aurora_pcmenu_request_open();
        } else if (id == kHexAudio || id == kHexVibration || id == kHexLanguage) {
            screen.next_mode() = OptionsScreen::kModePlaySegment;
            screen.mode_after_segment() = id + OptionsScreen::kModeFirstSubmenu;
            screen.segment_ends_early() = 1;
            ctx.r[3] = screen.segment_start().address, ctx.r[4] = MenuConstants() + kSubmenuSegments + id * 8u;
            sub_90007C10(ctx, base);  // copies the pair of labels
        } else if (id == kHexSaveFiles) {
            screen.next_mode() = OptionsScreen::kModePlaySegment;
            screen.mode_after_segment() = OptionsScreen::kModeLeave;
            screen.segment_start() = kLabelFile2;
            screen.segment_end() = kLabelFile2End;
            screen.previous_screen() = kSaveFilesScreen;
        } else if (id == kHexFlicker) {
            screen.next_mode() = OptionsScreen::kModePlaySegment;
            screen.mode_after_segment() = OptionsScreen::kModeFlicker;
            screen.segment_start() = kLabelFile2;
            screen.segment_end() = kLabelFile2End;
        }
    } else if (button == kHelp && id < kPcId) {  // the game has no help text for ours
        ctx.r[3] = screen.address, ctx.r[4] = sh::Read32(MenuConstants() + kHexagonHelp + id * 4u);
        sub_800A8174(ctx, base);  // Omochao with that hint
    }
    ctx.lr = lr;
}

namespace sh {
// Game language (ModeSwitch::language, game order 0 jp 1 en 2 fr 3 es 4 de 5 it 6 ko): ini language
// forced every frame; a change in the game's own Options is taken and saved. A change in the PC
// menu goes the way of the game's Options: SetModeSwitch, texts reloaded at the next screen and
// the menu screen on show reloaded once the PC menu closes.
// Notas: docs/notas_codigo.md#options_hex-game-language
std::atomic<int> g_game_language{-1};
int g_lang_txd = -1;

namespace {
constexpr uint32_t kCallFrame = 0x40u;  // stack given to a call into the game

// The game's language through MODESWITCH::SetModeSwitch, as the game's Options: it also loads
// the language's texture dictionary kept in the DOL (fn_8011273C).
void SetLanguageByte(PPCContext& ctx, uint8_t* base, game::ModeSwitch settings, uint8_t lang) {
    const PPCContext saved = ctx;  // called from a hook: the guest's registers stay as they were
    ctx.r[1] = saved.r[1] - kCallFrame;
    Write32(ctx.r[1], saved.r[1]);
    ctx.r[3] = settings.address, ctx.r[4] = uint32_t(game::Setting::Language), ctx.r[5] = lang;
    ::sub_8001F4E8(ctx, base);
    ctx = saved;
}

// A REL function called from the frame hook (the guest's registers stay as they were).
void CallRel(PPCContext& ctx, uint8_t* base, void (*fn)(PPCContext&, uint8_t*), uint32_t r3, uint32_t r4) {
    const PPCContext saved = ctx;
    ctx.r[1] = saved.r[1] - kCallFrame;
    Write32(ctx.r[1], saved.r[1]);
    ctx.r[3] = r3, ctx.r[4] = r4;
    fn(ctx, base);
    ctx = saved;
}

// The menu screen on show reloaded (its .one is per language), as the game's Options do after
// choosing a language: the screen leaves to itself and the host
// loads it again. Only from the modes that wait for the player (the pad is neutral under the PC
// menu); the cursor / page / submenu is put back on the new object. Not: progressive scan (2),
// game files (3/8: the memory card is checked again), PAL (12), CG player (13), and any
// transition, window or a choice already made (those show the new language from the next screen).
// Notas: docs/notas_codigo.md#options_hex-game-language
// Where the player was on a screen; each kind of screen uses its own.
struct Place {
    uint32_t item = 0;                  // main menu, CG theater: the item. Story: the page
    uint32_t stage = 0, team = 0;       // Challenge
    uint32_t category = 0;              // 2 Players: kind of battle
    uint32_t teams[2] = {}, ready[2] = {};  // 2 Players: each one's team, and whether it is confirmed
};
struct ScreenReload {
    int phase = 0;  // 0 none, 1 reloading
    int step = 0;
    game::MenuScreenId id{};
    uint32_t mode = 0, wait = 0;
    Place place;
    bool music = false;
};

// The screens' own fields and modes.
struct ChallengeScreen : game::MenuScreen {
    static constexpr uint32_t kModeStages = 5, kModeMissions = 6, kNumStages = 22;
    game::MenuCursor stage_cursor() const { return {address + 0x80u}; }
    game::MenuCursor team_cursor() const { return {address + 0x10Cu}; }
    game::Value<uint32_t> stage() const { return {address + 0x224u}; }
    game::Value<uint32_t> team() const { return {address + 0x228u}; }
};
struct CgScreen : game::MenuScreen {
    static constexpr uint32_t kModeList = 6, kNumItems = 6;
    game::Value<uint32_t> item() const { return {address + 0x80u}; }
    game::MenuCursor cursor() const { return {address + 0x84u}; }
};
struct TwoPlayerScreen : game::MenuScreen {
    static constexpr uint32_t kModeCategories = 5, kModeTeams = 6, kModeEnterTeams = 7;
    static constexpr uint32_t kReady = 1;
    game::Value<uint32_t> category() const { return {address + 0x228u}; }
    game::Value<uint32_t> team(uint32_t player) const { return {address + 0x234u + player * 4u}; }
    game::MenuCursor team_cursor(uint32_t player) const { return {address + 0x23Cu + player * game::MenuCursor::kSize}; }
    game::Value<uint32_t> both_ready() const { return {address + 0x35Cu}; }  // 0: somebody is still choosing
    game::Value<uint32_t> ready(uint32_t player) const { return {address + 0x394u + player * 4u}; }
};
constexpr uint32_t kTeamSegments = 0x15F4u;  // .rodata: a pair of labels per category, from them to the teams
constexpr uint32_t kStoryModePage = 6, kStoryModeStage = 7;  // a team's page, a stage of it
constexpr uint32_t kOptionsModeHexagons = 6;
constexpr uint32_t kAudioRoomModes[] = {5u, 7u, 8u};  // the ones that wait for the player
constexpr uint32_t kNumStoryTeams = 4, kNumTeams = 4;

// The list of the stages has a frame of its movie per stage, after the first label.
void ShowStageFrame(ChallengeScreen screen, uint32_t stage) {
    const game::MenuMovie movie{screen.movie()};
    if (!IsGuestRam(movie.address, 0x10u))
        return;
    const uint32_t labels = movie.labels();
    if (IsGuestRam(game::label_name(labels, stage + 1u).address, game::MenuMovie::kLabelSize))
        screen.playhead() = game::label_frame(labels, stage + 1u);
}

// Which field keeps the item in each part of the main menu.
game::Value<uint32_t> MainMenuItem(game::MainMenuScreen screen, uint32_t mode) {
    return mode == screen.kModeMain ? screen.card() : mode == screen.kModeOnePlayer ? screen.one_player_item()
                                                                                    : screen.extra_item();
}

// Music on (sub_800CC280 stops it): logged around a reload.
bool BgmOn() {
    const game::MusicManager music = game::music_manager();
    return IsGuestRam(music.address, 0x30u) && music.playing() != 0;
}

// The menus' texts (Text<lang>.utx) and Omochao hints in the new language now. The game's Options
// set host flag 0x10 instead (sub_800A9224), but that path also stops the music at the next
// screen (sub_800CC280, with the sound banks) and the screen's Load starts it from the top: only
// its text part is done here (sub_800CE010 / OnLangChange, sub_80110C18 / sub_80110C38), between
// hints, and MenuHost::texts_language is told (the game files' dtor compares it with the game's).
constexpr game::Value<uint32_t> message_font() { return {0x8042C478u}; }  // MESSAGE, what draws the texts
// Text<lang>.utx: how many use it, the file in memory and its table of strings.
constexpr game::Value<uint32_t> utx_users() { return {0x8042C768u}; }
constexpr game::Value<uint32_t> utx_file() { return {0x8042C76Cu}; }
constexpr game::Value<uint32_t> utx_table() { return {0x8042C770u}; }
struct OldTexts {
    uint32_t screen, gen, message, utx, utx_table;
};
std::vector<OldTexts> g_old_texts;
// Bumped when a screen reload brings the new object up: the reloaded screen often gets the old
// one's address back, so the address alone never showed the old one gone (the texts piled up,
// ~300 KB a change, until the heap ran out: Options without its hexagons, then a crash).
uint32_t g_screen_gen = 0;
uint32_t ActiveScreen();

// Frees the texts a language change replaced once the screen alive then is gone (the game's own
// free functions, with the old ones put back in the globals for the call).
void FreeOldTexts(PPCContext& ctx, uint8_t* base) {
    for (size_t i = 0; i < g_old_texts.size();) {
        const OldTexts o = g_old_texts[i];
        if (ActiveScreen() == o.screen && g_screen_gen == o.gen) {
            ++i;
            continue;
        }
        if (o.message != 0u) {
            const uint32_t cur = message_font();
            message_font() = o.message;
            CallRel(ctx, base, sub_800CE010, 0u, 0u);
            message_font() = cur;
        }
        if (o.utx != 0u) {
            const uint32_t users = utx_users(), file = utx_file(), table = utx_table();
            utx_users() = 1u;
            utx_file() = o.utx;
            utx_table() = o.utx_table;
            CallRel(ctx, base, sub_8012ECE0, 0u, 0u);  // one user less: none left, freed
            utx_users() = users;
            utx_file() = file;
            utx_table() = table;
        }
        g_old_texts.erase(g_old_texts.begin() + std::ptrdiff_t(i));
        Log("idioma: textos antiguos liberados");
    }
}

bool ReloadMenuTexts(PPCContext& ctx, uint8_t* base, game::ModeSwitch settings) {
    const game::HintTask hints = game::hint_task();
    if (hints.exists() && hints.showing())
        return false;  // later
    // The old MESSAGE and Text<lang>.utx stay alive until the screen that may hold them is gone (FreeOldTexts): the
    // host frees them only between screens, and freeing them under a live screen corrupted the heap
    // (crash in the next screen's malloc). The new ones are loaded beside them.
    // MESSAGE is the font: OnLangChange builds the one western font (a_euascii) for every PC
    // language (1..5) only when there is none, so it stays; only Japanese / Korean ones change it.
    OldTexts old{ActiveScreen(), g_screen_gen, message_font(), utx_file(), utx_table()};
    if (const uint8_t lang = settings.language(); lang >= 1u && lang <= 5u)
        old.message = 0u;
    else
        message_font() = 0u;
    CallRel(ctx, base, sub_800CE0CC, 0u, 0u);  // OnLangChange
    if (const uint32_t users = utx_users(); users != 0u && old.utx != 0u) {
        utx_users() = 0u;
        CallRel(ctx, base, sub_8012ED38, 0u, 0u);  // loads the file: only when nobody uses one
        utx_users() = users;
    } else {
        old.utx = 0u;
    }
    if (old.message != 0u || old.utx != 0u)
        g_old_texts.push_back(old);
    if (hints.exists()) {
        CallRel(ctx, base, sub_80110C18, 0u, 0u);  // the hints' task deleted
        CallRel(ctx, base, sub_80110C38, 0u, 0u);  // and created again
    }
    game::menu_host().texts_language() = uint32_t(int32_t(int8_t(settings.language())));
    Log("idioma: textos y pistas del menú recargados");
    return true;
}

// The object of the screen on show; 0 none.
uint32_t ActiveScreen() {
    constexpr uint32_t kFirstChild = 0x14u;  // of a TObject, the game's tree of tasks
    const uint32_t container = game::menu_host().container();
    return IsGuestRam(container, 0x18u) ? Read32(container + kFirstChild) : 0u;
}

// Whether screen `id` in `mode` can be reloaded now; keeps what it needs to come back to.
bool Reloadable(game::MenuScreenId id, uint32_t mode, uint32_t obj, Place& place) {
    switch (id) {
    // Not the title nor the Audio room: their own Release / dtor stop the music and their
    // Load / ctor start it again from the top.
    case game::MenuScreenId::MainMenu: {
        const game::MainMenuScreen screen{obj};
        if (mode != screen.kModeMain && mode != screen.kModeOnePlayer && mode != screen.kModeExtra)
            return false;
        place.item = MainMenuItem(screen, mode);
        return true;
    }
    case game::MenuScreenId::Story:  // a team's page or a stage of it; Last Story is left
        place.item = game::StoryScreen{obj}.page();
        return (mode == kStoryModePage || mode == kStoryModeStage) && place.item < kNumStoryTeams;
    case game::MenuScreenId::Challenge: {
        const ChallengeScreen screen{obj};
        place.stage = screen.stage(), place.team = screen.team();
        return (mode == screen.kModeStages || mode == screen.kModeMissions) && place.stage < screen.kNumStages &&
               place.team < kNumTeams;
    }
    case game::MenuScreenId::Options:  // the hexagons (the game's own reload goes back to Audio too)
        return mode == kOptionsModeHexagons;
    case game::MenuScreenId::CgTheater:
        place.item = CgScreen{obj}.item();
        return mode == CgScreen::kModeList && place.item < CgScreen::kNumItems;
    case game::MenuScreenId::TwoPlayers: {  // the category, or the teams while not both ready; not the stage choice (8)
        const TwoPlayerScreen screen{obj};
        place.category = screen.category();
        place.teams[0] = screen.team(0), place.teams[1] = screen.team(1);
        place.ready[0] = screen.ready(0), place.ready[1] = screen.ready(1);
        return mode == screen.kModeCategories || (mode == screen.kModeTeams && screen.both_ready() == 0u &&
                                                  place.teams[0] < kNumTeams && place.teams[1] < kNumTeams);
    }
    default:
        return false;
    }
}

// The screen on show waits for the player (what Reloadable takes, and the title / Audio room ones).
bool ScreenIdle() {
    const game::MenuHost host = game::menu_host();
    const game::MenuScreen screen{ActiveScreen()};
    if (host.state() != host.kStateRunning || !IsGuestRam(screen.address, screen.kSize))
        return false;
    const game::MenuScreenId id = host.screen_id();
    const uint32_t mode = screen.mode();
    if (screen.next_mode() != mode)
        return false;
    Place place;
    if (Reloadable(id, mode, screen.address, place))
        return true;
    const game::TitleScreen title{screen.address};
    return (id == game::MenuScreenId::Title && mode == title.kModePressStart && title.start_pressed() == 0u) ||
           (id == game::MenuScreenId::AudioRoom &&
            (mode == kAudioRoomModes[0] || mode == kAudioRoomModes[1] || mode == kAudioRoomModes[2]));
}

// A cursor to the cell of that choice.
void MoveCursor(PPCContext& ctx, uint8_t* base, game::MenuCursor cursor, uint32_t choice) {
    CallRel(ctx, base, sub_90011ACC, cursor.address, choice);
}

// The new object: the cursor back. Returns true when done.
bool Restore(PPCContext& ctx, uint8_t* base, ScreenReload& r, uint32_t obj) {
    const game::MenuScreen any{obj};
    const uint32_t mode = any.mode(), next_mode = any.next_mode();
    const bool entering = mode == 0u || mode == 5u;  // before the mode it waits for the player in
    switch (r.id) {
    case game::MenuScreenId::MainMenu:  // before its first SetMode places the cursor
        if (mode == any.kModePlaySegment)
            MainMenuItem({obj}, r.mode) = r.place.item;
        return true;
    case game::MenuScreenId::Story:  // before SetMode(6): the page (fn_1_7854) and its selector
        if (entering || mode == any.kModePlaySegment) {
            CallRel(ctx, base, sub_90007940, obj, r.place.item);
            MoveCursor(ctx, base, {obj + 0x80u}, r.place.item);
        }
        return true;
    case game::MenuScreenId::Options:  // the new screen starts on Audio (like the game's own reload): the PC hexagon too
        return true;
    case game::MenuScreenId::Challenge: {  // once on the stage list: stage, team and the frame of that stage
        const ChallengeScreen screen{obj};
        if (mode != screen.kModeStages || next_mode != screen.kModeStages)
            return false;
        MoveCursor(ctx, base, screen.stage_cursor(), r.place.stage);
        CallRel(ctx, base, sub_90009CC0, obj, r.place.stage);
        MoveCursor(ctx, base, screen.team_cursor(), r.place.team);
        CallRel(ctx, base, sub_90009CE4, obj, r.place.team);
        ShowStageFrame(screen, r.place.stage);
        return true;
    }
    case game::MenuScreenId::CgTheater:
        if (entering) {
            const CgScreen screen{obj};
            screen.item() = r.place.item;
            MoveCursor(ctx, base, screen.cursor(), r.place.item);
        }
        return true;
    case game::MenuScreenId::TwoPlayers: {
        const TwoPlayerScreen screen{obj};
        if (r.step == 0) {  // before its first SetMode(5): the category
            screen.category() = r.place.category;
            r.step = 1;
            return r.mode == screen.kModeCategories;
        }
        if (r.step == 1) {  // on the categories: into the teams, as A does
            if (mode != screen.kModeCategories || next_mode != screen.kModeCategories)
                return false;
            const uint32_t segment = MenuConstants() + kTeamSegments + r.place.category * 8u;
            screen.segment_start() = Read32(segment), screen.segment_end() = Read32(segment + 4u);
            screen.mode_after_segment() = screen.kModeEnterTeams;
            screen.next_mode() = screen.kModePlaySegment;
            r.step = 2;
            return false;
        }
        if (mode != screen.kModeTeams)  // on the teams: both players' teams (and ready) back
            return false;
        for (uint32_t player = 0; player < 2u; ++player) {
            screen.team(player) = r.place.teams[player];
            MoveCursor(ctx, base, screen.team_cursor(player), r.place.teams[player]);
            CallRel(ctx, base, sub_9000F478, obj, player);  // shows that team
            if (r.place.ready[player] == screen.kReady) {
                screen.ready(player) = screen.kReady;
                CallRel(ctx, base, sub_9000F204, obj, player);  // shows it as confirmed
            }
        }
        return true;
    }
    default:
        return true;
    }
}

// Free memory of the game's heap, in all and the biggest block: logged after a reload.
void HeapFree(uint32_t& total_kb, uint32_t& big_kb) {
    uint64_t total = 0;
    uint32_t big = 0;
    game::HeapBlock block{game::first_free_block()};
    for (int n = 0; n < 100000 && IsGuestRam(block.address, block.kHeaderSize); ++n, block = {block.next_free()}) {
        const uint32_t size = block.size();
        total += size;
        big = std::max(big, size);
    }
    total_kb = uint32_t(total >> 10), big_kb = big >> 10;
}

void StepScreenReload(PPCContext& ctx, uint8_t* base, ScreenReload& r, bool want) {
    const game::MenuHost host = game::menu_host();
    const uint32_t state = host.state();
    const game::MenuScreen screen{ActiveScreen()};
    if (r.phase == 0) {
        if (!want || state != host.kStateRunning || !IsGuestRam(screen.address, screen.kSize))
            return;
        const game::MenuScreenId id = host.screen_id();
        const uint32_t mode = screen.mode();
        if (screen.next_mode() != mode || !Reloadable(id, mode, screen.address, r.place))
            return;
        r.id = id, r.mode = mode, r.phase = 1, r.step = 0, r.wait = 0;
        // Its dtor makes the host's screen id the previous one, which only ADV_MAINMENU's ctor
        // reads: Story → 1P, CG theater → EXTRA, its own → main.
        if (id == game::MenuScreenId::MainMenu && mode != game::MainMenuScreen::kModeMain)
            host.screen_id() = mode == game::MainMenuScreen::kModeOnePlayer ? game::MenuScreenId::Story
                                                                            : game::MenuScreenId::CgTheater;
        screen.goes_forward() = 0u;
        screen.previous_screen() = uint32_t(id);
        screen.next_mode() = screen.kModeLeave;  // the host loads the screen again
        r.music = BgmOn();
        Log("idioma: pantalla %u recargada (modo %u)", uint32_t(id), mode);
        return;
    }
    constexpr uint32_t kGiveUpAfter = 900u;  // frames
    if (++r.wait > kGiveUpAfter) {
        r.phase = 0;  // left another way: nothing more to do
        return;
    }
    // The new one: the old one asked for mode 2 (and is in it by now); the ctor starts in 0 or 1.
    if (state != host.kStateRunning || !IsGuestRam(screen.address, screen.kSize) ||
        screen.next_mode() == screen.kModeLeave || screen.mode() == screen.kModeLeave)
        return;
    if (Restore(ctx, base, r, screen.address)) {
        r.phase = 0;
        ++g_screen_gen;  // the old object is gone: its texts can go (FreeOldTexts)
        uint32_t free_kb = 0, big_kb = 0;
        HeapFree(free_kb, big_kb);
        Log("idioma: pantalla %u de nuevo, música %s -> %s, heap libre %u KB (mayor %u KB)", uint32_t(r.id),
            r.music ? "sonando" : "parada", BgmOn() ? "sonando" : "parada", free_kb, big_kb);
    }
}
}  // namespace

namespace {
bool g_lang_stage_seen = false;
// The PC menu's backdrop taken again once what is under it settled and its HD words are in, so
// closing the menu shows what it already showed.
void RetakeBackdrop(uint32_t& at, bool busy) {
    if (at == 0 || busy || gxc::g_hud_frame - at < 40u || (MenuWordsActive() && !MenuWordsReady()))
        return;
    at = 0;
    if (aurora_pcmenu_is_open())
        aurora_pcmenu_retake_backdrop();
}
}  // namespace

void SyncGameLanguage(PPCContext& ctx, uint8_t* base) {
    static const uint8_t kToGame[5] = {1, 4, 2, 3, 5};  // ours: 0 en, 1 de, 2 fr, 3 es, 4 it
    constexpr int kSpanish = 3;
    static int session = -1;
    static int seen = -1;
    static bool texts = false, screen = false;  // a PC menu change still to show in the menus
    static uint32_t changed_at = 0, retake_at = 0;
    static ScreenReload reload;
    bool changed = false;
    // SH_LANG_CYCLE="first:every:count" (automated tests): from HUD frame <first>, the next PC
    // language every <every> frames, <count> times, as the PC menu does.
    static int cycle_first = -1, cycle_every = 0, cycle_left = 0;
    if (cycle_first == -1) {
        cycle_first = -2;
        if (const char* e = std::getenv("SH_LANG_CYCLE"))
            if (std::sscanf(e, "%d:%d:%d", &cycle_first, &cycle_every, &cycle_left) != 3)
                cycle_first = -2;
    }
    if (cycle_first >= 0 && cycle_left > 0 && cycle_every > 0 && (int)gxc::g_hud_frame >= cycle_first) {
        g_settings.language = (std::clamp(g_settings.language, 0, 4) + 1) % 5;
        cycle_first = (int)gxc::g_hud_frame + cycle_every;
        --cycle_left;
    }
    if (session >= 0 && session != std::clamp(g_settings.language, 0, 4))
        changed = true;
    if (session < 0 || changed)
        session = std::clamp(g_settings.language, 0, 4);
    const game::ModeSwitch settings = game::mode_switch();
    const bool started = IsGuestRam(settings.address, 0x40u);  // the game has its settings
    const game::Mode mode = started ? game::Mode(settings.mode()) : game::Mode::Menu;
    const bool in_stage = mode == game::Mode::Stage;
    // In a stage: the language its HUD / pause art shows (stage_language.cpp), which the HD words
    // and the pause's Options word follow.
    if (!in_stage || g_game_language < 0)
        g_game_language = session;
    if (!started)
        return;
    const bool menus = game::IsMenu(mode) && g_rel_sec[game::kMenuModule][game::kCode] != 0u &&
                       game::menu_host().state() == game::MenuHost::kStateRunning;
    const uint8_t cur = settings.language();
    const uint8_t want = kToGame[session];
    if (cur != want) {
        const bool options = gxc::g_opt_alive_frame != 0 && gxc::g_hud_frame - gxc::g_opt_alive_frame < 60u * 30u;
        if (options && seen >= 0 && cur != seen) {
            for (int i = 0; i < 5; ++i)
                if (kToGame[i] == cur) {
                    session = i;
                    g_game_language = i;
                    g_settings.language = i;
                    SettingsSave();
                    seen = cur;
                    Log("idioma: cambiado en Opciones del juego (%d), guardado en el ini", i);
                    return;
                }
        }
        settings.language() = want;
    }
    seen = want;
    if (menus && g_lang_txd != want)
        SetLanguageByte(ctx, base, settings, want);
    if (changed) {
        texts = screen = true;
        changed_at = gxc::g_hud_frame;
        if (!menus) {  // in a stage: its texts now (the menus reload theirs with the screen)
            const PPCContext saved = ctx;
            ctx.r[1] = saved.r[1] - kCallFrame;
            Write32(ctx.r[1], saved.r[1]);
            ::sub_800CE0CC(ctx, base);  // OnLangChange: the game reloads its texts for the language byte
            ctx = saved;  // the menus' Text<lang>.utx and the rest on their next idle screen (texts)
        }
        Log("idioma: cambiado en el menú PC (%d)", session);
    }
    // Its title is put right as its file is read: switched on that screen, the screen loads again.
    static bool title_fix = g_settings.spanish_challenge_title;
    if (title_fix != g_settings.spanish_challenge_title) {
        title_fix = g_settings.spanish_challenge_title;
        if (menus && want == kToGame[kSpanish] && game::menu_host().screen_id() == game::MenuScreenId::Challenge) {
            screen = true;
            changed_at = gxc::g_hud_frame;
        }
    }
    if (in_stage) {  // a stage: its HUD art swapped and its hints reloaded once ready
        const int shown = StageLanguageFrame(ctx, base, session, true, changed);
        if (shown != g_game_language) {
            g_game_language = shown;
            retake_at = gxc::g_hud_frame;  // the PC menu's backdrop again once the HD words are in
        }
    } else if (g_lang_stage_seen) {
        StageLanguageFrame(ctx, base, session, false, false);
    }
    g_lang_stage_seen = in_stage;
    if (!g_old_texts.empty() && reload.phase == 0)
        FreeOldTexts(ctx, base);
    if (!menus && reload.phase == 0) {  // a screen being loaded or a stage: what comes next is in the new language
        screen = false;
        if (in_stage)
            RetakeBackdrop(retake_at, false);
        return;
    }
    if (texts && menus && ScreenIdle() && ReloadMenuTexts(ctx, base, settings))
        texts = false;  // on a screen waiting for the player (no window holds them)
    // With the PC menu still up (its backdrop hides the game), once the choice has rested a moment.
    const bool go = screen && gxc::g_hud_frame - changed_at >= 15u;
    const int before = reload.phase;
    StepScreenReload(ctx, base, reload, go);
    if (before == 0 && reload.phase != 0)
        screen = false;
    if (before != 0 && reload.phase == 0)
        retake_at = gxc::g_hud_frame;
    RetakeBackdrop(retake_at, reload.phase != 0 || screen);
}
}  // namespace sh
