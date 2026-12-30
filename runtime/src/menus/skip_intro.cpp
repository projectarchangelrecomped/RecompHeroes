// Boot straight to the main menu (option "Saltar logos y pantalla de inicio", category Otros, default
// off; tests: SH_SKIP_INTRO=1). Diagnostics: SH_TITLE_LOG=1 logs the state of these screens.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <utility>

#include "native_menu.h"
#include "ppc_recomp_shared.h"
#include "runtime.h"

extern "C" void aurora_quitdlg_set_query(int (*query)());       // pc_menu_quit.inc
extern "C" void aurora_quitdlg_set_east_query(int (*query)());  // pc_menu_quit.inc

namespace sh {
namespace {
// ADV_FILESELECT: the list of saved games.
struct FileSelectScreen : game::MenuScreen {
    static constexpr uint32_t kModeList = 7, kModeLoading = 9, kModeLoaded = 13;  // Loaded: "press A"
    static constexpr uint32_t kModeUsedFileBox = 16;   // Start / Delete / Cancel, on a file with data
    static constexpr uint32_t kModeEmptyFileBox = 17;  // Start / Cancel
    static constexpr uint32_t kNumFiles = 99;
    game::Value<uint32_t> card_manager() const { return {address + 0x84u}; }
    game::Value<uint32_t> file() const { return {address + 0xA0u}; }  // under the cursor
};
enum class FileStatus : uint32_t { Empty = 0, Save = 1, NotLookedAt = 2 };  // read like the game's fn_801248E8
game::Value<FileStatus> file_status(uint32_t card_manager, uint32_t file) { return {card_manager + 0xD8u + file * 4u}; }

constexpr char kTitleClass[] = "ADV_TITLE", kFileSelectClass[] = "ADV_FILESELECT", kMainMenuClass[] = "ADV_MAINMENU";

uint16_t g_buttons = 0;  // pressed on pad 1 this frame (SkipIntroButtons)
bool g_done = false;     // reached the main menu (or gave up): never again this run

// The option (skip_intro, "Saltar logos") only skips the boot logos and stops at PRESS START; the
// test variable SH_SKIP_INTRO also presses START and opens the first save (to the main menu).
bool g_full = false;
bool Wanted() {
    static const char* e = std::getenv("SH_SKIP_INTRO");
    if (e != nullptr && *e) {
        g_full = *e != '0';
        return g_full;
    }
    return g_settings.skip_intro;
}

// The module's own copy of the title theme's name.
constexpr uint32_t kTitleTheme = 0x250u;  // in its data

// The game starts the title theme as the logos' timeline ends: skipped logos need it started here.
void StartTitleTheme(PPCContext& ctx, uint8_t* base) {
    const uint32_t sng = game::menu_data() + kTitleTheme;
    if (!menu::IsRam(sng) || std::memcmp(base + sng, "SNG_TITLE2.ADX", 15) != 0)
        return;
    PPCContext sub = ctx;
    menu::GuestFrame f(sub);
    sub.r[3] = sng;
    sub_800CCC6C(sub, base);  // PlayBGM(adx)
}

void DriveTitle(const game::TitleScreen& title, PPCContext& ctx, uint8_t* base) {
    const uint32_t mode = title.mode(), next = title.next_mode();
    if (mode == title.kModeLogos && next == title.kModeLogos) {
        title.next_mode() = title.kModePressStart;  // logos over: what the game does when their timeline ends
        StartTitleTheme(ctx, base);
        Log("skip_intro: logos skipped");
        if (!g_full)
            g_done = true;  // "Saltar logos": the player takes it from PRESS START
    } else if (mode == title.kModePressStart && next == title.kModePressStart) {
        static unsigned n = 0;
        g_buttons = (n++ & 7u) < 4u ? game::button::Start : 0u;  // pressed and released
    }
}
// A presses (4 frames down) on a screen that has been still for 20 frames, again every 30 frames
// while it stays (screens ignore input while they fade in).
void PressA(uint32_t screen) {
    static uint32_t s_screen = ~0u;
    static unsigned s_still = 0;
    if (screen != s_screen) {
        s_screen = screen;
        s_still = 0;
    }
    ++s_still;
    if (s_still >= 20 && (s_still - 20) % 30 < 4)
        g_buttons = game::button::A;
}

// File select, with the cursor where the game put it. Only a file that holds a save
// is opened, with the box's first line (Start, the default); anything else is left to the player.
void DriveFileSelect(const FileSelectScreen& screen) {
    const uint32_t mode = screen.mode(), next = screen.next_mode();
    if (mode != next)
        return;
    switch (mode) {
        case FileSelectScreen::kModeList: {
            const uint32_t mgr = screen.card_manager();
            const uint32_t file = screen.file();
            if (!sh::IsGuestRam(mgr) || file >= FileSelectScreen::kNumFiles) {
                return;
            }
            const FileStatus status = file_status(mgr, file);
            // Not looked at yet: the list resolves it on the first input; A on it then opens the right box.
            if (status != FileStatus::Save && status != FileStatus::NotLookedAt) {
                static bool logged = false;
                if (!logged) {
                    logged = true;
                    Log("skip_intro: file %u has no save (status %u): left to the player", file + 1, uint32_t(status));
                }
                g_done = true;
                return;
            }
            PressA(mode);
            break;
        }
        case FileSelectScreen::kModeUsedFileBox:  // Start, the default line
        case FileSelectScreen::kModeLoaded:
            PressA(mode);
            break;
        case FileSelectScreen::kModeEmptyFileBox:  // a new game: left to the player
            Log("skip_intro: file %u is empty: left to the player", screen.file() + 1);
            g_done = true;
            break;
        default:
            break;
    }
}
}  // namespace

uint16_t SkipIntroButtons() { return g_buttons; }

// Back-to-quit dialog (aurora pc_menu_quit.inc asks on a Back press, render thread): 1 the title
// (boot logos, PRESS START), 2 an attract demo (a stage with ModeSwitch::demo), 0
// anywhere else. The title must be in one of its two modes with START not taken.
int TitleQuitPhase() {
    const game::ModeSwitch settings = game::mode_switch();
    if (!sh::IsGuestRam(settings.address, 0x40u))
        return 0;
    if (StageLoaded())
        return settings.demo() != 0 ? 2 : 0;
    if (MovieLoaded())
        return 0;
    const game::TitleScreen title{menu::ScreenOnShow(kTitleClass)};
    if (title.address == 0)
        return 0;
    const uint32_t mode = title.mode(), next = title.next_mode();
    return (mode == title.kModeLogos || mode == title.kModePressStart) && next == mode && title.start_pressed() == 0 ? 1
                                                                                                                     : 0;
}

void SkipIntroFrame(PPCContext& ctx, uint8_t* base) {
    static const bool log = std::getenv("SH_TITLE_LOG") != nullptr;
    static const bool registered = (aurora_quitdlg_set_query(&TitleQuitPhase),
                                    aurora_quitdlg_set_east_query([]() -> int {
                                        return MenuEastIsBack() ? 1 : 0;
                                    }),
                                    true);
    (void)registered;
    g_buttons = 0;
    static const bool wanted = Wanted();  // the boot logos: decided at boot
    const bool drive = !g_done && wanted;
    // "Saltar logos": going back from the main menu to the title skips the logos again, not only at boot,
    // with the option as it is now (changed in game, it counts from the next return to the title).
    const bool relogos = !drive && Wanted() && !g_full;
    if (!log && !drive && !relogos)
        return;
    static unsigned frame = 0;
    ++frame;
    if (StageLoaded() || MovieLoaded()) {  // past the title (a video: debug player, story)
        g_done = true;
        return;
    }
    const game::TitleScreen title{menu::ScreenOnShow(kTitleClass)};
    const FileSelectScreen files{menu::ScreenOnShow(kFileSelectClass)};
    const game::MainMenuScreen main_menu{menu::ScreenOnShow(kMainMenuClass)};
    if (relogos && title.address != 0 && title.mode() == title.kModeLogos && title.next_mode() == title.kModeLogos) {
        title.next_mode() = title.kModePressStart;
        StartTitleTheme(ctx, base);
        Log("skip_intro: logos skipped (back to the title)");
    }
    if (drive) {
        if (main_menu.address != 0) {
            g_done = true;  // main menu
            Log("skip_intro: main menu at %.2f s", double(TimebaseNow()) / double(kTimebaseHz));
        } else if (files.address != 0) {
            DriveFileSelect(files);
        } else if (title.address != 0) {
            DriveTitle(title, ctx, base);
        }
        if (frame > 60 * 60)
            g_done = true;  // safety: never drive past the first minute
    }
    if (!log)
        return;
    const game::ModeSwitch settings = game::mode_switch();
    const uint32_t mode = settings.address ? uint32_t(game::Mode(settings.mode())) : ~0u;
    static uint32_t last[32] = {};
    uint32_t cur[32] = {mode};
    // Mode, next mode and the fields each screen has after the common ones. 0x84 changes every frame on the title.
    const uint32_t offs[] = {0x28, 0x2C, 0x80, 0x84, 0x88, 0xA0, 0xA8};
    int n = 1;
    const std::pair<const char*, uint32_t> screens[] = {
        {kTitleClass, title.address}, {kFileSelectClass, files.address}, {kMainMenuClass, main_menu.address}};
    for (const auto& [name, screen] : screens) {
        cur[n++] = screen;
        for (uint32_t o : offs)
            cur[n++] = screen ? Read32(screen + o) : 0;
    }
    if (std::memcmp(cur, last, sizeof cur) != 0) {
        char buf[512];
        int p = std::snprintf(buf, sizeof buf, "title: f%u %.2fs ms_mode %u", frame, double(TimebaseNow()) / 40500000.0, cur[0]);
        for (int i = 0; i < 3; ++i) {
            const uint32_t* c = cur + 1 + i * 8;
            if (c[0] == 0)
                continue;
            p += std::snprintf(buf + p, sizeof buf - p, " | %s %08X m%d s%d 80=%X 84=%X 88=%X A0=%d A8=%d",
                               screens[i].first + 4, c[0], int(c[1]), int(c[2]), c[3], c[4], c[5], int(c[6]), int(c[7]));
        }
        if (files.address != 0) {
            const uint32_t mgr = files.card_manager();
            const auto status = [mgr](uint32_t file) { return uint32_t(FileStatus(file_status(mgr, file))); };
            if (sh::IsGuestRam(mgr))
                p += std::snprintf(buf + p, sizeof buf - p, " | files %u %u %u %u (%08X)", status(0), status(1), status(2),
                                   status(3), mgr);
        }
        Log("%s", buf);
        std::memcpy(last, cur, sizeof cur);
    }
}
}  // namespace sh

