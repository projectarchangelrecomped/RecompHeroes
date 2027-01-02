// Native replacements (hle_*) and hooks (hook_*, run before the original body).
#include "runtime.h"
#include "anim_retarget.h"
#include "platform.h"

extern "C" {
#include "gxruntime/aurora_backend.h"
#include "gxruntime/platform.h"
}

#include <algorithm>
#include <atomic>
#include <thread>
#include <cstdlib>
#include <utility>
#include <vector>
#include <chrono>
#include <cstdio>
#include <cmath>
#include <cstring>
#include <string>


using namespace sh;

namespace {

// printf-style formatting over the guest calling convention (ints r4.., doubles f1..).
std::string FormatGuest(PPCContext& ctx, uint32_t fmt_ea, int first_gpr) {
    const std::string fmt = ReadCString(fmt_ea, 4096);
    std::string out;
    int gpr = first_gpr, fpr = 1;
    auto next_int = [&]() -> uint32_t { return gpr <= 10 ? ctx.r[gpr++] : 0; };
    for (size_t i = 0; i < fmt.size(); i++) {
        if (fmt[i] != '%') {
            out += fmt[i];
            continue;
        }
        size_t j = i + 1;
        std::string spec = "%";
        while (j < fmt.size() && std::strchr("-+ #0123456789.", fmt[j]))
            spec += fmt[j++];
        int longs = 0;
        while (j < fmt.size() && (fmt[j] == 'l' || fmt[j] == 'h')) {
            longs += fmt[j] == 'l';
            j++;
        }
        if (j >= fmt.size())
            break;
        const char conv = fmt[j];
        char buf[512];
        switch (conv) {
        case 'd':
        case 'i':
            if (longs >= 2) {
                const uint32_t hi = next_int(), lo = next_int();
                std::snprintf(buf, sizeof(buf), (spec + "lld").c_str(), (long long)((uint64_t)hi << 32 | lo));
            } else {
                std::snprintf(buf, sizeof(buf), (spec + "d").c_str(), (int32_t)next_int());
            }
            out += buf;
            break;
        case 'u':
        case 'x':
        case 'X':
        case 'o':
            std::snprintf(buf, sizeof(buf), (spec + conv).c_str(), next_int());
            out += buf;
            break;
        case 'p':
            std::snprintf(buf, sizeof(buf), "%08X", next_int());
            out += buf;
            break;
        case 'c':
            out += (char)next_int();
            break;
        case 's':
            std::snprintf(buf, sizeof(buf), (spec + "s").c_str(), ReadCString(next_int(), 400).c_str());
            out += buf;
            break;
        case 'f':
        case 'F':
        case 'e':
        case 'E':
        case 'g':
        case 'G':
            std::snprintf(buf, sizeof(buf), (spec + conv).c_str(), fpr <= 8 ? ctx.f[fpr++] : 0.0);
            out += buf;
            break;
        case '%':
            out += '%';
            break;
        default:
            out += spec + conv;
            break;
        }
        i = j;
    }
    return out;
}

void LogGuestText(std::string text) {
    while (!text.empty() && (text.back() == '\n' || text.back() == '\r'))
        text.pop_back();
    if (!text.empty())
        Log("[game] %s", text.c_str());
}

}  // namespace

// OSReport(format, ...) and DBPrintf: the game's own messages, to our log.
void hle_OSReport(PPCContext& ctx, uint8_t*) { LogGuestText(FormatGuest(ctx, ctx.r[3], 4)); }

void hle_DBPrintf(PPCContext& ctx, uint8_t*) { LogGuestText(FormatGuest(ctx, ctx.r[3], 4)); }

// OSPanic(file, line, format, ...): the game gives up.
void hle_OSPanic(PPCContext& ctx, uint8_t*) {
    const std::string file = ReadCString(ctx.r[3]);
    const std::string msg = FormatGuest(ctx, ctx.r[5], 6);
    Fatal("game panic %s:%u: %s", file.c_str(), ctx.r[4], msg.c_str());
}

// PPCHalt: the game stops for ever.
void hle_PPCHalt(PPCContext& ctx, uint8_t*) { Fatal("PPCHalt (lr=%s)", SymbolName(ctx.lr)); }

// OSResetSystem(reset, code, force menu): the console's reset button. Here it closes the game.
void hle_OSResetSystem(PPCContext& ctx, uint8_t*) {
    Log("OSResetSystem(reset=%u, code=%08X, force_menu=%u): exiting", ctx.r[3], ctx.r[4], ctx.r[5]);
    std::this_thread::sleep_for(std::chrono::milliseconds(300));  // the card is at rest after a pause
    while (!MemoryCardFlush() && AskToSaveAgain()) {
    }
    ClearCachesOnExit();
    CloseLog();
    plat::ExitNow(0);
}

// ICFlashInvalidate: empties the processor's instruction cache. There is none here.
void hle_ICFlashInvalidate(PPCContext&, uint8_t*) {}

namespace gxruntime::gxcore {
extern std::atomic<float> g_perspective_x_scale;  // same type as gxcore.hpp (the game thread reads it)
}

namespace {
// What an RwCamera sees, as RenderWare keeps it to know what is outside the picture.
struct CameraView {
    static constexpr int kNumPlanes = 6, kNumCorners = 8;
    static constexpr uint32_t kBoundingBox = 0x10Cu;  // of all the view, from the camera's address
    uint32_t camera;

    bool half_the_screen() const {  // of one of two players: taller than it is wide
        const game::rw::Camera view{camera};
        return game::mode_switch().two_players() != 0 && view.view_height() > view.view_width();
    }
    uint32_t plane(uint32_t i) const { return camera + 0x94u + i * 0x14u; }  // normal (3 floats) and distance
    uint32_t closest_corner(uint32_t i) const { return plane(i) + 0x10u; }   // of a box: a byte per axis, 0 or 1
    uint32_t corner(uint32_t i) const { return camera + 0x124u + i * 12u; }  // 3 floats
};
}  // namespace

// BuildCameraBoundingBox, called at the end of the camera's update, once its planes are ready.
// Widescreen: widen the camera frustum side planes and corners by 1 / g_perspective_x_scale
// (fn_80199E98 hook) so objects at the sides are not culled.
// Notas: docs/notas_codigo.md#hle-widescreen-frustum
void hook_fn_80199E98(PPCContext& ctx, uint8_t* base) {
    constexpr uint32_t kCameraUpdate = 0x8019CA28u;  // return address there
    if (ctx.lr != kCameraUpdate)
        return;
    const float xs = gxruntime::gxcore::g_perspective_x_scale;
    if (!(xs < 0.999f) || xs < 0.1f)
        return;
    const double k = 1.0 / xs;
    const CameraView view{uint32_t(ctx.r[3]) - CameraView::kBoundingBox};
    auto ldf = [&](uint32_t a) {
        const uint32_t v = ppc_ld32(base, a);
        float f;
        std::memcpy(&f, &v, 4);
        return (double)f;
    };
    auto stf = [&](uint32_t a, double d) {
        const float f = (float)d;
        uint32_t v;
        std::memcpy(&v, &f, 4);
        ppc_st32(base, a, v);
    };
    double n[CameraView::kNumPlanes][4];
    for (int i = 0; i < CameraView::kNumPlanes; ++i)
        for (int c = 0; c < 4; ++c)
            n[i][c] = ldf(view.plane(i) + c * 4u);
    auto dot3 = [](const double* a, const double* b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; };
    // Near/far: the antiparallel pair. The other four pair up so that each pair's normal sum
    // lies along the view axis; the horizontal pair is the wider (less antiparallel) one, or the narrower one in half
    // the screen.
    int nearp = -1;
    for (int i = 0; i < 6 && nearp < 0; ++i)
        for (int j = i + 1; j < 6; ++j)
            if (dot3(n[i], n[j]) < -0.999) {
                nearp = i;
                break;
            }
    if (nearp < 0)
        return;
    int side[4], ns = 0;
    for (int i = 0; i < 6; ++i)
        if (i != nearp && dot3(n[i], n[nearp]) > -0.999 && ns < 4)
            side[ns++] = i;
    if (ns != 4)
        return;
    static const int pairing[3][4] = {{0, 1, 2, 3}, {0, 2, 1, 3}, {0, 3, 1, 2}};
    double best = -1;
    int bp = 0;
    for (int p = 0; p < 3; ++p) {
        double score = 0;
        for (int h = 0; h < 2; ++h) {
            const double* a = n[side[pairing[p][h * 2]]];
            const double* b = n[side[pairing[p][h * 2 + 1]]];
            const double s[3] = {a[0] + b[0], a[1] + b[1], a[2] + b[2]};
            const double len = std::sqrt(dot3(s, s));
            if (len > 1e-9)
                score += std::fabs(dot3(s, n[nearp])) / len;
        }
        if (score > best) {
            best = score;
            bp = p;
        }
    }
    int a0 = side[pairing[bp][0]], b0 = side[pairing[bp][1]];
    int a1 = side[pairing[bp][2]], b1 = side[pairing[bp][3]];
    const bool second_pair_wider = dot3(n[a1], n[b1]) > dot3(n[a0], n[b0]);
    if (second_pair_wider != view.half_the_screen()) {
        std::swap(a0, a1);
        std::swap(b0, b1);
    }
    const int pr = a0, pl = b0;  // horizontal pair (which one is right does not matter)
    // Right axis and the camera position along it, from the two planes (both pass through it).
    double rx[3] = {n[pr][0] - n[pl][0], n[pr][1] - n[pl][1], n[pr][2] - n[pl][2]};
    const double rlen = std::sqrt(dot3(rx, rx));
    if (rlen < 1e-9)
        return;
    const double cr = (n[pr][3] - n[pl][3]) / rlen;
    for (double& v : rx)
        v /= rlen;
    // Closest-corner bytes follow the normal signs: learn the rule from the existing planes.
    int8_t pos_byte[3] = {-1, -1, -1};
    for (int i = 0; i < 6; ++i)
        for (int c = 0; c < 3; ++c)
            if (pos_byte[c] < 0 && std::fabs(n[i][c]) > 0.05) {
                const uint8_t bv = base[view.closest_corner(i) + c];
                pos_byte[c] = (int8_t)(n[i][c] > 0 ? bv : (bv ? 0 : 1));
            }
    static const bool log_cull = std::getenv("SH_CULL_LOG") != nullptr;
    static int s_logged = 0;
    if (log_cull && s_logged < 3 && std::fabs(dot3(n[pr], n[pl]) - dot3(n[a1], n[b1])) > 0.01) {
        ++s_logged;
        Log("cull: k=%.3f near=%d horiz=%d/%d dot=%.3f vert dot=%.3f", k, nearp, pr, pl, dot3(n[pr], n[pl]),
            dot3(n[a1], n[b1]));
    }
    const double al = (1.0 + k) / 2.0, be = (k - 1.0) / 2.0;
    const int planes[2][2] = {{pr, pl}, {pl, pr}};
    for (const auto& pp : planes) {
        const double* p = n[pp[0]];
        const double* q = n[pp[1]];
        double m[4];
        for (int c = 0; c < 4; ++c)
            m[c] = al * p[c] + be * q[c];
        const double len = std::sqrt(dot3(m, m));
        if (len < 1e-9)
            return;
        for (int c = 0; c < 4; ++c)
            stf(view.plane(pp[0]) + c * 4u, m[c] / len);
        for (int c = 0; c < 3; ++c)
            if (pos_byte[c] >= 0)
                base[view.closest_corner(pp[0]) + c] = (uint8_t)(m[c] > 0 ? pos_byte[c] : (pos_byte[c] ? 0 : 1));
    }
    for (int i = 0; i < CameraView::kNumCorners; ++i) {
        const uint32_t ca = view.corner(i);
        double p[3] = {ldf(ca), ldf(ca + 4), ldf(ca + 8)};
        const double x = dot3(p, rx) - cr;
        for (int c = 0; c < 3; ++c)
            stf(ca + c * 4u, p[c] + (k - 1.0) * x * rx[c]);
    }
}

// GXCopyDisp: everything drawn for this frame is in the EFB; show it before the copy/clear.
uint32_t g_present_count = 0;
extern "C" void dol_aurora_interp_camera(const float* ltm, int ok);  // aurora_interp.cpp (v2 F0)
// The stage camera's matrix (right, up, at, position; camera to world) of this frame's last
// 3D pass (camera beginUpdate away from the origin, after better_camera / freecam; the 2D pass puts the
// frame back at the origin), handed to the interpolation at GXCopyDisp: its exact camera motion (v2 F0).
static float g_cam3d[12];
static bool g_cam3d_ok = false;
static void NoteCamera3D(uint32_t camera) {
    const game::CameraTask task = game::camera_task();
    if (!sh::IsGuestRam(task.address) || camera == 0u || camera != task.camera())
        return;
    const game::rw::Frame frame{game::rw::Camera{camera}.frame()};
    if (!sh::IsGuestRam(frame.address, 0x100u))
        return;
    float m[12];
    for (int r = 0; r < 4; ++r)
        for (int c = 0; c < 3; ++c)
            m[r * 3 + c] = frame.world().row(r)[c];
    if (m[9] == 0.0f && m[10] == 0.0f && m[11] == 0.0f)  // at the origin: a 2D pass
        return;
    std::memcpy(g_cam3d, m, sizeof m);
    g_cam3d_ok = true;
}
static void PublishCamera() {
    dol_aurora_interp_camera(g_cam3d, !g_cam3d_ok ? 0 : sh::StagePlaying() ? 2 : 1);  // 2: the player turns it
    g_cam3d_ok = false;
}
// GXCopyDisp: a frame is drawn and goes to the screen. Once per frame, so what follows the game runs from here.
void hook_GXCopyDisp(PPCContext& ctx, uint8_t* base) {
    FrameTrace("copydisp", 0);
    PublishCamera();  // interp: this frame's camera to the interpolation
    sh::AfterImageViewerFrame(ctx, base);
    ++sh::g_frames_drawn;
    if (sh::game::action().state() != sh::game::ActionState::Paused)
        ++sh::g_frames_played;
    sh::NoteGameBeat();
    if (static bool s_joined = false; !s_joined)  // the heap is built at boot, before the logos
        s_joined = sh::JoinExtraRam();
    sh::PerfGameFrame();
    sh::NoteFrameDrawn();
    sh::SyncGameLanguage(ctx, base);
    sh::SyncJapaneseVoices();
    sh::MenuWordsFrame();  // HD menu words: HD fonts / language switches, preload
    sh::ApplyHudMode();  // every frame: the goal / results screen switches the HUD to plain 4:3
    sh::PadLedFrame();
    sh::CoopFrame();
    sh::RaFrame(ctx, base);
    sh::SkipIntroFrame(ctx, base);
    sh::CutsceneSkipFrame(ctx, base);
    if (const char* note = dol_aurora_interp_note())  // pace guard decisions (#96)
        Log("%s", note);
    {  // Debug: SH_MEMDUMP_DIR=<dir> SH_MEMDUMP="s1,s2,..." writes the guest RAM (32 MB) at those seconds.
        static const char* dir = std::getenv("SH_MEMDUMP_DIR");
        static const char* when = std::getenv("SH_MEMDUMP");
        static const auto t0 = std::chrono::steady_clock::now();
        static size_t next = 0;
        if (dir != nullptr && when != nullptr) {
            std::vector<double> ts;
            for (const char* c = when; *c;) { ts.push_back(std::atof(c)); while (*c && *c != ',') ++c; if (*c) ++c; }
            const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
            if (next < ts.size() && t >= ts[next]) {
                char path[512];
                std::snprintf(path, sizeof path, "%s/mem_%02zu.bin", dir, next);
                if (FILE* f = std::fopen(path, "wb")) {
                    std::fwrite(base + sh::kGuestRamStart, 1, sh::kGuestRamSize, f);
                    std::fclose(f);
                }
                Log("memdump %zu at %.1fs", next, t);
                ++next;
            }
        }
    }
#ifdef SH_DEBUG_TOOLS  // test aid (debugHeroes)
    // Test aid: SH_FULL_BLAST=1 refills player 1's Team Blast gauge (collecting a
    // ring adds 1.0) once it has stayed empty for 5 s, so runs can capture the gauge-full HUD and
    // its Z prompt without touching the gauge while a Team Blast drains it.
    static const bool full = std::getenv("SH_FULL_BLAST") != nullptr;
    if (full) {
        static unsigned s_empty = 0;
        s_empty = game::team_blast_gauge(0) == 0u ? s_empty + 1 : 0;
        if (s_empty >= 300)
            game::team_blast_gauge(0) = game::kFullGauge, s_empty = 0;
    }
#endif
    g_present_count++;
    sh::TeamBlastGateFrame();
    sh::CheatsFrame(ctx);
    sh::ModsTexturesFrame();
#ifdef SH_DEBUG_TOOLS
    sh::DebugStartFrame(ctx);
#endif
    sh::MovesetFrame();
    sh::AfterImageMovesFrame();
    sh::Pal60ModeFrame();
    if (dol_platform_available()) {
        dol_platform_present();
        if (!dol_aurora_gx_threaded())  // threaded: runs on the render thread at present
        {
            PerfPresent();
            SettingsUpdateFrame();
        }
    }
}

// PE finish / token fire once the render thread consumed the commands. SH_FRAME_TRACE: frametrace.log.
// Notas: docs/notas_codigo.md#hle-pe-finish-and-frame-trace
void sh::FrameTrace(const char* what, unsigned arg) {
    static const char* e = std::getenv("SH_FRAME_TRACE");
    if (e == nullptr)
        return;
    static const auto t0 = std::chrono::steady_clock::now();
    const auto now = std::chrono::steady_clock::now();
    const double t = std::chrono::duration<double>(now - t0).count();
    const double from = std::atof(e);
    if (t < from || t > from + 10.0)
        return;
    static FILE* f = std::fopen("frametrace.log", "w");
    if (f == nullptr)
        return;
    const long long ns = std::chrono::duration_cast<std::chrono::nanoseconds>(now.time_since_epoch()).count();
    std::fprintf(f, "%.3f %s %u r%lld\n", double(ns - LastRetraceSteadyNs()) * 1e-6, what, arg,
                 LastRetraceSteadyNs() / 1000000);
}

// PAL EUR 60 Hz mode (Otros pal60_speed): ModeSwitch::tick_table is read once per frame by
// fn_8001AB48; PAL's is 1P 1,1,1,1,2 -> 6 ticks per 5 frames = 120 % at 60 Hz (menus keep their
// normal pace), NTSC's the original of this version.
// Notas: docs/notas_codigo.md#pal60-speed-pal-eur-at-60-hz
constexpr uint8_t kNtscTicks = 1u, kPalTicks = 2u;
constexpr uint32_t kSettingsSize = 0x2Cu;  // enough of ModeSwitch for the ones used here
namespace sh {
void Pal60ModeFrame() {
    static bool s_on = false;  // set by us: put NTSC's back once when switched off
    const bool on = g_settings.pal60_speed;
    if (!on && !s_on)
        return;
    const game::ModeSwitch settings = game::mode_switch();
    if (!IsGuestRam(settings.address, kSettingsSize))
        return;
    settings.tick_table() = on ? kPalTicks : kNtscTicks;
    s_on = on;
}
}  // namespace sh

// SetRetracesPerFrame(n): the game asks for 2 in split screen.
// 2P at 60 FPS (Otros two_player_60): one retrace per frame, one world tick per frame.
// Notas: docs/notas_codigo.md#hle-2p-at-60-fps
void hook_fn_801AD5E0(PPCContext& ctx, uint8_t*) {
    auto& retraces_per_frame = ctx.r[3];
    if (sh::g_settings.two_player_60 && retraces_per_frame == 2u)
        retraces_per_frame = 1u;
}
// How many screen refreshes the game's last frame took, as far as they are caught up: 1 when the PC keeps up.
static uint32_t g_refreshes_of_frame = 1;
// A slow PC takes about the same for every frame: all of it is caught up. A load or a hitch comes alone among short
// frames: the game goes on from there, or the player would be somewhere else after it.
uint32_t sh::RefreshesExpected() {
    constexpr uint32_t kHitch = 8u;
    return g_refreshes_of_frame * 2u + kHitch;
}
static bool g_menu_tick_only = false;  // a tick of the menus is running, with no picture and no wait

// VIWaitForRetrace: sleeps until the next screen refresh. The game ends every frame here, and a frame that was a
// moment late slept through a whole refresh more: 17 ms became 33, and 60 FPS became 30. The refresh it waits for
// has gone by already, so it goes on at once.
// Notas: docs/notas_codigo.md#hle-steady-speed
PPC_EXTERN_FUNC(sub_801DC758_orig);
void wrap_VIWaitForRetrace(PPCContext& ctx, uint8_t* base) {
    constexpr uint32_t kEndOfFrame = 0x8001D738u;  // return address in fn_8001D718, the game's wait for a frame
    if (uint32_t(ctx.lr) != kEndOfFrame) {
        sub_801DC758_orig(ctx, base);
        return;
    }
    if (g_menu_tick_only)
        return;
    const auto refreshes = [] { return game::retrace_count() + sh::RetracesSkipped(); };
    static uint32_t s_last = 0;
    const game::ModeSwitch mode = game::mode_switch();
    const bool at_30 = sh::IsGuestRam(mode.address, kSettingsSize) && mode.two_players() != 0 &&
                       !sh::g_settings.two_player_60;
    // A video sets the pace of its own frames.
    const bool late = refreshes() - s_last >= (at_30 ? 2u : 1u) && !sh::MovieLoaded();
    if (!late)
        sub_801DC758_orig(ctx, base);
    const uint32_t now = refreshes();
    constexpr uint32_t kMost = 60u;  // full speed down to 1 FPS
    g_refreshes_of_frame = std::min({now - s_last, sh::RefreshesExpected(), kMost});
    // The game reads the controllers now, for the first of the ticks that catch up. The pause menu runs none.
    const uint32_t own_ticks = at_30 ? 2u : 1u;
    const uint32_t behind = std::max(g_refreshes_of_frame, own_ticks) - own_ticks;
    const game::Action action = game::action();
    sh::PadsBehind(action.state() == game::ActionState::Paused ? 0u : behind);
    if (behind > 0 && action.state() == game::ActionState::Goal)  // its wait for the results counts frames
        action.goal_frames() = action.goal_frames() + behind / own_ticks;
    s_last = now;
}

// The game runs one world tick per frame (two in split screen at 30 FPS), so it went in slow motion when a frame took
// more refreshes than that. Here, once the frame's own ticks are done, the ticks owed (refreshes x ticks per refresh -
// ticks run) run too: fn_8001AB48 reads the count again after fn_800215A8 and ticks while it is above 0.
// Notas: docs/notas_codigo.md#hle-steady-speed
static void SteadySpeedTick(game::Action action, bool one_own_tick) {
    // The loop reads the controllers again before one tick only: the one with ticks_per_frame - 1 to go (the second of
    // a split screen frame). Each extra tick is made that one, or a button just pressed would be new in all of them.
    const auto read_controllers_first = [&] {
        action.ticks_per_frame() = action.ticks_left() + 1u;
        sh::PadsBehind(action.ticks_left() - 1u);
    };
    static unsigned s_ran = 0;    // ticks run this frame
    static bool s_extra = false;  // ... and the extra ones are running
    static double s_debt = 0.0;   // ticks owed
    ++s_ran;
    if (one_own_tick && !s_extra)  // split screen at 60 FPS: not the two of its 30
        action.ticks_left() = 0u;
    if ((int32_t)action.ticks_left() > 0) {  // this frame's ticks are not done yet
        if (s_extra)
            read_controllers_first();
        return;
    }
    if (s_extra) {  // the extra ticks just ran
        s_extra = false;
        action.ticks_per_frame() = std::exchange(s_ran, 0u);  // the animated textures move on by this many
        return;
    }
    const double per_refresh = sh::g_settings.pal60_speed ? 1.2 : 1.0;
    s_debt = std::max(s_debt + g_refreshes_of_frame * per_refresh - s_ran, -2.0);
    if (s_debt < 1.0) {
        action.ticks_per_frame() = std::exchange(s_ran, 0u);
        return;
    }
    const uint32_t extra = static_cast<uint32_t>(s_debt);
    s_debt -= extra;
    action.ticks_left() = extra;
    read_controllers_first();
    s_extra = true;
}

// Tests: SH_TICK_LOG=1 logs the ticks (one per call) and the frames of each second, and the presses of the buttons that
// the ticks have seen. The ticks stay at 60 on any PC, and each press is seen by one.
static void LogSpeed(const char* what) {
    using clock = std::chrono::steady_clock;
    static const bool s_log = std::getenv("SH_TICK_LOG") != nullptr;
    static clock::time_point s_start = clock::now();
    static unsigned s_ticks = 0, s_presses = 0;
    static uint64_t s_frames = 0;
    if (!s_log)
        return;
    ++s_ticks;
    s_presses += game::pad(0).pressed() != 0;
    if (clock::now() - s_start < std::chrono::seconds(1))
        return;
    sh::Log("%s: %u ticks de mundo/s, %llu frames/s, %u pulsaciones en total", what, s_ticks,
            static_cast<unsigned long long>(sh::g_frames_drawn - s_frames), s_presses);
    s_start = clock::now(), s_ticks = 0, s_frames = sh::g_frames_drawn;
}

// EasySelect_Loop: a frame of the menus, which run one tick per frame too. The ticks owed run first, without the picture
// or the wait. Each one reads the controllers again, so a button that is pressed counts once.
PPC_EXTERN_FUNC(sub_800A99F8_orig);
void wrap_fn_800A99F8(PPCContext& ctx, uint8_t* base) {
    const uint32_t menus = ctx.r[3];
    const auto running = [] {
        return game::menu_host().state() == game::MenuHost::kStateRunning && !sh::MovieLoaded();
    };
    const uint32_t refreshes = g_refreshes_of_frame;
    for (uint32_t tick = 1; tick < refreshes && running(); ++tick) {
        LogSpeed("Menu");
        sh::PadsBehind(refreshes - tick - 1u);  // for the tick after this one: it reads them at its end
        g_menu_tick_only = true;
        sub_800A99F8_orig(ctx, base);
        g_menu_tick_only = false;
        if (ctx.r[3] != 0)  // the menus end here
            return;
        ctx.r[3] = menus;
    }
    sh::PadsBehind(0u);
    if (running())
        LogSpeed("Menu");
    sub_800A99F8_orig(ctx, base);
}
PPC_EXTERN_FUNC(sub_800A96D4_orig);
void wrap_fn_800A96D4(PPCContext& ctx, uint8_t* base) {
    if (!g_menu_tick_only)
        sub_800A96D4_orig(ctx, base);
}

// The pause menu and the stage's loading screen move on by 1/60 s per call. With no world ticks, a frame calls them
// once: here, once for each refresh it took.
static void StepEachRefresh(PPCContext& ctx, uint8_t* base, void (*step)(PPCContext&, uint8_t*)) {
    const uint32_t screen = ctx.r[3];
    for (uint32_t i = std::max(g_refreshes_of_frame, 1u); i > 0; --i) {
        ctx.r[3] = screen;
        step(ctx, base);
    }
}
PPC_EXTERN_FUNC(sub_800BFCD0_orig);
void wrap_fn_800BFCD0(PPCContext& ctx, uint8_t* base) {
    if (game::action().state() == game::ActionState::Paused)
        StepEachRefresh(ctx, base, sub_800BFCD0_orig);
    else
        sub_800BFCD0_orig(ctx, base);
}
PPC_EXTERN_FUNC(sub_8012DD34_orig);
void wrap_fn_8012DD34(PPCContext& ctx, uint8_t* base) {
    constexpr uint32_t kReading = 0x80112D00u, kStageLoop = 0x8001B3FCu;  // return addresses of the calls per frame
    if (ctx.lr == kReading || ctx.lr == kStageLoop)
        StepEachRefresh(ctx, base, sub_8012DD34_orig);
    else
        sub_8012DD34_orig(ctx, base);
}

// fn_800215A8 ends each world tick in fn_8001AB48, the loop that runs the frame's ticks (what else it does is not
// known). The count of ticks left is one less by then: changed here, the frame runs more or fewer.
void hook_fn_800215A8(PPCContext& ctx, uint8_t*) {
    constexpr uint32_t kTickLoop = 0x8001AE9Cu;  // return address there
    if (ctx.lr != kTickLoop)
        return;
    const game::Action action{uint32_t(ctx.r[25])};  // that loop keeps it in r25
    if (!sh::IsGuestRam(action.address, 0x100u))
        return;
    const game::ModeSwitch settings = game::mode_switch();
    const bool two_players = sh::IsGuestRam(settings.address, kSettingsSize) && settings.two_players() != 0;
    LogSpeed(two_players ? "2P" : "1P");
    SteadySpeedTick(action, two_players && sh::g_settings.two_player_60);
}

// GXDrawDone: the game waits until everything drawn so far is finished.
void hook_GXDrawDone(PPCContext&, uint8_t*) {
    FrameTrace("drawdone", 0);
    dol_aurora_gx_fence([](unsigned) { GpuFenceDone(false, 0); }, 0);
}

// GXSetDrawSync(token): the game wants to know when the drawing reaches this point.
void hook_GXSetDrawSync(PPCContext& ctx, uint8_t*) {
    const uint32_t token = ctx.r[3] & 0xFFFFu;
    FrameTrace("setsync", token);
    dol_aurora_gx_fence([](unsigned done) { GpuFenceDone(true, (uint16_t)done); }, token);
}

// RealMode(fn): runs a BAT/memory-config routine with translation off. Native memory needs none.
void hle_RealMode(PPCContext&, uint8_t*) {}

// MSL memcpy(dst, src, n) / memset(dst, c, n) (config/recomp.ini [wrap]): native when both ranges
// are in MEM1, the recompiled routine otherwise. MSL's memcpy copies backwards when dst > src, so it
// behaves like memmove. Both return dst (r3 is left untouched). SH_GUEST_MEMCPY=1: always the guest
// routines.
static bool GuestMemRoutines() {
    static const bool on = std::getenv("SH_GUEST_MEMCPY") != nullptr;
    return on;
}
PPC_EXTERN_FUNC(sub_800031E8_orig);
void wrap_memcpy(PPCContext& ctx, uint8_t* base) {
    const uint32_t n = ctx.r[5];
    if (n != 0 && !GuestMemRoutines()) {
        uint8_t* d = sh::GuestPtr(ctx.r[3], n);
        const uint8_t* s = sh::GuestPtr(ctx.r[4], n);
        if (d != nullptr && s != nullptr) {
            std::memmove(d, s, n);
            return;
        }
    }
    sub_800031E8_orig(ctx, base);
}
PPC_EXTERN_FUNC(sub_80003100_orig);
void wrap_memset(PPCContext& ctx, uint8_t* base) {
    const uint32_t n = ctx.r[5];
    if (n != 0 && !GuestMemRoutines()) {
        if (uint8_t* d = sh::GuestPtr(ctx.r[3], n)) {
            std::memset(d, static_cast<int>(ctx.r[4] & 0xFFu), n);
            return;
        }
    }
    sub_80003100_orig(ctx, base);
}

// Draw-sync check (fn_801B2894): wait for the render thread before the caller spins again, except
// for the two callers that only look once (#146).
// Notas: docs/notas_codigo.md#hle-draw-sync-wait
PPC_EXTERN_FUNC(sub_801B2894_orig);
void wrap_fn_801B2894(PPCContext& ctx, uint8_t* base) {
    constexpr uint32_t kLooksOnce1 = 0x802268B4u, kLooksOnce2 = 0x801ABB00u;  // return addresses in those two
    const uint32_t caller = uint32_t(ctx.lr);
    sub_801B2894_orig(ctx, base);
    const bool reached = ctx.r[3] != 0;
    if (!reached && caller != kLooksOnce1 && caller != kLooksOnce2 && dol_aurora_gx_threaded())
        sh::IdleForGpu();
}

// MODESWITCH::SetModeSwitch (config/recomp.ini [wrap]): the language given to the game.
PPC_EXTERN_FUNC(sub_8001F4E8_orig);
void wrap_SetModeSwitch__10MODESWITCHF15MODESWITCH_ENUMi(PPCContext& ctx, uint8_t* base) {
    const uint32_t setting = ctx.r[4], value = ctx.r[5];
    if (setting == uint32_t(game::Setting::Language))  // fn_8011273C loads its texture dictionary
        sh::g_lang_txd = int(int8_t(value));
    sub_8001F4E8_orig(ctx, base);
    sh::Pal60ModeFrame();  // the ctor / a mode switch must not reset the tick table while pal60_speed is on
}

// Which object each draw is, for the frame interpolation's pairing (XF tags, sh::GxTagObject): the
// atomic being drawn and, when its frame was just translated to a vector that lives in the object (not
// on the stack), that vector: one ring of a ring group (ringDisp draws every ring with one shared
// model), one segment of a Klagen laser (DispLaserBeam). Copies of one mesh drawn by different objects,
// or blinking (a ring skips 1 frame in 4, crate debris 2 in 4), then pair with themselves.
// RwFrameTranslate = fn_8019EB94 (r3 frame, r4 vector, r5 combine); the default atomic render callback
// fn_8014F1B0 (r3 atomic) ends every atomic render chain. Notas: docs/notas_codigo.md#hle-object-tags
// The vector names the copy only while the frame still sits where that translate put it (g_tr_pos,
// its local position): moved since by other means (another object, a later frame, another
// stage reusing the frame), the last translate is stale and the draw has no instance.
static uint32_t g_tr_vec = 0, g_tr_pos[3] = {};
static game::rw::Frame g_tr_frame{0};
constexpr uint32_t kStackReach = 0x10000u;  // from r1
// RwFrameTranslate(frame, vector, combine): remembers the vector and where the frame ended.
PPC_EXTERN_FUNC(sub_8019EB94_orig);
void wrap_fn_8019EB94(PPCContext& ctx, uint8_t* base) {
    const uint32_t vector = uint32_t(ctx.r[4]);
    // A local vector (on this thread's stack, just above r1) is the same for every copy: no instance.
    const bool on_stack = vector - uint32_t(ctx.r[1]) < kStackReach;
    g_tr_frame = {uint32_t(ctx.r[3])};
    g_tr_vec = on_stack ? 0u : vector;
    sub_8019EB94_orig(ctx, base);
    for (uint32_t c = 0; c < 3; ++c)
        g_tr_pos[c] = g_tr_frame.local().position().bits(c);
}
// fn_8014F1B0(atomic): draws one model, with the tag of who it is.
PPC_EXTERN_FUNC(sub_8014F1B0_orig);
void wrap_fn_8014F1B0(PPCContext& ctx, uint8_t* base) {
    const uint32_t atomic = uint32_t(ctx.r[3]);
    uint32_t inst = sh::g_afterimage;
    if (inst == 0u && g_tr_vec != 0u) {
        // The translated frame is the atomic's or one of its parents.
        game::rw::Frame f{game::rw::object_frame(atomic)};
        for (int k = 0; k < 4 && f.address != 0u && sh::IsGuestRam(f.address); ++k, f = {f.parent()})
            if (f.address == g_tr_frame.address) {
                const game::Vec3 at = f.local().position();
                if (at.bits(0) == g_tr_pos[0] && at.bits(1) == g_tr_pos[1] && at.bits(2) == g_tr_pos[2])
                    inst = g_tr_vec;
                break;
            }
    }
    sh::GxTagObject(atomic, inst);
    sub_8014F1B0_orig(ctx, base);
    sh::GxTagObject(0u, 0u);
}

// Stage HUD load (game_disp<team><language>.one, config/recomp.ini [wrap]): its language.
PPC_EXTERN_FUNC(sub_800C731C_orig);
void wrap_fn_800C731C(PPCContext& ctx, uint8_t* base) {
    sub_800C731C_orig(ctx, base);
    sh::StageHudLoaded();  // the language the HUD is now in
}

// sh::GxTagHud; gxcore.cpp has the same list. From kTagPlayerHud on: of one of two players.
constexpr uint32_t kTagNone = 0u, kTagStageHud = 1u, kTagLoadingScreen = 2u;
constexpr uint32_t kTagPlayerHud = 3u, kTagBobsledTime = 4u, kTagBobsledLaps = 5u;
constexpr uint32_t kTagPowerGauge = 6u, kTagWins = 7u;

// Two players: the tag of what `caller` (a return address) draws, if it is of one of them. The pause menu and the
// messages, which the stage HUD's function also calls, are for the whole screen.
static uint32_t PlayerHudTag(uint32_t caller) {
    constexpr uint32_t kStageHud = 0x800C4C18u, kStageHudEnd = 0x800C59C4u;
    constexpr uint32_t kBobsledCrown = 0x8011519Cu, kBobsledTime = 0x801154BCu;
    constexpr uint32_t kBobsledLaps = 0x80115A38u, kBobsledEnd = 0x80115BB4u;
    constexpr uint32_t kWins = 0x801212C8u, kWinsEnd = 0x801213CCu;  // after the bar of the race
    uint32_t tag = kTagNone;
    if (caller >= kStageHud && caller < kStageHudEnd)
        tag = kTagPlayerHud;
    else if (caller >= kBobsledCrown && caller < kBobsledEnd)
        tag = caller >= kBobsledTime && caller < kBobsledLaps ? kTagBobsledTime : kTagBobsledLaps;
    else if (caller >= kWins && caller < kWinsEnd)
        tag = kTagWins;
    return tag != kTagNone && game::mode_switch().two_players() != 0 ? tag : kTagNone;
}

static void DrawTagged(uint32_t tag, void (*draw)(PPCContext&, uint8_t*), PPCContext& ctx, uint8_t* base) {
    if (tag != kTagNone)
        sh::GxTagHud(tag);
    draw(ctx, base);
    if (tag != kTagNone)
        sh::GxTagHud(kTagNone);
}

// Stage HUD sprite draw (fn_8016E840, config/recomp.ini [wrap]): the game's routine for every piece of
// the stage HUD (counters, team icons, the chain score popups). Its draws are tagged, so the goal /
// results screen's plain 4:3 (gxcore g_hud_force_4x3) leaves them laid out as the HUD (#49).
PPC_EXTERN_FUNC(sub_8016E840_orig);
void wrap_fn_8016E840(PPCContext& ctx, uint8_t* base) {
    static int s_depth = 0;
    if (s_depth++ == 0) {
        const uint32_t tag = PlayerHudTag(uint32_t(ctx.lr));
        sh::GxTagHud(tag != kTagNone ? tag : kTagStageHud);
    }
    if (!sh::DrawComboNumber(ctx, base))
        sub_8016E840_orig(ctx, base);
    if (--s_depth == 0)
        sh::GxTagHud(kTagNone);
}

// The HUD's models of each member of a team: tables of three for player 1, then three for player 2.
constexpr uint32_t kLevelLights = 0x80253DB8u, kNoChangeMarks = 0x80253DD0u;
static bool IsOfPlayer(uint32_t player, uint32_t table, uint32_t model) {
    for (uint32_t member = 0; member < 3; ++member)
        if (model == sh::Read32(table + (player * 3u + member) * 4u))
            return true;
    return false;
}

PPC_EXTERN_FUNC(sub_8016F488);  // the game's 2D matrix: push
PPC_EXTERN_FUNC(sub_8016EAB4);  // set to none
PPC_EXTERN_FUNC(sub_8016F894);  // scale by f1, f2
PPC_EXTERN_FUNC(sub_8016F8FC);  // then move by f1, f2, before that scale
PPC_EXTERN_FUNC(sub_8016F860);  // pop
static void PushTextScale(PPCContext& ctx, uint8_t* base, float move_right) {
    constexpr float kTextWidth = 1.23115f;  // the game narrows player 1's models by as much
    const PPCContext saved = ctx;
    sub_8016F488(ctx, base);
    sub_8016EAB4(ctx, base);
    ctx.f[1] = kTextWidth;
    ctx.f[2] = 1.f;
    sub_8016F894(ctx, base);
    ctx.f[1] = move_right;
    ctx.f[2] = 0.f;
    sub_8016F8FC(ctx, base);
    ctx = saved;
}

// A 2D model (config/recomp.ini [wrap]): in the stage HUD, the team wheels, the Team Blast gauge and the ring.
//
// Two players: the game places player 1's level lights and no-change marks for the scale that the HUD's texts leave set
// for the next frame. A model stays where it was first drawn, so lights that are on in the HUD's first frame, before any
// text, ended up beside the team. They are always drawn with that scale. In special stages the game (fn_800C420C) places
// player 2's marks like player 1's, on player 1's team: they are moved back to player 2's.
PPC_EXTERN_FUNC(sub_802048CC_orig);
void wrap_fn_802048CC(PPCContext& ctx, uint8_t* base) {
    constexpr float kFromPlayer1To2 = 288.f / 640.f;  // of the width of the screen
    const uint32_t tag = PlayerHudTag(uint32_t(ctx.lr)), model = uint32_t(ctx.r[3]);
    const bool of_player_1 =
        tag == kTagPlayerHud && (IsOfPlayer(0, kLevelLights, model) || IsOfPlayer(0, kNoChangeMarks, model));
    const bool misplaced = tag == kTagPlayerHud && IsOfPlayer(1, kNoChangeMarks, model) && game::InSpecialStage();
    if (of_player_1 || misplaced)
        PushTextScale(ctx, base, misplaced ? kFromPlayer1To2 : 0.f);
    DrawTagged(tag, sub_802048CC_orig, ctx, base);
    if (of_player_1 || misplaced)
        sub_8016F860(ctx, base);
}

// 2D vertices (config/recomp.ini [wrap]): in the stage HUD, the crown of a bobsled race and the wins of each player.
PPC_EXTERN_FUNC(sub_801942C0_orig);
void wrap_fn_801942C0(PPCContext& ctx, uint8_t* base) {
    DrawTagged(PlayerHudTag(uint32_t(ctx.lr)), sub_801942C0_orig, ctx, base);
}

// The power gauge of a special stage, and its message when full (config/recomp.ini [wrap]).
static uint32_t PowerGaugeTag() { return game::mode_switch().two_players() != 0 ? kTagPowerGauge : kTagNone; }
PPC_EXTERN_FUNC(sub_9225FFB0_orig);
void wrap_fn_16_5FEB4(PPCContext& ctx, uint8_t* base) { DrawTagged(PowerGaugeTag(), sub_9225FFB0_orig, ctx, base); }
PPC_EXTERN_FUNC(sub_92260F34_orig);
void wrap_fn_16_60E38(PPCContext& ctx, uint8_t* base) { DrawTagged(PowerGaugeTag(), sub_92260F34_orig, ctx, base); }

// Stage loading screen (TObjStageTitle::Disp, fn_8012DAD8, config/recomp.ini [wrap]): its draws are
// tagged, so gxcore lays them out as that screen (4:3, centred) from the first to the last one.
// Notas: docs/notas_codigo.md#gxcore-loading-screen-layout
PPC_EXTERN_FUNC(sub_8012DAD8_orig);
void wrap_fn_8012DAD8(PPCContext& ctx, uint8_t* base) {
    sh::GxTagHud(kTagLoadingScreen);
    sub_8012DAD8_orig(ctx, base);
    sh::GxTagHud(kTagNone);
}

// Playable character display (speed / flying / power type, config/recomp.ini [wrap]): everything
// drawn inside is tagged as the playable characters, so "model shine" off only touches them.
PPC_EXTERN_FUNC(sub_8006B908_orig);
PPC_EXTERN_FUNC(sub_80076560_orig);
PPC_EXTERN_FUNC(sub_800813F4_orig);
namespace {
int g_player_draw_depth = 0;
template <void (*Orig)(PPCContext&, uint8_t*)>
void PlayerDisp(PPCContext& ctx, uint8_t* base) {
    if (g_player_draw_depth++ == 0)
        sh::GxTagPlayer(true);
    Orig(ctx, base);
    if (--g_player_draw_depth == 0)
        sh::GxTagPlayer(false);
}
}  // namespace
// Disp of a Speed, a Fly and a Power character in a stage: draws it.
void wrap_fn_8006B908(PPCContext& ctx, uint8_t* base) { PlayerDisp<sub_8006B908_orig>(ctx, base); }
void wrap_fn_80076560(PPCContext& ctx, uint8_t* base) { PlayerDisp<sub_80076560_orig>(ctx, base); }
void wrap_fn_800813F4(PPCContext& ctx, uint8_t* base) { PlayerDisp<sub_800813F4_orig>(ctx, base); }
// The same characters in the advertise menus (team select, story): adv_player Disp (fn_1_5CBC),
// so the "model shine" setting also reaches them there (user request).
PPC_EXTERN_FUNC(sub_90005DA8_orig);
void wrap_fn_1_5CBC(PPCContext& ctx, uint8_t* base) {
    sh::ApplyOmegaMenuEyes(ctx, base, ctx.r[3]);
    PlayerDisp<sub_90005DA8_orig>(ctx, base);
}

// The same characters' Exec (adv_player), once per frame.
// Team select: Otros nitpick_team_select runs a new character's first Exec three times (no missing
// wings / eyelids on its first frames). Off = the original.
// Notas: docs/notas_codigo.md#hle-team-select-first-frames
PPC_EXTERN_FUNC(sub_90005F78_orig);
void wrap_fn_1_5E8C(PPCContext& ctx, uint8_t* base) {
    const uint32_t character = ctx.r[3];
    const game::Value<uint32_t> frames_shown{character + 0x194u};
    const int runs = sh::g_settings.nitpick_team_select && frames_shown == 0u ? 3 : 1;
    for (int i = 0; i < runs; ++i) {
        ctx.r[3] = character;
        sub_90005F78_orig(ctx, base);
    }
    sh::MoveChallengeCheese(ctx, base, character);
}

// Story select (advertiseD ADV_STORY OnExec, once per frame, r3 = the task): the controller light
// takes the colour of the team page under the cursor (pad_led.cpp).
PPC_EXTERN_FUNC(sub_900081F8_orig);
void wrap_fn_1_810C(PPCContext& ctx, uint8_t* base) {
    const uint32_t story_screen = ctx.r[3];
    sh::PadLedNoteStory(story_screen);
    sub_900081F8_orig(ctx, base);
}

namespace sh {
void RelLinked(uint32_t header, uint32_t bss);
void RelUnlinked(uint32_t header);
}

// OSLink(module, bss): record where each section of the module lives before the guest relocates it.
void hook_OSLink(PPCContext& ctx, uint8_t*) {
    const uint32_t module = ctx.r[3], bss = ctx.r[4];
    sh::RelLinked(module, bss);
}
// OSUnlink(module): it is about to go.
void hook_OSUnlink(PPCContext& ctx, uint8_t*) {
    sh::RelUnlinked(ctx.r[3]);
    sh::TeamBlastHomingUnlinked();
}


#include <set>
// Diagnostics (SH_TRACE_PC): who goes to sleep, and alarms being armed.
namespace {
std::atomic<uint64_t> g_last_draw_tb{0};
bool g_drawn_since_tick = true;
}
void sh::NoteFrameDrawn() {
    g_last_draw_tb.store(sh::TimebaseNow(), std::memory_order_relaxed);
    g_drawn_since_tick = true;
}

// Undrawn frames make the next retrace fire at once: no 4-6 frame freezes in menu loads.
// SH_REAL_LOAD_PACING=1 keeps the console pacing.
// Notas: docs/notas_codigo.md#hle-load-pacing
static void FastUndrawnFrame(PPCContext& ctx) {
    static const bool off = std::getenv("SH_REAL_LOAD_PACING") != nullptr;
    constexpr uint32_t kRetraceQueue = 0x8042CC84u;  // VI retrace queue (VIWaitForRetrace)
    constexpr uint32_t kFrameTick = 0x8001D738u;     // return address in fn_8001D718, the game's wait for a frame
    // Not in movie mode (movieD): a 30 fps video leaves every other game frame undrawn, and the
    // ending's staff roll scrolls per game frame (y -= speed): early retraces ran the credits
    // several times too fast while Sofdec kept the video at real time.
    const uint32_t queue = ctx.r[3];
    if (off || queue != kRetraceQueue)
        return;
    const game::StackFrame sleep{uint32_t(ctx.r[1])};
    const game::StackFrame wait_for_retrace{sleep.caller()};
    if (!IsGuestRam(wait_for_retrace.address))
        return;
    const uint32_t caller = wait_for_retrace.return_address();
    bool fast = false;
    if (caller == kFrameTick) {
        FrameTrace("tickwait", 0);
        fast = !g_drawn_since_tick;
        g_drawn_since_tick = false;
        // SH_TICK_LOG=1: game ticks per second and how many followed an undrawn frame.
        static const bool s_log = std::getenv("SH_TICK_LOG") != nullptr;
        static uint64_t s_t0 = 0;
        static unsigned s_ticks = 0, s_undrawn = 0;
        if (s_log) {
            const uint64_t now = sh::TimebaseNow();
            ++s_ticks, s_undrawn += fast ? 1u : 0u;
            if (now - s_t0 >= kTimebaseHz) {
                Log("ticks: %u/s, %u after an undrawn frame%s", s_ticks, s_undrawn, sh::MovieLoaded() ? " (movie)" : "");
                s_t0 = now, s_ticks = s_undrawn = 0;
            }
        }
        if (sh::MovieLoaded())
            fast = false;
    }
    static unsigned s_run = 0;  // consecutive early retraces, bounded
    if (fast && s_run < 600u) {
        ++s_run;
        sh::RequestEarlyRetrace();
    } else if (!fast) {
        s_run = 0;
    }
}

// CRI's file server stays at console pacing (one sector per vsync).
// Notas: docs/notas_codigo.md#hle-cri-file-server-pacing

// OSSleepThread(queue): the thread waits for something.
void hook_OSSleepThread(PPCContext& ctx, uint8_t*) {
    FastUndrawnFrame(ctx);
    static bool trace = std::getenv("SH_TRACE_PC") != nullptr;
    static std::set<uint64_t> seen;
    const uint32_t queue = ctx.r[3];
    if (trace && seen.insert((uint64_t)ctx.lr << 32 | queue).second) {
        const game::StackFrame caller{game::StackFrame{uint32_t(ctx.r[1])}.caller()};
        const game::StackFrame its_caller{caller.address ? caller.caller() : 0u};
        Log("OSSleepThread(queue %08X) from %08X %s <- %08X <- %08X", queue, ctx.lr, SymbolName(ctx.lr),
            caller.address ? caller.return_address() : 0u, its_caller.address ? its_caller.return_address() : 0u);
    }
}
// OSSetAlarm(alarm, time, function): calls the function after that time.
void hook_OSSetAlarm(PPCContext& ctx, uint8_t*) {
    // The DVD library gives a read 10 to 20 s; then its alarm (AlarmHandlerForTimeout) takes the drive for broken
    // until the game is closed. Here a read always ends, done or failed, and a disk that wakes up, a cloud folder or
    // the PC back from sleep can take longer: that alarm never goes off (the read cancels it when it ends).
    constexpr uint32_t kDvdTimeoutHandler = 0x801D7B34u, kNever = 0x00FFFFFFu;
    const uint32_t handler = ctx.r[7];
    auto& ticks_high = ctx.r[5];  // the ticks are 64 bits: r5 and r6
    if (handler == kDvdTimeoutHandler)
        ticks_high = kNever;
    static bool trace = std::getenv("SH_TRACE_PC") != nullptr;
    static std::set<uint32_t> seen;
    if (trace && seen.insert(ctx.lr).second)
        Log("OSSetAlarm(ticks %08X%08X) from %s", ctx.r[5], ctx.r[6], SymbolName(ctx.lr));
}


// adxf_LoadPtBothNw(..., r9 = buffer, r10 = its size): the game reads the table of the voices' file by 2 KB, one
// read each frame, and nothing else goes on: 0.3 s before the first picture. In a bigger buffer it is one read.
PPC_EXTERN_FUNC(sub_8021D1E0_orig);
void wrap_adxf_LoadPtBothNw(PPCContext& ctx, uint8_t* base) {
    ctx.r[9] = sh::kReadBuffer;
    ctx.r[10] = sh::kReadBufferSize;
    sub_8021D1E0_orig(ctx, base);
}

// ---- PRS decompression (Expand2__FPvPv) ------------------------------------------------------
constexpr uint32_t kPrsExpand = 0x800D52ACu, kPrsLoop = 0x800D52C0u;  // the function and its loop

// Native SEGA PRS decoder, same output as the game's routine. Interrupts are checked every 16 KB
// of output (the guest loop checks them per token), so audio/DVD callbacks are not held back.
// Damaged data stops at the end of the RAM, or at a copy from before the output, and what was written is returned. The room
// left is looked at once each 8 bits (up to 8 tokens); only close to an end, at every token.
static uint32_t Prs(PPCContext& ctx, uint8_t* base, uint32_t src_ea, uint32_t dst_ea, uint8_t* out_override) {
    constexpr ptrdiff_t kGroupIn = 32, kGroupOut = 4096;  // more than 8 tokens take and give
    // Bytes from there to the end of the RAM, or of its uncached mirror; 0 outside.
    auto room = [](uint32_t ea) -> uint32_t {
        const uint32_t at = ea & 0x3FFFFFFFu;
        return ea >= kGuestRamStart && at < kGuestRamSize ? kGuestRamSize - at : 0u;
    };
    const uint8_t* s = PPC_HOST(base, src_ea);
    uint8_t* const d0 = out_override ? out_override : PPC_HOST(base, dst_ea);
    uint8_t* d = d0;
    const uint8_t* const s_end = s + room(src_ea);
    const uint8_t* const d_end = d + room(dst_ea);
    bool edge = true;
    uint32_t bits = 0, nbits = 1;
    auto bit = [&]() -> uint32_t {
        if (--nbits == 0) {
            nbits = 8;
            edge = s_end - s < kGroupIn || d_end - d < kGroupOut;
            bits = s != s_end ? *s++ : 0u;  // at the end: a copy, which finds no room
        }
        const uint32_t b = bits & 1u;
        bits >>= 1;
        return b;
    };
    auto fits = [&](ptrdiff_t in, ptrdiff_t out) { return !edge || (s_end - s >= in && d_end - d >= out); };
    uint8_t* next_check = d + 16384;
    bool good = false;
    for (;;) {
        if (bit()) {
            if (!fits(1, 1))
                break;
            *d++ = *s++;
            continue;
        }
        int32_t off;
        uint32_t len;
        if (bit()) {
            if (!fits(2, 0))
                break;
            const uint32_t lo = s[0], v = lo | (uint32_t)s[1] << 8;
            s += 2;
            if (v == 0) {
                good = true;
                break;
            }
            off = (int32_t)((v >> 3) | 0xFFFFE000u);
            len = lo & 7u;
            if (len == 0 && !fits(1, 0))
                break;
            len = len == 0 ? (uint32_t)*s++ + 1u : len + 2u;
        } else {
            len = bit() << 1;
            len |= bit();
            len += 2u;
            if (!fits(1, 0))
                break;
            off = (int32_t)((uint32_t)*s++ | 0xFFFFFF00u);
        }
        if (d - d0 < -off || !fits(0, len))
            break;
        const uint8_t* from = d + off;
        if ((uint32_t)-off >= len) {
            std::memcpy(d, from, len);
        } else {
            for (uint32_t i = 0; i < len; ++i)  // overlapping run: forward byte copy repeats the pattern
                d[i] = from[i];
        }
        d += len;
        if (d >= next_check && out_override == nullptr) {
            next_check = d + 16384;
            if (g_ppc_irq_pending)
                ppc_interrupt_check(ctx, base, kPrsLoop);
        }
    }
    static bool s_told = false;
    if (!good && !s_told) {
        s_told = true;
        Log("prs: datos danados en %08X, a los %u bytes; hacia %08X, %u bytes escritos", src_ea,
            (uint32_t)(s - PPC_HOST(base, src_ea)), dst_ea, (uint32_t)(d - d0));
    }
    return (uint32_t)(d - d0);
}

#ifdef SH_PRS_VERIFY
// Verification build (define SH_PRS_VERIFY and move Expand2__FPvPv from [hle] to [hook] in recomp.ini):
// decode natively into a host buffer, run the game's routine, compare. 2026-11-29: Seaside Hill load,
// 701 calls, 0 different; native 26.8 ms vs game 48.7 ms.
void hook_Expand2__FPvPv(PPCContext& ctx, uint8_t* base) {
    static thread_local bool inside = false;
    if (inside)
        return;
    static std::vector<uint8_t> buf(8u << 20);
    const uint32_t src = ctx.r[3], dst = ctx.r[4];
    const auto t0 = std::chrono::steady_clock::now();
    const uint32_t n = Prs(ctx, base, src, dst, buf.data());
    const auto t1 = std::chrono::steady_clock::now();
    PPCContext c = ctx;
    inside = true;
    LookupFunc(kPrsExpand)(c, base);
    inside = false;
    const auto t2 = std::chrono::steady_clock::now();
    const bool same = c.r[3] == n && std::memcmp(PPC_HOST(base, dst), buf.data(), n) == 0;
    static uint32_t calls = 0, bad = 0;
    static double native_ms = 0, guest_ms = 0;
    ++calls;
    bad += same ? 0 : 1;
    native_ms += std::chrono::duration<double, std::milli>(t1 - t0).count();
    guest_ms += std::chrono::duration<double, std::milli>(t2 - t1).count();
    char line[160];
    std::snprintf(line, sizeof line, "prs: %u llamadas, %u distintas, tam %u%s | nativo %.1f ms, juego %.1f ms", calls,
                  bad, n, same ? "" : " DISTINTA", native_ms, guest_ms);
    PerfText(line);
}
#else
void hle_Expand2__FPvPv(PPCContext& ctx, uint8_t* base) {
    const uint32_t src = ctx.r[3], dst = ctx.r[4], lr = ctx.lr;
    const uint32_t n = Prs(ctx, base, src, dst, nullptr);
    uint32_t m = sh::MainMenuAfterExpand(ctx, base, dst, n);  // MAIN.ANM: the EXIT card
    m = sh::OptionsAfterExpand(ctx, base, dst, m);           // OPTION.ANM: the PC hexagon
    sh::ChallengeTitleAfterExpand(dst, m);                   // Challenge's TITLE.ANM: the Spanish title
    // Debug: SH_DUMP_ANM=<dir> writes every Rt2dMaestro stream as the game reads it (maestro.py).
    static const char* s_dump = std::getenv("SH_DUMP_ANM");
    if (s_dump != nullptr && m >= 16u) {
        const uint8_t* p = sh::GuestPtr(dst, m);
        if (p != nullptr && game::IsMenuMovieFile(p)) {
            static unsigned s_n = 0;
            char path[512];
            std::snprintf(path, sizeof path, "%s/anm_%03u_%u.bin", s_dump, s_n++, m);
            if (FILE* f = std::fopen(path, "wb")) {
                std::fwrite(p, 1, m, f);
                std::fclose(f);
            }
        }
    }
    ctx.r[3] = m;
    ctx.lr = lr;
}
#endif

// Camera beginUpdate (fn_8019CAA4, config/recomp.ini [wrap]; r3 = camera): the F4 free camera
// (cheats.cpp) rewrites the main camera's frame here, after the game placed it and before this
// function syncs the dirty frames, so the view and its frustum follow it.
PPC_EXTERN_FUNC(sub_8019CAA4_orig);
void wrap_fn_8019CAA4(PPCContext& ctx, uint8_t* base) {
    sh::CheatFreecamApply(ctx, uint32_t(ctx.r[3]));
    const uint32_t camera = uint32_t(ctx.r[3]);
    sub_8019CAA4_orig(ctx, base);
    NoteCamera3D(camera);  // interp: this frame's camera, placed
    // A camera rendering into a texture (its frame buffer, or the raster it is a sub-raster of, is a
    // rwRASTERTYPECAMERATEXTURE: the characters' shadow maps) draws into the EFB only to copy it out:
    // its draws are tagged, so no screen-space layout (widescreen, HUD) touches them.
    bool to_texture = false;
    constexpr uint32_t kCameraSize = 0x68u, kRasterSize = 0x24u;  // enough of them for the fields used here
    if (const game::rw::Raster buffer{IsGuestRam(camera, kCameraSize) ? game::rw::Camera{camera}.frame_buffer() : 0u};
        sh::IsGuestRam(buffer.address, kRasterSize)) {
        const game::rw::Raster parent{buffer.parent()};
        const game::rw::Raster whole = sh::IsGuestRam(parent.address, kRasterSize) ? parent : buffer;
        to_texture = (whole.type() & game::rw::Raster::kTypeMask) == game::rw::Raster::kTypeCameraTexture;
    }
    sh::GxTagRenderTexture(to_texture);
}

// Camera endUpdate (fn_8019CA40, config/recomp.ini [wrap]): the texture camera's tag ends with it.
PPC_EXTERN_FUNC(sub_8019CA40_orig);
void wrap_fn_8019CA40(PPCContext& ctx, uint8_t* base) {
    sub_8019CA40_orig(ctx, base);
    sh::GxTagRenderTexture(false);
}

namespace {
// Amy can slide along an oblique landing with both contact records empty.
// Keep only the actual polygon selected by the original launch ray, never a guest pointer to it.
struct AmyLanding {
    uint32_t player, attr, normal[3], tick;
    double x, y, z, nx, nz, gap;
};
thread_local AmyLanding landings[8]{};

// POLYDATA: a polygon of the stage's collisions.
struct Polygon {
    static constexpr uint32_t kSize = 0x1Cu;
    // A wall to jump from has kWall; the game's own check (fn_80044FA4) refuses the ones with a bit of
    // kNotJumpable. kUnknown2 is left out as well: what it means is not known.
    static constexpr uint32_t kWall = 0x80000u, kNotJumpable = 0xC000u, kUnknown2 = 0x2u;
    uint32_t address;

    game::Vec3 normal() const { return {address + 0xCu}; }
    game::Value<uint32_t> attributes() const { return {address + 0x18u}; }
};

double Axis(game::Vec3 v, uint32_t axis) { return ppc_f32_to_f64(v.bits(axis)); }
double X(game::Vec3 v) { return Axis(v, 0); }
double Y(game::Vec3 v) { return Axis(v, 1); }
double Z(game::Vec3 v) { return Axis(v, 2); }

AmyLanding* LandingFor(game::Character amy) {
    constexpr uint32_t kCharacterSize = 0xA50u;  // enough of it for the fields used here
    if (!MovesetEnabled() || !IsGuestRam(amy.address, kCharacterSize) || amy.id() != uint8_t(game::CharacterId::Amy))
        return nullptr;
    const unsigned slot = amy.slot();
    return slot < 8 ? &landings[slot] : nullptr;
}

// hit: the point of the polygon the ray found.
void RememberLanding(game::Character amy, Polygon polygon, game::Vec3 hit) {
    auto* a = LandingFor(amy);
    if (!a)
        return;
    *a = {};
    if (!IsGuestRam(polygon.address, Polygon::kSize) || !IsGuestRam(hit.address, 12))
        return;
    constexpr double kHalfDegree = 0.008726;
    const uint32_t attr = polygon.attributes();
    const bool is_wall = (attr & (Polygon::kWall | Polygon::kNotJumpable | Polygon::kUnknown2)) == Polygon::kWall;
    if (!is_wall || !(std::abs(Y(polygon.normal())) < kHalfDegree))
        return;
    const double nx = X(polygon.normal()), nz = Z(polygon.normal());
    const double x = X(hit), y = Y(hit), z = Z(hit);
    const double dx = X(amy.position()) - x, dz = Z(amy.position()) - z;
    const double gap = dx*nx + dz*nz;
    // Leave straight jumps and grazing rays entirely to the game.
    if (!(gap > 10 && std::abs(dx*nz - dz*nx) > 0.5*gap && std::abs(nx*nx + nz*nz - 1) < 0.01))
        return;
    const game::Vec3 normal = polygon.normal();
    *a = {amy.address, attr, {normal.bits(0), normal.bits(1), normal.bits(2)}, 0, x, y, z, nx, nz, gap};
}

bool RecoverLanding(game::Character amy) {
    auto* a = LandingFor(amy);
    if (!a || a->player != amy.address || amy.move() != game::Move::WallJump)
        return false;
    const unsigned tick = amy.move_time();
    const double dx = X(amy.position()) - a->x, dz = Z(amy.position()) - a->z;
    const double gap = dx*a->nx + dz*a->nz;
    const bool stopped = a->tick + 1 == tick && std::abs(a->gap - gap) < 0.05;
    a->tick = tick;
    a->gap = gap;
    const game::Contact contact = amy.contact(), second = amy.second_contact();
    // Stay inside the observed contact envelope, within one unit of the ray hit
    // along the wall. Never override even a rejected contact (corners/obstacles).
    if (!stopped || tick > 30 || !(gap > 0 && gap <= 10 && std::abs(dx*a->nz - dz*a->nx) <= 1 &&
        std::abs(Y(amy.position()) - a->y) <= 1) || contact.attributes || second.attributes)
        return false;
    for (unsigned i = 0; i < 3; ++i)
        if (contact.normal.bits(i) || second.normal.bits(i))
            return false;
    for (unsigned i = 0; i < 3; ++i)
        contact.normal.bits(i) = a->normal[i];
    contact.attributes = a->attr;
    a->player = 0;
    return true;
}
}  // namespace

// The ray of a jump towards a wall (fn_8007D394): remembers which polygon it found for Amy.
PPC_EXTERN_FUNC(sub_80056440_orig);
void wrap_DetectLineCollisionWithPolygons__6OCTREEFPC5RwV3dPC5RwV3dP5RwV3dPFP8POLYDATA_i(PPCContext& ctx, uint8_t* base) {
    constexpr uint32_t kJumpRay = 0x8007D5CCu;  // return address in fn_8007D394
    if (uint32_t(ctx.lr) != kJumpRay) {
        sub_80056440_orig(ctx, base);
        return;
    }
    const game::Character character{uint32_t(ctx.r[29])};  // that function keeps it in r29
    const game::Vec3 hit{uint32_t(ctx.r[6])};
    sub_80056440_orig(ctx, base);
    const Polygon found{uint32_t(ctx.r[3])};
    RememberLanding(character, found, hit);
}

// Whether the character can hold on to the wall it touches. For Amy, touching nothing after her jump, the wall
// remembered above is tried.
PPC_EXTERN_FUNC(sub_80044FA4_orig);
void wrap_fn_80044FA4(PPCContext& ctx, uint8_t* base) {
    constexpr uint32_t kWallJumpLanding = 0x80083C3Cu;  // return address of the one call that decides it
    if (uint32_t(ctx.lr) != kWallJumpLanding) {
        sub_80044FA4_orig(ctx, base);
        return;
    }
    const game::Character character{uint32_t(ctx.r[3])};
    const bool recovered = RecoverLanding(character);
    sub_80044FA4_orig(ctx, base);  // the game still checks height, flags, angle and material
    const bool accepted = uint32_t(ctx.r[3]) != 0;
    if (recovered && !accepted) {
        const game::Contact contact = character.contact();
        for (unsigned i = 0; i < 3; ++i)
            contact.normal.bits(i) = 0;
        contact.attributes = 0;
    }
}

// Loads a character's animations.
// Amy wall pose (Others > Modifiers, anim_retarget.cpp) after the original animation archive load.
PPC_EXTERN_FUNC(sub_8003F3D8_orig);
void wrap_fn_8003F3D8(PPCContext& ctx, uint8_t* base) {
    const uint32_t player = uint32_t(ctx.r[3]);
    sub_8003F3D8_orig(ctx, base);
    sh::anim::AmyLoaded(ctx, player);
}

// The character holds on to a wall: its own clip for it is asked for.
// Let an in-progress action finish with its current clip. New requests use the
// same game-thread snapshot as the movement patches, without flushing the cache.
PPC_EXTERN_FUNC(sub_8007D750_orig);
void wrap_fn_8007D750(PPCContext& ctx, uint8_t* base) {
    const uint32_t player = uint32_t(ctx.r[3]);
    sub_8007D750_orig(ctx, base);
    sh::anim::WallRequested(player);
}

// Light Speed Dash. Amy and Espio, who do not have it in the original, do not have its clip either: the wall jump's.
constexpr uint16_t kClipLightDash = 0x5A, kClipWallJump = 0x45;
PPC_EXTERN_FUNC(sub_8007DFA8_orig);
void wrap_fn_8007DFA8(PPCContext& ctx, uint8_t* base) {
    const game::Character character{uint32_t(ctx.r[3])};
    sub_8007DFA8_orig(ctx, base);
    if (!sh::MovesetEnabled())
        return;
    const auto id = game::CharacterId(uint8_t(character.id()));
    if ((id == game::CharacterId::Amy || id == game::CharacterId::Espio) && character.animation() == kClipLightDash)
        character.animation() = kClipWallJump;  // native fw_jump, with its own existing cache entry
}

// Animation table release (r3 = player): give Amy's wall clip back first.
PPC_EXTERN_FUNC(sub_8003F308_orig);
void wrap_fn_8003F308(PPCContext& ctx, uint8_t* base) {
    const uint32_t player = uint32_t(ctx.r[3]);
    sh::anim::AmyRelease(ctx, player);
    sub_8003F308_orig(ctx, base);
}
