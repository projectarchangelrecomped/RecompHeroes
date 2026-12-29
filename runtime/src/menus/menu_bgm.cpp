// PC Options & Save Files menu music (SNG_SYS4.ADX) + SoundMode preservation ("Otros" > Mejoras,
// menu_keep_bgm, off = the GameCube game). From PR #19 (Ravelcut).
// Matches the PC release behaviour where Save File Select and Options play SNG_SYS4.ADX instead of
// muting BGM, while keeping ADV_BG hidden behind Save Files / Options so Main Menu backdrop planes
// do not bleed through, preserving BGM across SoundMode stereo/mono ADX reinitialization, and
// still letting Audio Room pause it cleanly.
#include <cstdint>
#include <cstring>
#include <string>

#include "ppc_recomp_shared.h"
#include "runtime.h"

PPC_EXTERN_FUNC(sub_800CA52C_orig);  // SoundMode ADX stereo/mono reinit (fn_800CA52C)
PPC_EXTERN_FUNC(sub_800CC9F4);       // sound manager PlayBGM (SNG_SYS4.ADX etc.)
PPC_EXTERN_FUNC(sub_90003800_orig);  // Save File Select init (fn_1_3714)
PPC_EXTERN_FUNC(sub_9001183C_orig);  // advertiseD BGM switcher (fn_1_11750)

namespace {
namespace game = sh::game;

constexpr uint32_t kSubmenuSong = 0x8250u;  // in it: the text "SNG_SYS4.ADX"
constexpr uint32_t kSongNameSize = 16u, kLongestSongName = 32u;

// TAdvBg: what is drawn behind the menus. Address 0: none.
struct Background {
    static constexpr uint32_t kHidden = 5u;
    uint32_t address;

    game::Value<uint32_t> mode() const { return {address + 0x50u}; }
};
Background MenuBackground() {
    constexpr uint32_t kInModule = 0x7D0u;
    const uint32_t variables = g_rel_sec[game::kMenuModule][game::kZeroed];
    return {variables != 0u ? sh::Read32(variables + kInModule) : 0u};
}

// fn_1_11750(what): the music and the background of each part of the menus.
constexpr uint32_t kSubmenuNoMusic = 5u, kMainMenuMusic = 1u;
// Who calls it (return addresses).
constexpr uint32_t kFromSaveFiles = 0x900038A4u, kFromSaveFilesExit = 0x90003AD8u;
constexpr uint32_t kFromMainMenuToOptions = 0x90004B2Cu, kFromOptions = 0x9000C998u, kFromAudioRoomExit = 0x9000C6A0u;

// Stack frame for a direct guest call; also restores LR (sh::menu::GuestFrame does not).
struct CallFrame {
    PPCContext& ctx;
    uint32_t sp, lr;
    explicit CallFrame(PPCContext& c) : ctx(c), sp(c.r[1]), lr(c.lr) {
        constexpr uint32_t kSize = 0x20u;
        ctx.r[1] = sp - kSize;
        sh::Write32(ctx.r[1], sp);
    }
    ~CallFrame() {
        ctx.r[1] = sp;
        ctx.lr = lr;
    }
};

// SNG_SYS4.ADX (the PC release's Options / Save Files theme), ADV_BG kept hidden.
void PlayMenuSubBgm(PPCContext& ctx, uint8_t* base) {
    if (game::menu_data() == 0u)
        return;
    const Background background = MenuBackground();
    // Already playing (a screen loaded again, e.g. Options after a language change): starting it
    // again runs a second stream over the same voice and the music plays double speed.
    const game::MusicManager music = game::music_manager();
    if (sh::IsGuestRam(music.address, 0x60u) && music.playing() != 0u &&
        std::strncmp(reinterpret_cast<const char*>(base + music.file_name()), "SNG_SYS4.ADX", kSongNameSize) == 0) {
        if (background.address != 0u)
            background.mode() = Background::kHidden;
        return;
    }
    const uint32_t r3_saved = ctx.r[3];
    {
        CallFrame f(ctx);
        ctx.r[3] = game::menu_data() + kSubmenuSong;
        sub_800CC9F4(ctx, base);
    }
    if (background.address != 0u)
        background.mode() = Background::kHidden;  // stays so behind Save Files / Options
    ctx.r[3] = r3_saved;
}

}  // namespace

// fn_800CA52C: SoundMode stereo/mono switch destroys and recreates all ADX channels. When
// menu_keep_bgm is active in menus (Save Files loading card settings on boot, or saving Options),
// preserve and restart the active BGM track instead of leaving the menu silent.
void wrap_fn_800CA52C(PPCContext& ctx, uint8_t* base) {
    std::string active_bgm;
    if (sh::g_settings.menu_keep_bgm && !sh::StageLoaded()) {
        const game::MusicManager music = game::music_manager();
        if (music.address != 0u && music.playing() != 0u) {
            const char* name = reinterpret_cast<const char*>(base + music.file_name());
            if (name[0] != '\0')
                active_bgm.assign(name, strnlen(name, kLongestSongName));
        }
    }
    sub_800CA52C_orig(ctx, base);
    if (!active_bgm.empty()) {
        const game::MusicManager music = game::music_manager();
        if (music.address != 0u)
            base[music.file_name()] = 0;  // clear cached track name so sub_800CC9F4 restarts ADXT cleanly
        const uint32_t sp = ctx.r[1];
        const uint32_t lr = ctx.lr;
        const uint32_t r3_saved = ctx.r[3];
        constexpr uint32_t kSongBelowSp = 0x40u, kFrameBelowSp = 0x60u;  // room for the name in the stack
        const uint32_t song = sp - kSongBelowSp;
        std::memcpy(base + song, active_bgm.c_str(), active_bgm.size() + 1u);
        ctx.r[1] = sp - kFrameBelowSp;
        sh::Write32(ctx.r[1], sp);
        ctx.r[3] = song;
        sub_800CC9F4(ctx, base);
        ctx.r[1] = sp;
        ctx.lr = lr;
        ctx.r[3] = r3_saved;
    }
}

// fn_1_3714 (Save File Select ctor): start SNG_SYS4.ADX when entered from either Title Screen
// (r5=0) or Main Menu (r5=1), since r5=0 skips fn_1_11750 on the Title Screen path.
void wrap_fn_1_3714(PPCContext& ctx, uint8_t* base) {
    sub_90003800_orig(ctx, base);
    if (sh::g_settings.menu_keep_bgm)
        PlayMenuSubBgm(ctx, base);
}

// fn_1_11750: advertiseD BGM switcher. Optionally play SNG_SYS4.ADX (PC Options & Save Files
// theme) inside Main Menu -> Options, ADV_OPTION init, Save Files, and Audio Room return, while
// keeping ADV_BG hidden so the Main Menu rainbow backdrop never leaks into Save Files. Save Files
// exit lets Main Menu transition cleanly to SNG_SYS1.ADX.
void wrap_fn_1_11750(PPCContext& ctx, uint8_t* base) {
    if (sh::g_settings.menu_keep_bgm) {
        const uint32_t what = ctx.r[3], caller = ctx.lr;
        const Background background = MenuBackground();
        const bool enter_opt_or_save =
            what == kSubmenuNoMusic &&
            (caller == kFromSaveFiles || caller == kFromMainMenuToOptions || caller == kFromOptions);
        const bool exit_audio_room = what == kMainMenuMusic && caller == kFromAudioRoomExit;
        if (enter_opt_or_save || exit_audio_room) {
            PlayMenuSubBgm(ctx, base);
            return;
        }
        if (what == kSubmenuNoMusic && caller == kFromSaveFilesExit) {
            if (background.address != 0u)
                background.mode() = Background::kHidden;
            return;
        }
    }
    sub_9001183C_orig(ctx, base);
}
