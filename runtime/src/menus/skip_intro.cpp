// Boot straight to the main menu (option "Saltar logos y pantalla de inicio", category Otros, default
// off; tests: SH_SKIP_INTRO=1). Diagnostics: SH_TITLE_LOG=1 logs the state of these screens.
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <mutex>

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

// Every task of the menus starts with the address of its class name and has its vtable after a few more fields. In the
// module's data, the vtables come just after the names.
constexpr uint32_t kTaskVtable = 0x18u, kTaskHeaderSize = 0x1Cu;
constexpr uint32_t kNamesSize = 0x1000u, kNamesToVtables = 0x2000u;  // at most
constexpr uint32_t kNearNames = 0x20000u;                            // the module's own data, where no task is

struct Task {
    const char* name;
    uint32_t str = 0;  // address of the class name string in advertiseD's data
    uint32_t obj = 0;  // the live task (0 none)
};
Task g_tasks[] = {{"ADV_TITLE"}, {"ADV_FILESELECT"}, {"ADV_MAINMENU"}};
// g_tasks: guest thread (SkipIntroFrame) and render thread (TitleQuitPhase, on a Back press).
std::mutex g_tasksMutex;

// Both scans cover the guest RAM in use, not only the console's 24 MB: the RAM above it joins the
// game heap at boot (JoinExtraRam) and big allocations (modules, tasks) are cut from it.
struct FindStr {
    const char* s;
    size_t n;
    uint32_t found;
};
uint32_t FindString(const char* s) {
    FindStr q{s, std::strlen(s) + 1, 0};
    ForEachUsedRamRange(
        [](uint32_t ea, uint32_t bytes, void* user) {
            auto& q = *static_cast<FindStr*>(user);
            const uint8_t* m = g_base + ea;
            for (uint32_t off = 0; q.found == 0 && off + q.n < bytes; off += 4)
                if (m[off] == uint8_t(q.s[0]) && std::memcmp(m + off, q.s, q.n) == 0)
                    q.found = ea + off;
        },
        &q);
    return q.found;
}

// One pass over the RAM in use for all the missing tasks, the module's
// own data skipped; words compared as stored (big-endian).
void FindObjects() {
    static_assert(std::size(g_tasks) == 3);
    // Byte-swapped class name pointers of the missing tasks; unused slots repeat one of them.
    uint32_t want[3] = {};
    size_t n = 0;
    for (const Task& t : g_tasks)
        if (t.obj == 0 && t.str != 0)
            want[n++] = __builtin_bswap32(t.str);
    if (n == 0)
        return;
    for (size_t i = n; i < 3; ++i)
        want[i] = want[0];
    ForEachUsedRamRange(
        [](uint32_t base_ea, uint32_t bytes, void* user) {
            const uint32_t* want = static_cast<const uint32_t*>(user);
            const uint32_t* w = reinterpret_cast<const uint32_t*>(g_base + base_ea);
            const uint32_t words = bytes / 4;
            for (uint32_t k = 0; k < words; ++k) {
                const uint32_t x = w[k];
                if (x != want[0] && x != want[1] && x != want[2])
                    continue;
                const uint32_t ea = base_ea + k * 4;
                if (!IsGuestRam(ea, kTaskHeaderSize))
                    continue;
                for (Task& t : g_tasks) {
                    if (t.obj != 0 || t.str == 0 || x != __builtin_bswap32(t.str) ||
                        (ea > t.str - kNearNames && ea < t.str + kNearNames))
                        continue;
                    const uint32_t vt = Read32(ea + kTaskVtable);
                    if (vt > t.str && vt - t.str < kNamesToVtables)
                        t.obj = ea;
                }
            }
        },
        want);
}

// Keeps g_tasks up to date: a cheap check per frame, a scan every `period` frames while one is missing.
void Track(unsigned frame, unsigned period) {
    bool missing = false;
    for (Task& t : g_tasks) {
        if (t.str != 0 && std::memcmp(g_base + t.str, t.name, std::strlen(t.name) + 1) != 0)
            t.str = 0;  // advertiseD unlinked / moved
        if (t.obj != 0 && (t.str == 0 || Read32(t.obj) != t.str))
            t.obj = 0;
        missing |= t.obj == 0 && t.str != 0;
    }
    if ((!missing && g_tasks[0].str != 0) || frame % period != 0)
        return;
    if (g_tasks[0].str == 0) {  // the names sit together in advertiseD's data
        const uint32_t first = FindString(g_tasks[0].name);
        if (first == 0)
            return;
        for (Task& t : g_tasks) {
            for (uint32_t ea = first; ea < first + kNamesSize; ea += 4)
                if (std::memcmp(g_base + ea, t.name, std::strlen(t.name) + 1) == 0) {
                    t.str = ea;
                    break;
                }
        }
    }
    FindObjects();
}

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

void DriveTitle(const Task& t, PPCContext& ctx, uint8_t* base) {
    const game::TitleScreen title{t.obj};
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
void DriveFileSelect(const Task& t) {
    const FileSelectScreen screen{t.obj};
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
// anywhere else. The title task must be in one of its two modes with START not taken and no file
// select / main menu task alive (a freed title task keeps its last mode 2 / 3, or START taken).
int TitleQuitPhase() {
    const game::ModeSwitch settings = game::mode_switch();
    if (!sh::IsGuestRam(settings.address, 0x40u))
        return 0;
    if (StageLoaded())
        return settings.demo() != 0 ? 2 : 0;
    if (MovieLoaded())
        return 0;
    std::lock_guard lk{g_tasksMutex};
    Track(0, 1);  // a missing task: one MEM1 pass (~3 ms), only on the press
    const game::TitleScreen title{g_tasks[0].obj};
    if (title.address == 0 || g_tasks[1].obj != 0 || g_tasks[2].obj != 0)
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
    std::lock_guard lk{g_tasksMutex};
    if (StageLoaded() || MovieLoaded()) {  // past the title (a video: debug player, story)
        g_done = true;
        return;
    }
    Track(frame, drive || relogos ? 8u : 30u);
    const game::TitleScreen title{g_tasks[0].obj};
    if (relogos && title.address != 0 && title.mode() == title.kModeLogos && title.next_mode() == title.kModeLogos) {
        title.next_mode() = title.kModePressStart;
        StartTitleTheme(ctx, base);
        Log("skip_intro: logos skipped (back to the title)");
    }
    if (drive) {
        if (g_tasks[2].obj != 0) {
            g_done = true;  // main menu
            Log("skip_intro: main menu at %.2f s", double(TimebaseNow()) / double(kTimebaseHz));
        } else if (g_tasks[1].obj != 0) {
            DriveFileSelect(g_tasks[1]);
        } else if (g_tasks[0].obj != 0) {
            DriveTitle(g_tasks[0], ctx, base);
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
    for (const Task& t : g_tasks) {
        cur[n++] = t.obj;
        for (uint32_t o : offs)
            cur[n++] = t.obj ? Read32(t.obj + o) : 0;
    }
    if (std::memcmp(cur, last, sizeof cur) != 0) {
        char buf[512];
        int p = std::snprintf(buf, sizeof buf, "title: f%u %.2fs ms_mode %u", frame, double(TimebaseNow()) / 40500000.0, cur[0]);
        for (int i = 0; i < 3; ++i) {
            const uint32_t* c = cur + 1 + i * 8;
            if (c[0] == 0)
                continue;
            p += std::snprintf(buf + p, sizeof buf - p, " | %s %08X m%d s%d 80=%X 84=%X 88=%X A0=%d A8=%d",
                               g_tasks[i].name + 4, c[0], int(c[1]), int(c[2]), c[3], c[4], c[5], int(c[6]), int(c[7]));
        }
        if (const FileSelectScreen files{g_tasks[1].obj}; files.address != 0) {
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

