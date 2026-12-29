// Cutscene / video / credits skip ("Otros" > Comodidad, all off = the original game). From PR #17 (Ravelcut).
// - hold_b_skip_cutscene: holding Back (GameCube B or X: B / Circle / Square / X, keyboard Back) ~0.8 s
//   ends an in-stage event (all 42 story events, intros and boss endings; the CGI videos are movies).
//   While held, the PC menu's Back icon in a filling ring at the bottom right (aurora pc_menu.cpp).
// - skip_ending_credits: START skips the ending videos and the staff roll.
#include <algorithm>
#include <cstdint>

#include "ppc_recomp_shared.h"
#include "runtime.h"
#include <SDL3/SDL_keyboard.h>

extern "C" bool aurora_pcmenu_is_open();
extern "C" void aurora_skiphold_set(float progress, bool held);  // aurora pc_menu.cpp: Back icon + ring
extern "C" double aurora_burst_elapsed();  // tests: the SH_BURST clock
namespace sh {

namespace {

constexpr uint32_t kSkipButtons = game::button::Start | game::button::A | game::button::B;
constexpr uint32_t kGoBack = game::button::B | game::button::X;
constexpr int kHoldFrames = 50;  // ~0.8 s

// EventManager: the scenes the game plays inside a stage. An event is a list of up to 16 scenes.
struct EventManager {
    static constexpr uint32_t kSize = 0xFC0u, kMaxScenes = 16u;
    uint32_t address;

    game::Value<int32_t> event() const { return {address + 0x28u}; }  // which one, -1 none
    game::Value<uint32_t> next_scene() const { return {address + 0x2Cu}; }
    game::Value<uint32_t> frame() const { return {address + 0x30u}; }  // of the scene on screen
    game::Value<uint32_t> running() const { return {address + 0x34u}; }
    game::Value<uint32_t> scene_length() const { return {address + 0x40u}; }  // frames
    game::Value<uint32_t> scene(uint32_t i) const { return {address + 0xE70u + i * 0x14u}; }  // in order; 0 none
};
EventManager event_manager() { return {Read32(0x8042C6E4u)}; }

// Which video plays, and the game's table of them.
constexpr game::Value<uint32_t> movie_id() { return {0x803EC344u}; }
constexpr uint32_t kNumMovies = 29u;
constexpr uint32_t kMovieAfterCredits = 24u;  // the id left when the credits are skipped
constexpr game::Value<uint32_t> movie_file(uint32_t movie) { return {0x8028CC38u + movie * 0x18u + 0x14u}; }

// What plays the ending, in the videos' module: its videos, then the credits. Another object draws the credits.
constexpr uint32_t kEnding = 0x20u, kCredits = 0x68u;  // in the module's variables
struct Ending {
    static constexpr uint32_t kStatePlaying = 0u, kStateCreditsOver = 3u;
    uint32_t address;

    game::Value<uint32_t> player() const { return {address}; }  // of the video; 0 none
    game::Value<uint32_t> state() const { return {address + 4u}; }
    game::Value<uint32_t> in_credits() const { return {address + 0x14u}; }
    game::Value<uint32_t> goes_on() const { return {address + 0x24u}; }  // 0: this part ends now
};

uint32_t Port() {
    const uint32_t port = game::pad_port(0);
    return port < 4u ? port : 0u;
}

// Player 1's pressed buttons; none while the PC menu is open.
uint32_t PressedButtons() {
    return aurora_pcmenu_is_open() ? 0u : game::pad(Port()).pressed();
}

// Ends the event the game's own way: with the next scene past the last one and the frame at the end,
// the next Exec finds no scene and runs the normal end (release, SetModeSwitch(0x32, -1), players
// restored).
void SkipActiveEvent(EventManager events) {
    const uint32_t scene_len = events.scene_length();
    if (scene_len == 0u)
        return;
    uint32_t end = std::min<uint32_t>(events.next_scene(), EventManager::kMaxScenes - 1u);
    while (end < EventManager::kMaxScenes && events.scene(end) != 0u)
        ++end;
    if (end < EventManager::kMaxScenes) {
        events.next_scene() = end;
        events.frame() = scene_len;
    }
}

uint32_t MovieVariables() { return g_rel_sec[game::kMovieModule][game::kZeroed]; }

// Ending videos and staff roll.
void EndingFrame(PPCContext& ctx, uint8_t* base) {
    static bool was_movie = false, credits_pending = false;
    static unsigned cooldown = 0;
    if (!was_movie) {
        was_movie = true;
        credits_pending = false;
        cooldown = 15u;
    }
    if (cooldown > 0u)
        --cooldown;
    const uint32_t pressed = cooldown == 0u ? PressedButtons() : 0u;
    const Ending ending{MovieVariables() + kEnding};
    if (IsGuestRam(ending.address, 0x40u)) {
        const uint32_t player = ending.player(), state = ending.state(), in_credits = ending.in_credits();
        const uint32_t movie = movie_id();
        const game::ModeSwitch settings = game::mode_switch();
        const game::Mode mode = IsGuestRam(settings.address, 0x40u) ? game::Mode(settings.mode()) : game::Mode::Menu;
        const bool ending_fmv = state == Ending::kStatePlaying && in_credits == 0u && player != 0u &&
                                mode == game::Mode::Movie && movie < kNumMovies && movie_file(movie) != 0u;
        if (ending_fmv) {
            if ((pressed & game::button::Start) != 0u) {
                ending.goes_on() = 0u;
                cooldown = 20u;
                Log("cutscene_skip: ending video %u skipped", movie);
            }
        } else if (state == Ending::kStatePlaying && in_credits != 0u) {
            if ((pressed & kSkipButtons) != 0u) {
                movie_id() = kMovieAfterCredits;
                ending.goes_on() = 0u;
                credits_pending = true;
                cooldown = 15u;
                Log("cutscene_skip: staff roll skipped");
            }
        } else if (state == Ending::kStateCreditsOver) {
            if (credits_pending || (pressed & kSkipButtons) != 0u) {
                credits_pending = false;
                const uint32_t credits = MovieVariables() + kCredits;
                if (IsGuestRam(credits, 4u))
                    Write32(credits, 0u);
                PPCContext sub = ctx;
                sub_800CB95C(sub, base);  // StopBGM
                const game::MusicManager music = game::music_manager();
                if (IsGuestRam(music.address, 0x40u))
                    music.fade_in() = 0u;
                Log("cutscene_skip: credits 3 -> 4 (teardown and save)");
            }
        }
    }
}

}  // namespace

void CutsceneSkipFrame(PPCContext& ctx, uint8_t* base) {
    static bool in_event = false;
    static int hold = 0;
    static unsigned cooldown = 0;
    if (g_settings.skip_ending_credits && MovieLoaded() && MovieVariables() != 0u) {
        in_event = false, hold = 0;
        EndingFrame(ctx, base);
        return;
    }
    if (!g_settings.hold_b_skip_cutscene || !StageLoaded()) {
        in_event = false, hold = 0;
        aurora_skiphold_set(0.f, false);
        return;
    }
    const EventManager events = event_manager();
    const bool now = IsGuestRam(events.address, EventManager::kSize) && events.running() != 0u && events.event() >= 0;
    if (!now) {
        in_event = false, hold = 0;
        aurora_skiphold_set(0.f, false);
        return;
    }
    if (!in_event) {
        in_event = true, hold = 0, cooldown = 15u;
        uint32_t mask = 0;
        for (uint32_t i = 0; i < EventManager::kMaxScenes; ++i)
            mask |= events.scene(i) != 0u ? 1u << i : 0u;
        Log("cutscene_skip: event %d (scene %u, frame %u/%u, scenes %04X) at %.2f s", int32_t(events.event()),
            uint32_t(events.next_scene()), uint32_t(events.frame()), uint32_t(events.scene_length()), mask,
            aurora_burst_elapsed());
    }
    if (cooldown > 0u)
        --cooldown;
    // Back under either layout: GameCube B or GameCube X (West or East: B / Circle is Back in the menus
    // of an Xbox / PS pad), and Esc / Backspace, the keyboard's Back everywhere. Nothing is playable
    // during an event, so all count. The pad as the game sees it as well as the host's.
    const uint32_t port = Port();
    const uint32_t held_buttons = HostPadButtons(port) | game::pad(port).held();
    int num_keys = 0;
    const bool* keys = SDL_GetKeyboardState(&num_keys);
    const bool key_back = keys != nullptr && num_keys > SDL_SCANCODE_BACKSPACE &&
                          (keys[SDL_SCANCODE_ESCAPE] || keys[SDL_SCANCODE_BACKSPACE]);
    const bool down = (held_buttons & kGoBack) != 0u || key_back;
    const bool held = !aurora_pcmenu_is_open() && cooldown == 0u && down;
    hold = held ? hold + 1 : std::max(0, hold - 3);
    aurora_skiphold_set(std::min(1.f, float(hold) / kHoldFrames), held);
    if (hold >= kHoldFrames) {
        hold = 0;
        cooldown = 30u;
        SkipActiveEvent(events);
        Log("cutscene_skip: event %d skipped (hold Back) -> scene %u frame %u", int32_t(events.event()),
            uint32_t(events.next_scene()), uint32_t(events.frame()));
    }
}

}  // namespace sh
