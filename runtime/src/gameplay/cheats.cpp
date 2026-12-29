// Otros > Trucos: keyboard cheats, each one only while its toggle is on (settings cheat_f4 / _f12 /
// _f5 / _f10, all off by default). F4 free camera, F12 full Team Blast, F5 instant win, F10 hide the 2D.
#include <SDL3/SDL_gamepad.h>
#include <SDL3/SDL_keyboard.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "ppc_recomp_shared.h"
#include "runtime.h"
#ifdef SH_DEBUG_TOOLS
extern "C" double aurora_burst_elapsed();
#endif

extern "C" void aurora_set_fps_overlay(bool enabled);
#ifdef SH_DEBUG_TOOLS
extern "C" void aurora_pcmenu_request_open();
extern "C" bool aurora_pcmenu_is_open();
#endif

namespace sh {
std::atomic<bool> g_cheat_hide_ui{false};  // F10: the game's 2D and the FPS counter hidden (read by the render thread)

namespace {
// Calls a guest function with up to 3 arguments from inside a hook, keeping the caller's registers.
uint32_t Call(PPCContext& ctx, uint32_t fn, uint32_t a0, uint32_t a1 = 0, uint32_t a2 = 0) {
    PPCContext saved = ctx;
    ctx.r[3] = a0;
    ctx.r[4] = a1;
    ctx.r[5] = a2;
    ctx.lr = 0;
    CallGuest(ctx, fn);
    const uint32_t ret = uint32_t(ctx.r[3]);
    ctx = saved;
    return ret;
}

#ifdef SH_DEBUG_TOOLS  // test aid (debugHeroes)
// Select on any pad opens the PC menu anywhere (the game goes on behind it, with a neutral pad). When let go, and
// only if the menu was closed when pressed: Select also closes it.
void SelectOpensPcMenu() {
    static bool held = false, open = false;
    bool now = false;
    int n = 0;
    if (SDL_JoystickID* pads = SDL_GetGamepads(&n); pads != nullptr) {
        for (int i = 0; i < n; ++i)
            if (SDL_Gamepad* pad = SDL_GetGamepadFromID(pads[i]); pad != nullptr)
                now |= SDL_GetGamepadButton(pad, SDL_GAMEPAD_BUTTON_BACK);
        SDL_free(pads);
    }
    if (now && !held)
        open = aurora_pcmenu_is_open();
    if (!now && held && !open)
        aurora_pcmenu_request_open();
    held = now;
}
#endif

// Edge-triggered; SDL keeps the keyboard state of our focused window only.
bool KeyPressed(int sc) {
    static bool down[SDL_SCANCODE_COUNT];
    int n = 0;
    const bool* keys = SDL_GetKeyboardState(&n);
    bool now = keys != nullptr && sc < n && keys[sc];
#ifdef SH_DEBUG_TOOLS
    // Tests: SH_DBG_KEYS="t:F12;t:F5" presses those keys at t seconds of the SH_BURST clock (hidden window: no focus).
    static const char* const s_keys = std::getenv("SH_DBG_KEYS");
    for (const char* k = s_keys; k != nullptr; k = std::strchr(k, ';')) {
        k += *k == ';';
        double t = 0.0;
        char name[16];
        if (std::sscanf(k, "%lf:%15[^;]", &t, name) == 2 && SDL_GetScancodeFromName(name) == sc)
            now |= aurora_burst_elapsed() >= t && aurora_burst_elapsed() < t + 0.15;
    }
#endif
    const bool hit = now && !down[sc];
    down[sc] = now;
    return hit;
}

int EnvInt(const char* name, int def) {
    const char* v = std::getenv(name);
    return v != nullptr ? std::atoi(v) : def;
}

constexpr uint32_t kSetGoalAction = 0x80019898u;  // (Action, team): stage clear (only playing or frozen)

// A special stage's time extension, in frames (GetSpParam +0x1C). The clock on screen is limit + extension - time.
constexpr game::Value<uint32_t> special_time_extension() { return {0x803EA4B0u}; }
// Its boost gauges, in stage40D: the pointer to their manager (.bss) and the most they hold (.rodata).
constexpr uint32_t kBoostManager = 0x5B68u, kMostBoost = 0x11FCu;
constexpr uint32_t kBoostManagerSize = 0x28u, kBoostTeams = 2u;
game::Value<float> boost_gauge(uint32_t manager, uint32_t team) { return {manager + team * 0x14u + 0x10u}; }

constexpr uint32_t kCharacterSize = 0x1000u, kTeamSize = 0x300u;  // enough of them for the fields used here
constexpr uint32_t kMaxRings = 999u, kMaxLevel = 3u, kMembers = 3u;
}  // namespace

namespace {
#ifdef SH_DEBUG_TOOLS
// Where a team starts a stage. In the game's data (main.dol), a stage's id is followed by one of these per team; where
// the table begins is not known, so it is searched between these two addresses.
struct StageStart {
    static constexpr uint32_t kSize = 0x1Cu;
    uint32_t address;

    game::Vec3 position() const { return {address}; }
    game::Value<uint32_t> angle() const { return {address + 0xCu}; }  // 0x10000 is a whole turn
    game::Value<uint32_t> mode() const { return {address + 0x14u}; }   // 2 jumps in from above (most stages), 0 stands
};
constexpr uint32_t kStartsFrom = 0x8024F000u, kStartsTo = 0x80251000u;
constexpr uint32_t kHalfTurn = 0x8000u, kMinusHalfTurn = 0xFFFF8000u;

// Everything the game changes while it runs: its data and its heap, without the main thread's stack.
constexpr uint32_t kGameState[][2] = {{0x80290000u, 0x80306000u}, {0x80460000u, 0x81400000u}};
#endif
struct FreecamPad {
    uint16_t buttons = 0;
    float sx = 0, sy = 0, cx = 0, cy = 0, tl = 0, tr = 0;
};
struct Freecam {
    bool on = false, ready = false;  // ready: pose taken from the game's camera
    float pos[3] = {}, yaw = 0, pitch = 0;
    float rightSign = 1, upSign = 1;  // the game's camera frame axes against ours
    uint32_t frame = 0;
    FreecamPad pad;
    uint16_t lastButtons = 0;
} s_fc;
constexpr game::Value<uint32_t> default_camera() { return {0x8042C32Cu}; }  // MObject::pDefaultCamera: out of stages
constexpr uint32_t kFrameUpdateObjects = 0x8019E880u;  // RwFrameUpdateObjects
constexpr uint16_t kAllHeld = 0xFFFFu;  // every button

float Axis(int v) {  // s8 stick -> -1..1 with a dead zone
    const float f = std::clamp(float(v) / 100.0f, -1.0f, 1.0f);
    return std::fabs(f) < 0.15f ? 0.0f : (f - std::copysign(0.15f, f)) / 0.85f;
}
// Who leads the team (the game's SearchTheNearestLeaderPlayer reads the same fields). Address 0 = no valid leader.
game::Character TeamLeader(game::Team team) {
    if (!IsGuestRam(team.address))
        return {0u};
    const int role = int(team.leader_role());
    if (role < 0 || role > 2)
        return {0u};
    const game::Character leader{team.member(uint32_t(role))};
    return {IsGuestRam(leader.address) && leader.team() == team.address ? leader.address : 0u};
}
// The character player 1 controls.
game::Character PlayerLeader() {
    const game::Character first = game::first_character();
    return IsGuestRam(first.address) ? TeamLeader({first.team()}) : game::Character{0u};
}

// View direction from yaw / pitch; side = upWorld x at (horizontal), up = at x side.
void FreecamAxes(float at[3], float side[3], float up[3]) {
    const float cp = std::cos(s_fc.pitch);
    at[0] = cp * std::sin(s_fc.yaw);
    at[1] = std::sin(s_fc.pitch);
    at[2] = cp * std::cos(s_fc.yaw);
    const float l = std::max(1e-6f, std::sqrt(at[0] * at[0] + at[2] * at[2]));
    side[0] = at[2] / l;
    side[1] = 0.0f;
    side[2] = -at[0] / l;
    up[0] = at[1] * side[2];
    up[1] = at[2] * side[0] - at[0] * side[2];
    up[2] = -at[1] * side[0];
}
void FreecamToggle(bool on) {
    s_fc.on = on;
    s_fc.ready = false;
    Log("cheat: freecam %s", on ? "on (pad 1 = camara, F4 sale; START pausa)" : "off");
}
// Once per displayed frame: inputs -> pose (time based, any frame rate).
void FreecamFrame() {
    using clock = std::chrono::steady_clock;
    static clock::time_point last = clock::now();
    const clock::time_point now = clock::now();
    const float dt = std::min(0.1f, std::chrono::duration<float>(now - last).count());
    last = now;
#ifdef SH_DEBUG_TOOLS  // test aids (debugHeroes)
    static int envWait = EnvInt("SH_DBG_FREECAM", 0);  // N: on N frames after the player exists
#endif
    static uint32_t last_character = 0;
    const game::Character character = game::first_character();
    const bool in_stage = character.address != 0u;
    if (character.address != last_character) {  // new stage: the pose starts again from the game's view
        last_character = character.address;
        s_fc.ready = false;
        if (!in_stage && s_fc.on)  // out of the stage (menus, results): give pad 1 back
            FreecamToggle(false);
    }
#ifdef SH_DEBUG_TOOLS  // test aids (debugHeroes)
    if (envWait > 0 && in_stage && --envWait == 0)
        FreecamToggle(true);
    // SH_DBG_START=stage,team,x,y,z[,angle[,mode]]: the game's table of stage starts gets that start for that
    // stage/team (tests: begin at a spot of the stage).
    static const char* s_start = std::getenv("SH_DBG_START");
    if (s_start != nullptr && !in_stage) {
        int st = -1, tm = 0, ang = -1, mode = -1;
        float v[3] = {};
        if (std::sscanf(s_start, "%d,%d,%f,%f,%f,%d,%d", &st, &tm, &v[0], &v[1], &v[2], &ang, &mode) >= 5 && tm >= 0 && tm < 4)
            for (uint32_t a = kStartsFrom; a < kStartsTo; a += 4u) {
                const uint32_t first_angle = StageStart{a + 4u}.angle();
                if (Read32(a) != (uint32_t)st ||
                    (first_angle != kHalfTurn && first_angle != kMinusHalfTurn && first_angle != 0u))
                    continue;
                const StageStart start{a + 4u + StageStart::kSize * (uint32_t)tm};
                for (int i = 0; i < 3; ++i)
                    start.position()[i] = v[i];
                if (ang >= 0)
                    start.angle() = (uint32_t)ang;
                if (mode >= 0)
                    start.mode() = (uint32_t)mode;
                static bool logged = false;
                if (!logged) {
                    logged = true;
                    Log("cheat: start: etapa %d equipo %d en %.0f %.0f %.0f (tabla %08X)", st, tm, v[0], v[1], v[2], a);
                }
                break;
            }
    }
    if (s_start != nullptr && IsGuestRam(character.address)) {
        static int t = 0;  // where the leader really is after the start
        if (++t == 1 || t == 60 || t == 180 || t == 360)
            Log("cheat: start: lider en %.0f %.0f %.0f (frame %d)", float(character.position().x()),
                float(character.position().y()), float(character.position().z()), t);
    }
    // SH_DBG_SCORE=<frames>[,types]: that many game frames into the stage, fill player 1's
    // score popups with those types; by default 1000 800 800 800 (HUD tests, #30).
    static const char* s_score = std::getenv("SH_DBG_SCORE");
    if (s_score != nullptr && IsGuestRam(character.address)) {
        static int f = 0;
        if (++f == std::atoi(s_score)) {
            const uint32_t team = game::team(0).address;
            const char* types = std::strchr(s_score, ',') ? std::strchr(s_score, ',') + 1 : "4333";
            if (IsGuestRam(team)) {
                const game::ScorePopups popups{team};
                for (uint32_t i = 0; i < popups.kMax; ++i) {
                    const uint8_t ty = types[i] >= '1' && types[i] <= '5' ? uint8_t(types[i] - '0') : 0u;
                    popups.type(i) = ty;
                    popups.frames_shown(i) = 0u;
                    popups.member(i) = uint8_t(i % kMembers);
                    if (ty == 0u)
                        break;
                }
                Log("cheat: score: carteles %s en %08X", types, team);
            }
        }
    }
    // SH_DBG_POSLOG=1: leader position every game frame with the wall clock, then its move, animation and upward
    // speed -> poslog.txt (speed tests: the same
    // run at 60 and at >60 fps must move the same per game frame and keep 60 game frames per second).
    static FILE* s_pos = EnvInt("SH_DBG_POSLOG", 0) != 0 ? std::fopen("poslog.txt", "w") : nullptr;
    if (s_pos != nullptr && IsGuestRam(character.address)) {
        static const clock::time_point t0 = now;
        static uint32_t n = 0;
        std::fprintf(s_pos, "%u %.2f %.2f %.2f %.2f %08X %02X %02X %.2f\n", n++, std::chrono::duration<double, std::milli>(now - t0).count(),
                     float(character.position().x()), float(character.position().y()), float(character.position().z()),
                     uint32_t(game::retrace_count()), unsigned(game::Move(character.move())), unsigned(character.animation()),
                     float(character.speed().y()));
        if ((n & 63u) == 0u)
            std::fflush(s_pos);
    }
#endif
    if (g_settings.cheat_f4 && KeyPressed(SDL_SCANCODE_F4))
        FreecamToggle(!s_fc.on);
    if (!s_fc.on || !s_fc.ready)
        return;
    const FreecamPad p = s_fc.pad;
    const uint16_t pressed = p.buttons & ~s_fc.lastButtons;
    s_fc.lastButtons = p.buttons;
    const float look = 2.2f * dt;  // rad/s at full C stick
    s_fc.yaw -= p.cx * look;
    s_fc.pitch = std::clamp(s_fc.pitch + p.cy * look, -1.55f, 1.55f);
    float speed = 450.0f * dt;  // units/s
    if (p.buttons & game::button::Z)
        speed *= 4.0f;
    if (p.buttons & game::button::A)
        speed *= 10.0f;  // turbo (South), stacks with Z
    if (p.buttons & game::button::X)
        speed *= 0.25f;
    float at[3], side[3], up[3];
    FreecamAxes(at, side, up);
    const float rise = std::max(p.tr, (p.buttons & game::button::R) ? 1.0f : 0.0f) -
                       std::max(p.tl, (p.buttons & game::button::L) ? 1.0f : 0.0f);
    for (int i = 0; i < 3; ++i)  // side points to the screen's left (right-handed world)
        s_fc.pos[i] += speed * (at[i] * p.sy - side[i] * p.sx);
    s_fc.pos[1] += speed * rise;
    if (pressed & game::button::Y) {
        const game::Character leader = PlayerLeader();
        if (IsGuestRam(leader.address)) {
            for (int i = 0; i < 3; ++i) {
                leader.position()[i] = s_fc.pos[i];
                leader.speed()[i] = 0.0f;  // arrives standing still
            }
            Log("cheat: freecam: lider a %.0f %.0f %.0f", s_fc.pos[0], s_fc.pos[1], s_fc.pos[2]);
        }
    }
}
}  // namespace

bool CheatFreecamPad(uint16_t buttons, int sx, int sy, int cx, int cy, int tl, int tr) {
    if (!s_fc.on)
        return false;
    auto trig = [](int v) { return v < 30 ? 0.0f : std::min(1.0f, float(v - 30) / 170.0f); };
    s_fc.pad = FreecamPad{buttons, Axis(sx), Axis(sy), Axis(cx), Axis(cy), trig(tl), trig(tr)};
    return true;
}

void CheatFreecamApply(PPCContext& ctx, uint32_t camera) {
    if (!s_fc.on || camera == 0u)
        return;
    const game::CameraTask task = game::camera_task();  // the stage's camera, else the default one
    if (camera != (task.address != 0u ? task.camera() : default_camera()))
        return;
    const game::rw::Frame frame{game::rw::Camera{camera}.frame()};
    if (!IsGuestRam(frame.address))
        return;
    if (!s_fc.ready || frame.address != s_fc.frame) {  // start from the game's view
        const game::rw::Matrix view = frame.world();
        const float r[3] = {view.right().x(), view.right().y(), view.right().z()};
        const float u[3] = {view.up().x(), view.up().y(), view.up().z()};
        const float a[3] = {view.at().x(), view.at().y(), view.at().z()};
        for (int i = 0; i < 3; ++i)
            s_fc.pos[i] = view.position()[i];
        if (s_fc.pos[0] == 0.0f && s_fc.pos[1] == 0.0f && s_fc.pos[2] == 0.0f)
            return;  // not placed yet (stage start): the game's view this frame, the pose later
        s_fc.pitch = std::asin(std::clamp(a[1], -1.0f, 1.0f));
        s_fc.yaw = std::atan2(a[0], a[2]);
        float at[3], side[3], up[3];
        FreecamAxes(at, side, up);
        s_fc.rightSign = r[0] * side[0] + r[2] * side[2] >= 0.0f ? 1.0f : -1.0f;
        s_fc.upSign = u[0] * up[0] + u[1] * up[1] + u[2] * up[2] >= 0.0f ? 1.0f : -1.0f;
        s_fc.frame = frame.address;
        s_fc.ready = true;
        s_fc.lastButtons = kAllHeld;  // a START still held does not leave at once
#ifdef SH_DEBUG_TOOLS  // test aids (debugHeroes)
        // SH_DBG_FREECAM_POSE=x,y,z,yaw,pitch (degrees; pitch < 0 looks down): a fixed view instead of the
        // game's (with SH_DBG_FREECAM; the same frame in A/B captures).
        static const char* s_pose = std::getenv("SH_DBG_FREECAM_POSE");
        float pose[5];
        if (s_pose != nullptr &&
            std::sscanf(s_pose, "%f,%f,%f,%f,%f", &pose[0], &pose[1], &pose[2], &pose[3], &pose[4]) == 5) {
            for (int i = 0; i < 3; ++i)
                s_fc.pos[i] = pose[i];
            s_fc.yaw = pose[3] * 0.0174532925f;
            s_fc.pitch = std::clamp(pose[4] * 0.0174532925f, -1.55f, 1.55f);
        }
#endif
        Log("cheat: freecam: camara %08X frame %08X raiz %08X pos %.0f %.0f %.0f giro %.0f inclinacion %.0f ejes %+.0f %+.0f",
            camera, frame.address, uint32_t(frame.root()), s_fc.pos[0], s_fc.pos[1], s_fc.pos[2], s_fc.yaw * 57.29578f,
            s_fc.pitch * 57.29578f, s_fc.rightSign, s_fc.upSign);
    }
    float at[3], side[3], up[3];
    FreecamAxes(at, side, up);
    const game::rw::Matrix pose = frame.local();  // the camera's frame has no parent
    for (int i = 0; i < 3; ++i) {
        pose.right()[i] = s_fc.rightSign * side[i];
        pose.up()[i] = s_fc.upSign * up[i];
        pose.at()[i] = at[i];
        pose.position()[i] = s_fc.pos[i];
    }
    pose.flags() = (pose.flags() & ~pose.kIsIdentity) | pose.kTypeOrthonormal;
    Call(ctx, kFrameUpdateObjects, frame.address);
}

namespace {
// The stage's clock in frames.
uint32_t StageTime() {
    const uint8_t* clock = PPC_HOST(g_base, game::kStageClock);  // minutes, seconds, frames
    return uint32_t(int8_t(clock[0]) * 3600 + int8_t(clock[1]) * 60 + int8_t(clock[2]));
}

// Special stages, only while their clock runs: not on the results tally.
void SpecialStageCheats() {
    const uint32_t entry = game::action().stage_entry();
    const int stage = IsGuestRam(entry) ? int32_t(game::stage_entry_id(entry)) : -1;
    const uint32_t now = StageTime();
    static uint32_t s_last = ~0u;
    const bool running = now != s_last;
    s_last = now;
    if (!running || !game::IsSpecialStage(stage))
        return;
    if (g_settings.cheat_sptime)  // an extension equal to the elapsed time keeps the clock at the limit
        special_time_extension() = now;
    const uint32_t variables = g_rel_sec[game::kSpecialStageModule][game::kZeroed];
    const uint32_t constants = g_rel_sec[game::kSpecialStageModule][game::kConstants];
    const uint32_t manager = variables != 0u && constants != 0u ? Read32(variables + kBoostManager) : 0u;
    // The boost needs the gauge at exactly its most. GetSpParam +0 is only the HUD's copy of it.
    if (g_settings.cheat_spboost && IsGuestRam(manager, kBoostManagerSize)) {
        const float most = game::Value<float>{constants + kMostBoost};
        for (uint32_t team = 0; team < kBoostTeams; ++team)
            boost_gauge(manager, team) = most;
    }
}

// Every member of the players' teams at the top level. Without a second player, the teams from 1 on are rivals.
void MaxLevels(game::ModeSwitch settings) {
    const uint32_t player_teams = settings.two_players() != 0 ? 2u : 1u;
    for (uint32_t i = 0; i < player_teams; ++i)
        if (const game::Team team = game::team(i); IsGuestRam(team.address, kTeamSize))
            std::memset(PPC_HOST(g_base, team.levels()), kMaxLevel, kMembers);
}

// A held (after the controls remap) while in the air: keeps rising.
void MoonJump(game::Character leader) {
    constexpr float kRise = 2.5f;
    const float vertical = leader.speed().y();
    const bool in_the_air = vertical != 0.0f;
    if ((game::pad_status(0).buttons() & game::button::A) != 0u && in_the_air && vertical < kRise)
        leader.speed().y() = kRise;
}

// A leader who flies never tires: the green gauge stays full.
void EndlessFlight(game::Character leader) {
    if (leader.type() != game::CharacterType::Fly)
        return;
    const game::Move move = leader.move();
    if ((move == game::Move::Flying || move == game::Move::TakingOff) && leader.tiredness() != 0.0f)
        leader.tiredness() = 0.0f;
}

// Rings, moon jump, endless flight: player 1's team, only while a stage the player plays runs (not a title demo).
void PlayerCheats() {
    // The Special Stage key stays after a hit and a lost life. Restart, leaving the stage and entering the Special
    // Stage still take it.
    g_ppc_patch_on[game::kPatchHitKeepsKey] = g_ppc_patch_on[game::kPatchDeathKeepsKey] = g_settings.cheat_keepkey;
    if (!IsGuestRam(game::first_character().address))
        return;
    const game::ModeSwitch settings = game::mode_switch();
    if (!IsGuestRam(settings.address) || settings.demo() != 0)
        return;
    if (g_settings.cheat_spboost || g_settings.cheat_sptime)
        SpecialStageCheats();
    if (g_settings.cheat_rings999)
        for (uint32_t i = 0; i < game::kMaxTeams; ++i)
            if (game::rings(i) != kMaxRings)
                game::rings(i) = kMaxRings;
    if (g_settings.cheat_maxlevel)
        MaxLevels(settings);
    const game::Character leader = PlayerLeader();
    if (!IsGuestRam(leader.address, kCharacterSize))
        return;
    if (g_settings.cheat_moonjump)
        MoonJump(leader);
    if (g_settings.cheat_flyinf)
        EndlessFlight(leader);
}

// Player 1's Team Blast gauge full, unless a Team Blast is on (the HUD then sets it ready).
void FillTeamBlast() {
    const game::Character first = game::first_character();
    const game::Team team{IsGuestRam(first.address) ? first.team() : 0u};
    const uint32_t player = IsGuestRam(team.address) ? uint32_t(team.player()) : 0u;
    if (player < game::kMaxTeams && game::team_blast_phase(player) == game::BlastPhase::None &&
        game::team_blast_gauge(player) != game::kFullGauge)
        game::team_blast_gauge(player) = game::kFullGauge;
}
}  // namespace

// Once per game frame (hle.cpp).
void CheatsFrame(PPCContext& ctx) {
    // F12: Team Blast ready.
    if (g_settings.cheat_f12 && KeyPressed(SDL_SCANCODE_F12))
        FillTeamBlast();
    // F10: hide / show the game's 2D (HUD, stage title card, pause box) and the FPS counter.
    const bool hidden = g_cheat_hide_ui;
    if (!g_settings.cheat_f10)
        g_cheat_hide_ui = false;
    else if (KeyPressed(SDL_SCANCODE_F10))
        g_cheat_hide_ui = !g_cheat_hide_ui;
    if (g_cheat_hide_ui != hidden)
        aurora_set_fps_overlay(g_settings.show_fps && !g_cheat_hide_ui);
    // F5: stage clear, as reaching the goal.
    if (g_settings.cheat_f5 && KeyPressed(SDL_SCANCODE_F5))
        Call(ctx, kSetGoalAction, game::action().address, 0);
    // F4: free camera.
    if (!g_settings.cheat_f4 && s_fc.on)
        FreecamToggle(false);
    FreecamFrame();
    PlayerCheats();
#ifdef SH_DEBUG_TOOLS  // test aids (debugHeroes)
    SelectOpensPcMenu();
    // SH_DBG_FREEZE=N: N frames after the player exists the stage stops and only its drawing goes on (the results'
    // last state; Frozen still moves the camera), so SH_SETAT can change a setting
    // over the very same frame (setting_previews.cpp's pictures). Drawing advances some state too (the sea's texture
    // offset, texture animations): from then on every frame starts from the same heap.
    if (static const int s_freeze = EnvInt("SH_DBG_FREEZE", 0); s_freeze > 0) {
        static int s_n = 0;
        // SH_DBG_FREEZE_AT=<frames of the stage's clock>: starts counting there (the same frame in every launch).
        static const uint32_t s_at = uint32_t(EnvInt("SH_DBG_FREEZE_AT", 0));
        const uint8_t* t = PPC_HOST(g_base, game::kStageClock);
        const bool due = s_n > 0 || uint32_t(t[0] * 3600 + t[1] * 60 + t[2]) >= s_at;
        s_n = game::first_character().address != 0u && due ? s_n + 1 : 0;
        if (s_n >= s_freeze)
            game::action().state() = game::ActionState::ResultsEnd;
        static std::vector<uint8_t> s_part[2];
        for (int i = 0; i < 2 && s_n >= s_freeze + 4; ++i) {
            if (s_n == s_freeze + 4)
                s_part[i].assign(PPC_HOST(g_base, kGameState[i][0]), PPC_HOST(g_base, kGameState[i][1]));
            else
                std::memcpy(PPC_HOST(g_base, kGameState[i][0]), s_part[i].data(), s_part[i].size());
        }
        if (s_n == s_freeze) {
            const game::Vec3 at = game::first_character().position();
            Log("cheat: congelado en el fotograma %d, lider en %.0f %.0f %.0f", s_n, float(at.x()), float(at.y()),
                float(at.z()));
        }
    }
    // SH_DBG_HOLD=<s>: the same for the menus. From then on (SH_BURST clock) every frame starts from the same heap and
    // game data, so the menu runs and draws the same frame over and over.
    static const char* const s_hold = std::getenv("SH_DBG_HOLD");
    if (s_hold != nullptr && aurora_burst_elapsed() >= std::atof(s_hold)) {
        static std::vector<uint8_t> s_mem[2];
        for (int i = 0; i < 2; ++i) {
            if (s_mem[i].empty())
                s_mem[i].assign(PPC_HOST(g_base, kGameState[i][0]), PPC_HOST(g_base, kGameState[i][1]));
            else
                std::memcpy(PPC_HOST(g_base, kGameState[i][0]), s_mem[i].data(), s_mem[i].size());
        }
    }
    // SH_DBG_RAMDUMP=f1,f2,...: guest RAM -> ram_<f>.bin at those game frames into the stage (RE by diff),
    // plus a line per 30 frames with the leader's type / position / speed.
    static const char* s_dump = std::getenv("SH_DBG_RAMDUMP");
    if (s_dump != nullptr) {
        static uint32_t f = 0;
        const game::Character leader = PlayerLeader();
        const uint32_t pl = leader.address;
        if (IsGuestRam(pl, kCharacterSize)) {
            ++f;
            if (f % 30u == 0u)
                Log("ramdump: f %u lider %08X tipo %u pos %.0f %.0f %.0f vel %.1f %.1f %.1f", f, pl,
                    uint32_t(game::CharacterType(leader.type())), float(leader.position().x()),
                    float(leader.position().y()), float(leader.position().z()), float(leader.speed().x()),
                    float(leader.speed().y()), float(leader.speed().z()));
            for (const char* p = s_dump; *p != '\0';) {
                if (uint32_t(std::atoi(p)) == f) {
                    char name[32];
                    std::snprintf(name, sizeof name, "ram_%u.bin", f);
                    if (FILE* o = std::fopen(name, "wb")) {
                        std::fwrite(PPC_HOST(g_base, kGuestRamStart), 1, kGuestRamSize, o);
                        std::fclose(o);
                        Log("ramdump: %s lider %08X", name, pl);
                    }
                }
                const char* c = std::strchr(p, ',');
                if (c == nullptr)
                    break;
                p = c + 1;
            }
        }
    }
#endif
}
}  // namespace sh
