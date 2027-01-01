// Hardware registers (0xCC000000+): CP, PE, VI/PI, MI, DSP/AI, DI, SI, EXI and the write-gather
// pipe that feeds the GX command stream to the native renderer.
#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <chrono>
#include "runtime.h"
#include <dolphin/pad.h>

extern "C" {
#include "gxruntime/di.h"
#include "gxruntime/interrupts.h"
#include "gxruntime/platform.h"
}

#include <cstring>
#include <ctime>
#include <algorithm>
#include <cstdio>
#include <mutex>
#include <optional>
#include <thread>
#include <utility>
#include <vector>

#include "card_file.h"
#include "platform.h"

namespace sh {
namespace {

DolInterrupts g_irq;
DolDi g_di;

// ---------------------------------------------------------------- CP / PE / MI
uint16_t g_cp[0x40];
uint16_t g_pe[0x80];
uint16_t g_mi[0x80];
uint16_t g_pe_token = 0;
bool g_cp_bp_hit = false;

// FIFO breakpoint: the GP drains the FIFO as fast as it is written, so an enabled breakpoint
// (which always points at data already written) is reached right away.
void UpdateCpBreakpoint() { g_cp_bp_hit = (g_cp[0x02 / 2] & 0x2) != 0; }

bool CpInterruptPending() { return g_cp_bp_hit && (g_cp[0x02 / 2] & 0x20); }

void UpdatePe() {
    const uint16_t ctrl = g_pe[0x0A / 2];
    dol_interrupts_set_source(&g_irq, DOL_PI_CAUSE_PE_TOKEN, (ctrl & 0x4) && (ctrl & 0x1));
    dol_interrupts_set_source(&g_irq, DOL_PI_CAUSE_PE_FINISH, (ctrl & 0x8) && (ctrl & 0x2));
}

// ---------------------------------------------------------------- PI FIFO + write-gather pipe
uint32_t g_pi_fifo_base = 0, g_pi_fifo_end = 0, g_pi_fifo_wptr = 0;
uint8_t g_gather[64];
uint32_t g_gather_len = 0;

uint32_t CpFifoBase() { return ((uint32_t)g_cp[0x22 / 2] << 16 | g_cp[0x20 / 2]) & 0x03FFFFE0u; }

bool FifoLinked() { return (g_pi_fifo_base & 0x03FFFFE0u) == CpFifoBase(); }

void GatherWrite(uint64_t value, uint32_t size) {
    if (FifoLinked())
        dol_platform_gx_write(value, (uint8_t)size);
    for (uint32_t i = 0; i < size; i++)
        g_gather[g_gather_len++] = (uint8_t)(value >> (8 * (size - 1 - i)));
    while (g_gather_len >= 32) {
        const uint32_t wptr = g_pi_fifo_wptr & 0x03FFFFE0u;
        if (uint8_t* p = GuestPtr(wptr, 32))
            std::memcpy(p, g_gather, 32);
        uint32_t next = wptr + 32;
        uint32_t wrap = g_pi_fifo_wptr & 0x04000000u;
        if (next >= (g_pi_fifo_end & 0x03FFFFE0u) && g_pi_fifo_end) {
            next = g_pi_fifo_base & 0x03FFFFE0u;
            wrap = 0x04000000u;
        }
        g_pi_fifo_wptr = next | wrap;
        std::memmove(g_gather, g_gather + 32, g_gather_len - 32);
        g_gather_len -= 32;
    }
}

// ---------------------------------------------------------------- VI timing
constexpr uint64_t kRetraceTicks = kTimebaseHz / 60;  // NTSC ~59.94, close enough for pacing
uint64_t g_next_retrace = 0;
uint64_t g_retrace_start = 0;

// ---------------------------------------------------------------- SI (controllers)
uint32_t g_si_out[4], g_si_in_h[4], g_si_in_l[4];
// Bits of g_si_comcsr, the controllers' port: a transfer ended / failed, a controller has new data, and which of
// those ask for an interrupt.
constexpr uint32_t kSiTransferDone = 0x80000000u, kSiTransferDoneAsks = 0x40000000u, kSiTransferFailed = 0x20000000u;
constexpr uint32_t kSiNewData = 0x10000000u, kSiNewDataAsks = 0x08000000u;
constexpr uint32_t kSiStartTransfer = 1u;
constexpr uint32_t kSiKeptOnWrite = 0xB0000000u, kSiWritable = 0x4F7F7F07u;
uint32_t g_si_poll = 0, g_si_comcsr = 0, g_si_status = 0, g_si_exilk = 0;
uint8_t g_si_io[128];

bool SiControllerPresent(uint32_t ch) { return ch == 0 || dol_platform_available(); }

// Ports with a controller (or keyboard bindings) behind them. PADRead's return value is the rumble
// mask (only port 0), not this: used as the connection mask it kept ports 2-4 empty, so a second
// pad never reached the game (2P mode).
uint32_t ConnectedMask(const DolPadState pads[4]) {
    uint32_t m = 1u;  // port 0 always: the game asks for a controller at boot
    for (uint32_t ch = 1; ch < 4; ch++)
        if (pads[ch].error == 0)
            m |= 1u << ch;
    return m;
}

// Test automation: SH_AUTOINPUT="13:S;15:S;19:A;24:A,R" presses pad-1 buttons at the given
// seconds after launch for ~150 ms (A B X Y S=start Z L R U D <=left >=right), no host input needed.
// SH_AUTOINPUT2: same for pad 2 (only while port 2 has a device: with SH_AUTOINPUT, the keyboard).
uint16_t AutoInputButtons(int port = 0) {
    struct Step {
        double t;
        uint16_t buttons;
    };
    static std::vector<Step> all_steps[2];
    static bool all_parsed[2] = {};
    static const auto t0 = std::chrono::steady_clock::now();
    std::vector<Step>& steps = all_steps[port & 1];
    if (!all_parsed[port & 1]) {
        all_parsed[port & 1] = true;
        if (const char* spec = std::getenv(port ? "SH_AUTOINPUT2" : "SH_AUTOINPUT")) {
            std::string all(spec);
            size_t pos = 0;
            while (pos < all.size()) {
                size_t end = all.find(';', pos);
                if (end == std::string::npos)
                    end = all.size();
                const std::string item = all.substr(pos, end - pos);
                pos = end + 1;
                const size_t colon = item.find(':');
                if (colon == std::string::npos)
                    continue;
                uint16_t b = 0;
                for (char c : item.substr(colon + 1)) {
                    switch (c) {
                    case 'A': b |= 0x100; break;
                    case 'B': b |= 0x200; break;
                    case 'X': b |= 0x400; break;
                    case 'Y': b |= 0x800; break;
                    case 'S': b |= 0x1000; break;
                    case 'Z': b |= 0x10; break;
                    case 'R': b |= 0x20; break;
                    case 'L': b |= 0x40; break;
                    case 'U': b |= 0x08; break;
                    case 'D': b |= 0x04; break;
                    case '<': b |= 0x01; break;
                    case '>': b |= 0x02; break;
                    default: break;
                    }
                }
                steps.push_back({std::atof(item.c_str()), b});
            }
        }
    }
    if (steps.empty())
        return 0;
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    // SH_AUTOINPUT_MS: press length (default 150 ms; shorter for fast repeated presses).
    static const double press = std::getenv("SH_AUTOINPUT_MS") ? std::atof(std::getenv("SH_AUTOINPUT_MS")) / 1000.0 : 0.15;
    uint16_t b = 0;
    for (const Step& s : steps)
        if (now >= s.t && now < s.t + press)
            b |= s.buttons;
    return b;
}

// Test automation: SH_AUTOSTICK="20:60:0:100;..." holds pad-1's main stick at (x, y) from second 20
// to 60 after launch (x/y -127..127, up = +y). Used by the pipeline seed sweep to walk stages.
// Optional 5th/6th fields hold the C stick (camera): "20:60:0:0:100:0".
// SH_AUTOSTICK2: same for pad 2 (only while port 2 has a controller).
static bool AutoStick(int& x, int& y, int& cx, int& cy, int port = 0) {
    struct Hold {
        double from, to;
        int x, y, cx, cy;
    };
    static std::vector<Hold> all_holds[2];
    static bool all_parsed[2] = {};
    static const auto t0 = std::chrono::steady_clock::now();
    std::vector<Hold>& holds = all_holds[port & 1];
    if (!all_parsed[port & 1]) {
        all_parsed[port & 1] = true;
        if (const char* spec = std::getenv(port ? "SH_AUTOSTICK2" : "SH_AUTOSTICK")) {
            const char* p = spec;
            while (*p) {
                Hold h{};
                if (std::sscanf(p, "%lf:%lf:%d:%d:%d:%d", &h.from, &h.to, &h.x, &h.y, &h.cx, &h.cy) >= 4)
                    holds.push_back(h);
                const char* semi = std::strchr(p, ';');
                if (!semi)
                    break;
                p = semi + 1;
            }
        }
    }
    if (holds.empty())
        return false;
    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
    for (const Hold& h : holds) {
        if (now >= h.from && now < h.to) {
            x = std::clamp(h.x, -127, 127);
            y = std::clamp(h.y, -127, 127);
            cx = std::clamp(h.cx, -127, 127);
            cy = std::clamp(h.cy, -127, 127);
            return true;
        }
    }
    return false;
}

// Ports with a controller, from the last latch (SiTransfer answers type queries from it: no extra
// host pad read per SI command).
static uint32_t g_connected_mask = 1u;
// SI latch: a second PADRead in the same retrace gets the same data (2P held buttons, no repeats).
// Notas: docs/notas_codigo.md#devices-si-latch
static std::atomic<uint16_t> g_host_pad_buttons[4]{};  // pads' own buttons this retrace (HostPadButtons)
static uint32_t g_si_latched = 0;

// The controllers in each of the last refreshes. With slow frames the game runs the ticks of several refreshes one after
// another, and each one reads them as they were in its own: a press lasts what it lasted.
struct PadsLatch {
    uint32_t h[4], l[4];
};
static PadsLatch g_si_past[256];
static uint32_t g_si_latches = 0;  // the newest is number g_si_latches
static uint32_t g_si_read[4] = {};  // the last one that the game has read
static uint32_t g_pads_behind = 0;  // refreshes from the one of the tick that runs to the newest
static PadsLatch& SiPast(uint32_t number) { return g_si_past[number % std::size(g_si_past)]; }

// The game reads a controller. A press in the refreshes that no tick has read counts too, but not one during a load.
static void SiTakeLatch(uint32_t ch) {
    constexpr uint32_t kButtons = 0x1F7F0000u;
    const uint32_t number = g_si_latches - g_pads_behind;
    if (static_cast<int32_t>(number - g_si_read[ch]) <= 0)
        return;
    const uint32_t unread = std::min(number - g_si_read[ch], RefreshesExpected());
    g_si_in_h[ch] = SiPast(number).h[ch];
    g_si_in_l[ch] = SiPast(number).l[ch];
    for (uint32_t i = 1; i < unread; ++i)
        g_si_in_h[ch] |= SiPast(number - i).h[ch] & kButtons;
    g_si_read[ch] = number;
}
// SH_PAD_TRACE=1: logs the game's PADStatus (button/err of ports 1-2; port 1's sticks
// after the game's PADClamp) when it changes, and how many times the game read each port's SI buffer
// since the last retrace.
static uint32_t g_si_reads[4] = {};
static void PadTrace() {
    static const bool on = std::getenv("SH_PAD_TRACE") != nullptr;
    if (!on || g_base == nullptr)
        return;
    static uint32_t last[2] = {0xFFFFFFFFu, 0xFFFFFFFFu}, last_reads = 0xFFFFFFFFu, last_sticks = 0xFFFFFFFFu;
    const uint8_t* st = g_base + game::pad_status(0).address;
    const uint32_t sticks = (uint32_t)st[2] << 24 | (uint32_t)st[3] << 16 | (uint32_t)st[4] << 8 | st[5];
    uint32_t cur[2];
    for (int ch = 0; ch < 2; ch++)
        cur[ch] = (uint32_t)st[ch * 12] << 24 | (uint32_t)st[ch * 12 + 1] << 16 | st[ch * 12 + 10];
    const uint32_t reads = g_si_reads[0] | g_si_reads[1] << 8 | g_connected_mask << 16;
    if (cur[0] != last[0] || cur[1] != last[1] || reads != last_reads || sticks != last_sticks)
        Log("padtrace: p1 btn %04X err %d stick %d %d c %d %d | p2 btn %04X err %d | si reads %u/%u conn %X",
            cur[0] >> 16, (int)(int8_t)cur[0], (int)(int8_t)st[2], (int)(int8_t)st[3], (int)(int8_t)st[4],
            (int)(int8_t)st[5], cur[1] >> 16, (int)(int8_t)cur[1], g_si_reads[0], g_si_reads[1], g_connected_mask);
    last[0] = cur[0]; last[1] = cur[1]; last_reads = reads; last_sticks = sticks;
    g_si_reads[0] = g_si_reads[1] = g_si_reads[2] = g_si_reads[3] = 0;
}

void SiLatchPads() {
    PadTrace();
    DolPadState pads[4] = {};
    uint32_t connected = 1u;
    // The menus (outside the stages, and the pause menu with pause_modern) read one fixed set of buttons
    // and keys, whatever the remap in Controles (aurora pad.cpp menu_buttons / menu_keyboard). Outside the
    // stages Enter is START too (title, videos, credits take only START); in the pause it only chooses.
    // The pause menu without pause_modern keeps the player's buttons (START chooses, as on the GameCube).
    const bool front = !StageLoaded();
    const bool pause = PauseMenuControls();  // spent in the front end too: none left for the next stage
    const bool menu = front || (pause && g_settings.pause_modern);
    if (dol_platform_available()) {
        ApplyPlayerDevices();
        StickOptionsBefore();  // Controles: stick dead zones (aurora applies them)
        PcControlsBefore();    // Controles: the mouse
        PADSetMenuButtonStyle(g_settings.button_style);  // Back on West with the GameCube layout
        PADSetMenuScheme(menu ? 0xFu | (front ? PAD_MENU_ENTER_START : 0u) : pause ? PAD_MENU_ADD_KEYS : 0u);
        PADSetEscPauses(!menu && !pause && StagePlaying());
        dol_platform_pad_read(pads);
        connected = ConnectedMask(pads);
        for (uint32_t ch = 0; ch < 4; ch++)
            g_host_pad_buttons[ch].store(pads[ch].button, std::memory_order_relaxed);
    } else {
        for (uint32_t ch = 0; ch < 4; ch++)
            g_host_pad_buttons[ch].store(0u, std::memory_order_relaxed);
    }
    g_connected_mask = connected;
    g_si_latched = 0;
    PadsLatch& latch = SiPast(g_si_latches + 1) = SiPast(g_si_latches);
    ++g_si_latches;
    pads[0].button |= AutoInputButtons() | SkipIntroButtons() | RaPadButtons();
    if (connected & 2u) {
        pads[1].button |= AutoInputButtons(1);
        if (int sx = 0, sy = 0, cx = 0, cy = 0; AutoStick(sx, sy, cx, cy, 1)) {
            StickScripted(sx, sy, false);  // a scripted analog stick gets the Controles dead zone
            pads[1].stick_x = static_cast<decltype(pads[1].stick_x)>(sx);
            pads[1].stick_y = static_cast<decltype(pads[1].stick_y)>(sy);
        }
    }
    if (int sx = 0, sy = 0, cx = 0, cy = 0; AutoStick(sx, sy, cx, cy)) {
        StickScripted(sx, sy, false);
        pads[0].stick_x = static_cast<decltype(pads[0].stick_x)>(sx);
        pads[0].stick_y = static_cast<decltype(pads[0].stick_y)>(sy);
        if (cx != 0 || cy != 0) {
            StickScripted(cx, cy, true);
            pads[0].substick_x = static_cast<decltype(pads[0].substick_x)>(cx);
            pads[0].substick_y = static_cast<decltype(pads[0].substick_y)>(cy);
        }
    }
    // Controles: camera inversion, every port's C stick (after the tests' SH_AUTOSTICK).
    for (DolPadState& p : pads) {
        int cx = p.substick_x, cy = p.substick_y;
        CameraInvert(cx, cy);
        p.substick_x = static_cast<decltype(p.substick_x)>(cx);
        p.substick_y = static_cast<decltype(p.substick_y)>(cy);
    }
    if (CheatFreecamPad(pads[0].button, pads[0].stick_x, pads[0].stick_y, pads[0].substick_x, pads[0].substick_y,
                        pads[0].trigger_left, pads[0].trigger_right))
    {
        const auto start = static_cast<decltype(pads[0].button)>(pads[0].button & 0x1000u);
        pads[0] = DolPadState{};  // F4 free camera: the player stands still; START still pauses
        pads[0].button = start;
    }
    for (uint32_t ch = 0; ch < 4; ch++) {
        if (!(g_si_poll & (0x80u >> ch)))
            continue;
        const bool present = ch == 0 || (connected & (1u << ch));
        if (!present) {
            g_si_status |= 0x08u << (24 - 8 * ch);  // NOREP
            continue;
        }
        const DolPadState& p = pads[ch];
        const uint32_t buttons = p.button & 0x1F7Fu;
        if (ch == 0)  // prompts: the menus' buttons outside the stages (the HUD keeps the game's in the pause)
            ButtonIconsDevice(Player1Keyboard(), front);
        latch.h[ch] = (buttons << 16) | 0x00800000u | ((uint32_t)(uint8_t)(p.stick_x + 128) << 8) |
                      (uint8_t)(p.stick_y + 128);
        latch.l[ch] = ((uint32_t)(uint8_t)(p.substick_x + 128) << 24) |
                      ((uint32_t)(uint8_t)(p.substick_y + 128) << 16) |
                      ((uint32_t)p.trigger_left << 8) | p.trigger_right;
        g_si_status |= 0x20u << (24 - 8 * ch);  // RDST
        g_si_latched |= 1u << ch;
    }
}

bool SiRdst() { return (g_si_status & 0x20202020u) != 0; }

void UpdateSi() {
    if (SiRdst())
        g_si_comcsr |= kSiNewData;
    else
        g_si_comcsr &= ~kSiNewData;
    const bool pending = ((g_si_comcsr & kSiTransferDone) && (g_si_comcsr & kSiTransferDoneAsks)) ||
                         ((g_si_comcsr & kSiNewData) && (g_si_comcsr & kSiNewDataAsks));
    dol_interrupts_set_source(&g_irq, DOL_PI_CAUSE_SI, pending);
}

void SiTransfer() {
    const uint32_t ch = (g_si_comcsr >> 1) & 3;
    uint32_t out_len = (g_si_comcsr >> 16) & 0x7F;
    uint32_t in_len = (g_si_comcsr >> 8) & 0x7F;
    if (!out_len) out_len = 128;
    if (!in_len) in_len = 128;
    const uint8_t cmd = g_si_io[0];
    uint8_t resp[16] = {};
    uint32_t resp_len = 0;
    bool present = SiControllerPresent(ch);
    if (ch != 0)
        present = dol_platform_available() && (g_connected_mask & (1u << ch)) != 0;
    if (present) {
        switch (cmd) {
        case 0x00:
        case 0xFF:
            resp[0] = 0x09; resp[1] = 0x00; resp[2] = 0x00;  // standard controller
            resp_len = 3;
            break;
        case 0x41:
        case 0x42:
            resp[0] = 0x00; resp[1] = 0x80;
            resp[2] = resp[3] = resp[4] = resp[5] = 0x80;
            resp[6] = resp[7] = 0x1F;
            resp_len = 10;
            break;
        default:
            resp_len = 0;
            break;
        }
    }
    g_si_status &= ~(0x0Fu << (24 - 8 * ch));
    if (!present || resp_len == 0) {
        g_si_comcsr |= kSiTransferFailed;
        g_si_status |= 0x08u << (24 - 8 * ch);
    } else {
        g_si_comcsr &= ~kSiTransferFailed;
        std::memcpy(g_si_io, resp, resp_len < in_len ? resp_len : in_len);
    }
    g_si_comcsr &= ~kSiStartTransfer;
    g_si_comcsr |= kSiTransferDone;
    UpdateSi();
}

uint32_t SiRead(uint32_t off) {
    if (off < 0x30) {
        const uint32_t ch = off / 0xC, r = off % 0xC;
        if (r == 0) return g_si_out[ch];
        if (r == 4) {
            g_si_reads[ch]++;
            SiTakeLatch(ch);
            g_si_status &= ~(0x20u << (24 - 8 * ch));
            UpdateSi();
            return g_si_in_h[ch];
        }
        return g_si_in_l[ch];
    }
    switch (off) {
    case 0x30: return g_si_poll;
    case 0x34: return g_si_comcsr;
    case 0x38:
        // Re-arm consumed latches (see g_si_latched). Not with RDST interrupts on: those would refire.
        if (!(g_si_comcsr & kSiNewDataAsks))
            for (uint32_t ch = 0; ch < 4; ch++)
                if ((g_si_latched & (1u << ch)) && (g_si_poll & (0x80u >> ch)))
                    g_si_status |= 0x20u << (24 - 8 * ch);
        return g_si_status;
    case 0x3C: return g_si_exilk;
    }
    if (off >= 0x80 && off < 0x100) {
        const uint8_t* p = g_si_io + (off - 0x80);
        return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
    }
    return 0;
}

// Rumble: PADControlMotor puts the motor in the low 2 bits of the channel's output command
// (0x40 cc mm: 0 stop, 1 rumble, 2 hard stop); pass each change to the host controller.
extern "C" void aurora_pad_set_rumble_scale(float scale);
void SiMotor(uint32_t ch, uint32_t v) {
    static uint32_t last[4] = {~0u, ~0u, ~0u, ~0u};
    if ((v >> 16) != 0x40u)
        return;
    const uint32_t motor = v & 3u;
    if (motor == last[ch])
        return;
    last[ch] = motor;
    static const bool log = std::getenv("SH_RUMBLE_LOG") != nullptr;
    if (log)
        Log("rumble: port %u motor %u (%d %%)", ch + 1, motor, g_settings.rumble_strength);
    aurora_pad_set_rumble_scale(float(g_settings.rumble_strength) / 100.0f);
    dol_platform_pad_control_motor(ch, motor);
}

void SiWrite(uint32_t off, uint32_t v) {
    if (off < 0x30) {
        const uint32_t ch = off / 0xC, r = off % 0xC;
        if (r == 0) {
            g_si_out[ch] = v;
            SiMotor(ch, v);
        }
        return;
    }
    switch (off) {
    case 0x30: g_si_poll = v; return;
    case 0x34:
        if (v & kSiTransferDone) g_si_comcsr &= ~kSiTransferDone;  // written as 1: cleared
        g_si_comcsr = (g_si_comcsr & kSiKeptOnWrite) | (v & kSiWritable);
        if (v & kSiStartTransfer) SiTransfer();
        UpdateSi();
        return;
    case 0x38:
        if (constexpr uint32_t kCopyOutput = 0x80000000u; v & kCopyOutput) {  // WR: copy out buffers (already latched)
        }
        // error bits are write-one-to-clear
        g_si_status &= ~(v & 0x0F0F0F0Fu);
        return;
    case 0x3C: g_si_exilk = v; return;
    }
    if (off >= 0x80 && off < 0x100) {
        uint8_t* p = g_si_io + (off - 0x80);
        p[0] = (uint8_t)(v >> 24); p[1] = (uint8_t)(v >> 16); p[2] = (uint8_t)(v >> 8); p[3] = (uint8_t)v;
    }
}

// ---------------------------------------------------------------- EXI (IPL: RTC/SRAM/ROM)
struct ExiChannel {
    uint32_t csr = 0, mar = 0, len = 0, cr = 0, data = 0;
    uint32_t selected_cs = 0;
    uint32_t bytes = 0;  // bytes transferred since chip select
    uint32_t command = 0;
};
ExiChannel g_exi[3];
uint8_t g_sram[64];

void InitSram() {
    std::memset(g_sram, 0, sizeof(g_sram));
    // 0x00 checksum, 0x02 inverse checksum, 0x04 ead0, 0x08 ead1, 0x0C counter bias,
    // 0x10 display offset, 0x11 ntd (video), 0x12 language, 0x13 flags.
    g_sram[0x11] = 0x00;
    g_sram[0x12] = (uint8_t)std::clamp(g_settings.language, 0, 4);  // IPL language (game text)
    g_sram[0x13] = 0x2C;  // sound mode stereo, boot flags as the IPL leaves them
    // OSSramEx at 0x14: flashID[2][12] stay zero; flashIDCheckSum[chan] = ~sum(flashID[chan]).
    g_sram[0x14 + 0x26] = 0xFF;
    g_sram[0x14 + 0x27] = 0xFF;
    uint16_t chk = 0, inv = 0;
    for (int i = 0x0C; i < 0x14; i += 2) {
        const uint16_t w = (uint16_t)(g_sram[i] << 8 | g_sram[i + 1]);
        chk += w;
        inv += (uint16_t)~w;
    }
    g_sram[0] = chk >> 8; g_sram[1] = (uint8_t)chk;
    g_sram[2] = inv >> 8; g_sram[3] = (uint8_t)inv;
}

uint32_t RtcSeconds() {
    // Seconds since 2000-01-01 00:00 local time.
    std::time_t now = std::time(nullptr);
    std::tm lt;
#ifdef _WIN32
    localtime_s(&lt, &now);
#else
    localtime_r(&now, &lt);
#endif
    std::tm base{};
    base.tm_year = 100; base.tm_mon = 0; base.tm_mday = 1;
#ifndef _WIN32
#define _mkgmtime timegm
#endif
    const std::time_t t2000 = _mkgmtime(&base);
    const std::time_t local_as_utc = _mkgmtime(&lt);
    return (uint32_t)(local_as_utc - t2000);
}

// IPL device byte stream: first 4 bytes are the command, the rest is data.
uint8_t IplReadByte(ExiChannel& c, uint32_t index) {
    const uint32_t addr = (c.command & 0x7FFFFF00u) >> 6;
    if (addr & 0x00800000u) {
        const uint32_t reg = addr & 0x7FFFFFu;
        if (reg == 0x0000) {  // RTC
            const uint32_t s = RtcSeconds();
            return (uint8_t)(s >> (8 * (3 - (index & 3))));
        }
        if (reg >= 0x0004 && reg < 0x0004 + 0x40 / 4 * 0 + 0x40) {
            const uint32_t off = (reg - 4) * 4 + index;  // SRAM
            return off < 64 ? g_sram[off] : 0;
        }
        return 0;
    }
    return 0;  // mask ROM (fonts): not available, reads as zero
}

void IplWriteByte(ExiChannel& c, uint32_t index, uint8_t v) {
    const uint32_t addr = (c.command & 0x7FFFFF00u) >> 6;
    if ((addr & 0x00800000u) && (addr & 0x7FFFFFu) >= 4 && (addr & 0x7FFFFFu) < 0x400) {
        const uint32_t off = ((addr & 0x7FFFFFu) - 4) * 4 + index;
        if (off < 64)
            g_sram[off] = v;
    }
}

// ---- Memory card in slot A (channel 0, CS0): 4 Mbit (59 blocks) raw flash image. Its file is in files/card_file.h.
constexpr uint32_t kCardSize = card_file::kCardSize;
constexpr uint32_t kCardId = 0x00000004u;  // size in Mbit; latency/sector-size codes 0
std::vector<uint8_t> g_card;
bool g_card_read = false;  // what the player's file has is in g_card
uint8_t g_card_cmd[8];
uint32_t g_card_ptr = 0;  // flash offset for the current read/program
bool g_card_irq_enable = false;
uint8_t g_card_status = 0x41;  // unlocked | ready
constexpr uint8_t kCardErrorBits = 0x18;  // of the status: erase and program failed

std::atomic<uint64_t> g_card_version{0};  // one more with every change of the card
uint64_t g_card_last_command = 0;  // timebase of the last erase or program

// The game saves in many small steps: it erases a sector, writes its pages, and so on. This is one save, from its first
// erase until the card is at rest.
std::atomic<bool> g_card_saving{false};
bool g_card_refuses = false;  // the disk does not take this save: the card answers with errors and stays as it was

// The first erase of a save waits for the disk, as it did for the chip in a real card: the game goes on meanwhile.
struct PendingErase {
    uint32_t start, size;
    card_file::Request question;
    uint64_t deadline;
};
std::optional<PendingErase> g_card_erase;

// The last card given to the writer.
uint64_t g_card_asked_version = 0;
card_file::Request g_card_asked = 0;
uint64_t g_card_next_try = 0;  // timebase before which none is given on its own

bool CardIsOnDisk() { return g_card_version == card_file::SavedVersion() || card_file::Path().empty(); }

card_file::Request AskToSaveCard() {
    g_card_asked_version = g_card_version;
    return g_card_asked = card_file::Save(g_card, g_card_version);
}

void CardReadFile() {
    // Another program may hold the file for a moment (a backup, an antivirus): asked again for 2 s.
    for (int tries = 0; tries < 20; ++tries) {
        const card_file::Found found = card_file::Read(&g_card);
        g_card_read = found == card_file::Found::Card;
        if (found == card_file::Found::Nothing)
            Log("memory card A: new card %s", plat::Utf8(card_file::Path()).c_str());
        if (g_card_read || found == card_file::Found::Nothing)
            return;
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
    }
    Log("memory card A: no se puede leer %s: se empieza con una vacia y esa se conserva",
        plat::Utf8(card_file::Path()).c_str());
}

// The game starts to read the card from its first block (at the start, on "Retry"): the player's file, if it could not be read before and now it can.
// Only while the game has written nothing, so no save is under way.
void CardLookAgain() {
    static uint64_t s_next = 0;
    const uint64_t now = TimebaseNow();
    if (g_card_version != 0 || g_card_saving || g_card_read || card_file::Path().empty() || now < s_next)
        return;
    s_next = now + kTimebaseHz;
    g_card_read = card_file::Read(&g_card) == card_file::Found::Card;
}

// No operation is half done: what is on the card now can go to the disk. The game's own code says when one ends; the
// pause covers the ones that go together.
bool CardAtRest(uint64_t now) {
    constexpr uint64_t kPause = kTimebaseHz / 4;
    constexpr uint64_t kGivenUp = kTimebaseHz * 10;  // without a command for this long, that operation will not end
    const uint64_t last = g_card_last_command;  // `now` may be older than it
    return !g_card_erase && now >= last + kPause && (game::card_result() != game::kCardBusy || now >= last + kGivenUp);
}

void CardMarkDirty() {
    ++g_card_version;
    g_card_last_command = TimebaseNow();
}

void CardRaiseInterrupt() {
    if (g_card_irq_enable)
        g_exi[0].csr |= 0x2;  // EXIINT
}

void CardFinishErase(uint32_t start, uint32_t size) {
    g_card_last_command = TimebaseNow();
    if (g_card_refuses) {
        g_card_status |= kCardErrorBits;
    } else if (start < kCardSize) {
        std::fill_n(g_card.begin() + start, std::min(size, kCardSize - start), (uint8_t)0xFF);
        CardMarkDirty();
    }
    CardRaiseInterrupt();
}

void CardErase(uint32_t start, uint32_t size) {
    // The game gives an erase 2 s before it takes the card for broken.
    constexpr uint64_t kLongestWait = kTimebaseHz * 3 / 2;
    const uint64_t now = TimebaseNow();
    if (g_card_erase) {  // the same one again, still without an answer
        g_card_erase->start = start;
        g_card_erase->size = size;
    } else if (!g_card_saving && !card_file::Path().empty()) {
        const bool format = start == 0;  // nothing else touches the first block
        g_card_saving = true;
        g_card_erase = {start, size, CardIsOnDisk() ? card_file::Rehearse(format) : AskToSaveCard(), now + kLongestWait};
    } else {
        CardFinishErase(start, size);
    }
}

// The disk has answered, or it takes too long. That is not a "no" (it may be waking up): the game goes on, the save stays
// waiting for it, and the player is told on closing the game if it never got there.
void CardAnswerErase(uint64_t now) {
    const card_file::Answer answer = card_file::Result(g_card_erase->question);
    if (answer == card_file::Answer::Waiting && now < g_card_erase->deadline)
        return;
    if (answer == card_file::Answer::Waiting)
        Log("tarjeta: el disco tarda en responder, se sigue esperando");
    const bool refused = std::exchange(g_card_refuses, answer == card_file::Answer::Failed);
    if (g_card_refuses && !refused)
        Log("tarjeta: no se puede escribir en %s, el juego avisa", plat::Utf8(card_file::Path()).c_str());
    const PendingErase erase = *g_card_erase;
    g_card_erase.reset();
    CardFinishErase(erase.start, erase.size);
}

// The game thread, all the time. The whole file is written once the card is at rest, not for each of the hundreds of
// commands of a save, and by another thread: here it stopped the game and its sound.
void CardUpdate(uint64_t now) {
    if (g_card_erase)
        CardAnswerErase(now);
    if ((!g_card_saving && CardIsOnDisk()) || !CardAtRest(now))
        return;
    g_card_saving = false;
    const bool asked = g_card_asked_version == g_card_version;
    if (CardIsOnDisk() || (asked && (card_file::Result(g_card_asked) == card_file::Answer::Waiting || now < g_card_next_try)))
        return;
    // One that fails is tried again after 4 s, 8, 16 and then every 32.
    g_card_next_try = now + kTimebaseHz * (2u << std::min(card_file::FailuresInARow(), 4u));
    AskToSaveCard();
}

uint32_t CardAddress() {
    return (uint32_t)(g_card_cmd[1] & 0x7F) << 17 | (uint32_t)g_card_cmd[2] << 9 | (uint32_t)(g_card_cmd[3] & 3) << 7 |
           (g_card_cmd[4] & 0x7F);
}

void CardTransferByte(ExiChannel& c, bool write, uint8_t* byte) {
    const uint32_t i = c.bytes;
    if (write && i < sizeof(g_card_cmd))
        g_card_cmd[i] = *byte;
    const uint8_t op = g_card_cmd[0];
    if (i == 0) {
        if (!write)
            *byte = 0xFF;
        return;
    }
    switch (op) {
    case 0x00:  // device ID: 2 command bytes, then 4 ID bytes
        if (!write)
            *byte = i >= 2 && i < 6 ? (uint8_t)(kCardId >> (8 * (5 - i))) : 0;
        break;
    case 0x83:  // status
        if (!write)
            *byte = g_card_status;
        break;
    case 0x52:  // read array: 5 command bytes, latency dummies (writes), then data
        if (write) {
            if (i == 4) {
                g_card_ptr = CardAddress();
                if (g_card_ptr == 0)
                    CardLookAgain();
            }
        } else if (i >= 5) {
            *byte = g_card_ptr < kCardSize ? g_card[g_card_ptr] : 0xFF;
            g_card_ptr++;
        } else {
            *byte = 0xFF;
        }
        break;
    case 0xF2:  // page program
        if (write) {
            if (i == 4)
                g_card_ptr = CardAddress();
            else if (i >= 5 && g_card_ptr < kCardSize && !g_card_refuses) {
                g_card[g_card_ptr++] = *byte;
                CardMarkDirty();
            }
        }
        break;
    default:
        if (!write)
            *byte = 0;
        break;
    }
}

// Chip select released: commit the command that just finished.
void CardDeselect(ExiChannel& c) {
    if (c.bytes == 0)
        return;
    // SH_CARD_LOG=1: every command but read/status/write. Off by default: a save sent ~250 lines,
    // each one flushed to the log file, during the autosave.
    static const bool s_card_log = std::getenv("SH_CARD_LOG") != nullptr;
    if (s_card_log && g_card_cmd[0] != 0x52 && g_card_cmd[0] != 0x83 && g_card_cmd[0] != 0xF2)
        Log("card cmd %02X %02X %02X (%u bytes)", g_card_cmd[0], g_card_cmd[1], g_card_cmd[2], c.bytes);
    switch (g_card_cmd[0]) {
    case 0x89:  // clear status
        g_card_status &= ~kCardErrorBits;
        break;
    case 0x81:  // interrupt enable
        g_card_irq_enable = (g_card_cmd[1] & 1) != 0;
        break;
    case 0xF1: {  // sector erase (8 KiB)
        constexpr uint32_t kSector = 0x2000u;
        CardErase(((uint32_t)(g_card_cmd[1] & 0x7F) << 17 | (uint32_t)g_card_cmd[2] << 9) & ~(kSector - 1u), kSector);
        break;
    }
    case 0xF4:  // chip erase
        CardErase(0, kCardSize);
        break;
    case 0xF2:
        g_card_last_command = TimebaseNow();
        if (g_card_refuses)
            g_card_status |= kCardErrorBits;
        CardRaiseInterrupt();
        break;
    }
}

bool ExiDevicePresent(uint32_t ch, uint32_t cs) { return ch == 0 && cs == 1; }

void ExiTransferByte(ExiChannel& c, uint32_t ch, bool write, uint8_t* byte) {
    const uint32_t cs = c.selected_cs;
    if (ch == 0 && cs == 0 && !g_card.empty()) {
        CardTransferByte(c, write, byte);
        c.bytes++;
        return;
    }
    if (!ExiDevicePresent(ch, cs)) {
        if (!write) *byte = 0xFF;
        c.bytes++;
        return;
    }
    if (c.bytes < 4) {
        if (write)
            c.command = (c.command & ~(0xFFu << (8 * (3 - c.bytes)))) | ((uint32_t)*byte << (8 * (3 - c.bytes)));
        else
            *byte = 0;
    } else {
        const uint32_t index = c.bytes - 4;
        if (write) {
            if (constexpr uint32_t kWrite = 0x80000000u; c.command & kWrite)
                IplWriteByte(c, index, *byte);
        } else {
            *byte = IplReadByte(c, index);
        }
    }
    c.bytes++;
}

void UpdateExi() {
    bool pending = false;
    for (auto& c : g_exi)
        pending |= ((c.csr & 0x2) && (c.csr & 0x1)) || ((c.csr & 0x8) && (c.csr & 0x4)) ||
                   ((c.csr & 0x800) && (c.csr & 0x400));
    dol_interrupts_set_source(&g_irq, DOL_PI_CAUSE_EXI, pending);
}

void ExiWrite(uint32_t off, uint32_t v) {
    const uint32_t ch = off / 0x14, r = off % 0x14;
    if (ch >= 3) return;
    ExiChannel& c = g_exi[ch];
    switch (r) {
    case 0x00: {
        const uint32_t w1c = v & 0x80Au;
        c.csr &= ~w1c;
        const uint32_t keep_ro = c.csr & (0x80Au | 0x1000u);
        c.csr = keep_ro | (v & ~(0x80Au | 0x1000u));
        const uint32_t csbits = (v >> 7) & 7;
        const uint32_t cs = csbits & 1 ? 0 : csbits & 2 ? 1 : csbits & 4 ? 2 : 3;
        if (cs != c.selected_cs) {
            if (ch == 0 && c.selected_cs == 0 && !g_card.empty())
                CardDeselect(c);
            c.selected_cs = cs;
            c.bytes = 0;
            c.command = 0;
        }
        break;
    }
    case 0x04: c.mar = v & 0x03FFFFE0u; break;
    case 0x08: c.len = v & 0x03FFFFE0u; break;
    case 0x0C:
        c.cr = v & 0x3F;
        if (v & 1) {
            const bool dma = v & 2;
            const uint32_t rw = (v >> 2) & 3;
            if (dma) {
                uint8_t* p = GuestPtr(c.mar, c.len);
                for (uint32_t i = 0; p && i < c.len; i++)
                    ExiTransferByte(c, ch, rw == 1, p + i);
            } else {
                const uint32_t n = ((v >> 4) & 3) + 1;
                uint32_t result = 0;
                for (uint32_t i = 0; i < n; i++) {
                    uint8_t b = (uint8_t)(c.data >> (24 - 8 * i));
                    ExiTransferByte(c, ch, rw == 1, &b);
                    result |= (uint32_t)b << (24 - 8 * i);
                }
                if (rw != 1)
                    c.data = result;
            }
            c.cr &= ~1u;
            c.csr |= 0x8;  // TCINT
        }
        break;
    case 0x10: c.data = v; break;
    }
    UpdateExi();
}

uint32_t ExiRead(uint32_t off) {
    const uint32_t ch = off / 0x14, r = off % 0x14;
    if (ch >= 3) return 0;
    ExiChannel& c = g_exi[ch];
    switch (r) {
    case 0x00: {
        uint32_t v = c.csr & ~0x1000u;
        if (ch == 0 && !g_card.empty())
            v |= 0x1000u;  // EXT: memory card in slot A
        return v;
    }
    case 0x04: return c.mar;
    case 0x08: return c.len;
    case 0x0C: return c.cr;
    case 0x10: return c.data;
    }
    return 0;
}

// ---------------------------------------------------------------- DI (disc drive over game/)
// The game asks what went wrong (0xE0). An error it does not know, 0 included, is fatal at the second one: DVDGetDriveStatus
// says -1 for good and every load waits for ever. "Unrecovered read" (0x031100) is the scratched disc: the game shows its
// "disc could not be read" screen, waits for the lid to be closed, looks at the disc again and repeats the read.
constexpr uint32_t kDiReadError = 0x00031100u;
uint32_t g_di_error = 0;
uint64_t g_di_next_lid = 0;  // timebase

DolDiCommandResult DiResult(DvdState read) {
    if (read == DvdState::Reading)
        return DOL_DI_COMMAND_DEFERRED;
    if (read == DvdState::Done)
        return DOL_DI_COMMAND_COMPLETE;
    Log("DI read failed: offset %llX len %X -> %08X", (unsigned long long)g_di.command[1] << 2, g_di.command[2],
        g_di.dma_address);
    g_di_error = kDiReadError;
    return DOL_DI_COMMAND_ERROR;
}

DolDiCommandResult DiExecute(void*, DolDiCommand* cmd) {
    const uint32_t op = cmd->command[0] >> 24;
    switch (op) {
    case 0xA8: {
        uint64_t offset;
        uint32_t length;
        if ((cmd->command[0] & 0xFF) == 0x40) {  // read disc ID
            offset = 0;
            length = 0x20;
        } else {
            offset = (uint64_t)cmd->command[1] << 2;
            length = cmd->command[2];
        }
        if (length > cmd->dma_length)
            length = cmd->dma_length;
        uint8_t* dst = GuestPtr(cmd->dma_address, length);
        if (!dst) {  // the drive does not see where its data goes: an error would only bring the same read again
            Log("DI read outside RAM: offset %llX len %X -> %08X", (unsigned long long)offset, length, cmd->dma_address);
            return DOL_DI_COMMAND_COMPLETE;
        }
        return DiResult(DvdStartRead(offset, dst, length));
    }
    case 0x12: {  // inquiry
        if (uint8_t* dst = GuestPtr(cmd->dma_address, 0x20)) {
            static const uint8_t info[0x20] = {0x00, 0x00, 0x00, 0x02, 0x20, 0x02, 0x04, 0x02,
                                               0x61, 0x00, 0x00, 0x00};
            std::memcpy(dst, info, 0x20);
        }
        return DOL_DI_COMMAND_COMPLETE;
    }
    case 0xE0:  // request error
        if (cmd->immediate_data)
            *cmd->immediate_data = g_di_error;
        g_di_error = 0;
        return DOL_DI_COMMAND_COMPLETE;
    case 0xE2:  // audio stream status
        if (cmd->immediate_data)
            *cmd->immediate_data = 0;
        return DOL_DI_COMMAND_COMPLETE;
    default:
        return DOL_DI_COMMAND_COMPLETE;
    }
}

// The read the drive was doing has ended: the command completes, with its interrupt.
void UpdateDi() {
    if (g_di.control & DOL_DI_CONTROL_TSTART)
        if (const DvdState read = DvdTakeRead(); read != DvdState::Idle)
            dol_di_complete_command(&g_di, DiResult(read));  // Reading: nothing yet
    // The game waits for the lid (its interrupt on, no command): closed as soon as the disc can be read, and again if it
    // did not hear it (it ignores the lid for 200 ms after a reset).
    if ((g_di.cover & (DOL_DI_COVER_INT_MASK | DOL_DI_COVER_INT)) == DOL_DI_COVER_INT_MASK &&
        !(g_di.control & DOL_DI_CONTROL_TSTART) && TimebaseNow() >= g_di_next_lid && !DvdLost()) {
        g_di_next_lid = TimebaseNow() + kTimebaseHz / 2;
        dol_di_set_disc_present(&g_di, false);
        dol_di_set_disc_present(&g_di, true);
    }
    dol_interrupts_set_source(&g_irq, DOL_PI_CAUSE_DI, dol_di_interrupt_pending(&g_di));
}

// ---------------------------------------------------------------- AI
uint32_t g_ai_cr = 0, g_ai_vr = 0, g_ai_scnt = 0, g_ai_it = 0;
uint64_t g_ai_scnt_tb = 0;   // timebase when g_ai_scnt was last brought up to date
uint64_t g_ai_scnt_acc = 0;  // time since the last whole sample, in timebase ticks * rate (exact)

// Streaming sample counter: runs while PSTAT is set, at 48 kHz (AISFR=1) or 32 kHz. A sample is
// 843.75 timebase ticks at 48 kHz: the leftover is kept as ticks * rate, so the count never drifts.
void AdvanceAiCounter(uint64_t now) {
    if (g_ai_cr & 1) {
        const uint64_t rate = (g_ai_cr & 2) ? 48000 : 32000;
        g_ai_scnt_acc += (now - g_ai_scnt_tb) * rate;
        g_ai_scnt_tb = now;
        const uint64_t samples = g_ai_scnt_acc / kTimebaseHz;
        if (samples) {
            g_ai_scnt_acc -= samples * kTimebaseHz;
            const uint32_t before = g_ai_scnt;
            g_ai_scnt += (uint32_t)samples;
            if ((g_ai_cr & 0x10) && before < g_ai_it && g_ai_scnt >= g_ai_it)
                g_ai_cr |= 0x8;  // AIINT
        }
    } else {
        g_ai_scnt_tb = now;
        g_ai_scnt_acc = 0;
    }
}

void UpdateAi() {
    dol_interrupts_set_source(&g_irq, DOL_PI_CAUSE_AI, (g_ai_cr & 0x8) && (g_ai_cr & 0x4));
}

void SyncSources() {
    UpdatePe();
    dol_interrupts_set_source(&g_irq, DOL_PI_CAUSE_CP, CpInterruptPending());
    UpdateSi();
    UpdateExi();
    UpdateAi();
    UpdateDi();
    dol_interrupts_set_source(&g_irq, DOL_PI_CAUSE_DSP, DspInterruptPending());
}

uint32_t ViCurrentLineRegs(uint64_t now) {
    const uint64_t into = (now - g_retrace_start) % kRetraceTicks;
    const uint32_t line = 1 + (uint32_t)(into * 263 / kRetraceTicks);
    const uint32_t hct = 1 + (uint32_t)((into * 263 % kRetraceTicks) * 858 / kRetraceTicks);
    return (line << 16) | hct;
}

}  // namespace

uint16_t HostPadButtons(uint32_t port) {
    return port < 4u ? g_host_pad_buttons[port].load(std::memory_order_relaxed) : 0u;
}

bool MemoryCardFlush() {
    constexpr unsigned kLongestWaitMs = 5000;
    if (CardIsOnDisk())
        return true;
    if (!CardAtRest(TimebaseNow()))
        return false;
    // A save that the disk refused halfway: the game has told the player, and what it wrote before that changed nothing.
    if (card_file::FileHas(g_card))
        return true;
    return card_file::WaitFor(AskToSaveCard(), kLongestWaitMs) == card_file::Answer::Written;
}

void PadsBehind(uint32_t refreshes) { g_pads_behind = refreshes; }

bool MemoryCardWait() {
    constexpr unsigned kLongestWaitMs = 5000;
    card_file::WaitFor(card_file::LastRequest(), kLongestWaitMs);
    return !g_card_saving && CardIsOnDisk();
}

void DevicesInit() {
    dol_interrupts_init(&g_irq);
    dol_di_init(&g_di);
    dol_di_set_command_callback(&g_di, DiExecute, nullptr);
    dol_di_set_disc_present(&g_di, true);
    std::memset(g_cp, 0, sizeof(g_cp));
    std::memset(g_pe, 0, sizeof(g_pe));
    std::memset(g_mi, 0, sizeof(g_mi));
    InitSram();
    g_card.assign(kCardSize, 0xFF);
    if (!card_file::Path().empty())
        CardReadFile();
    for (auto& c : g_exi)
        c = ExiChannel{};
    g_exi[0].csr |= 0x1000u;  // EXT: IPL chip present on channel 0
    g_exi[0].selected_cs = 3;
    g_exi[1].selected_cs = 3;
    g_exi[2].selected_cs = 3;
    g_ai_cr = 0;
    g_retrace_start = TimebaseNow();
    g_next_retrace = g_retrace_start + kRetraceTicks;
    DspInit();
}

// steady_clock ns of the last VI retrace (the one the game's current frame started at), for the
// renderer's present pacing (dol_aurora_set_retrace_source). Game thread.
long long LastRetraceSteadyNs() {
    const uint64_t now = TimebaseNow();
    const uint64_t ago = now > g_retrace_start ? now - g_retrace_start : 0;
    const long long ago_ns = (long long)(ago / kTimebaseHz * 1000000000ull + (ago % kTimebaseHz) * 1000000000ull / kTimebaseHz);
    return (long long)std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch()).count() - ago_ns;
}

uint32_t g_retraces_skipped = 0;
uint32_t RetracesSkipped() { return g_retraces_skipped; }

void RequestEarlyRetrace() {
    const uint64_t now = TimebaseNow();
    if (g_next_retrace > now)
        g_next_retrace = now;
}

void VideoRetraceTick() {
    RaRetrace();
    ModsCheatsTick();
    dol_interrupts_assert_vi_retrace(&g_irq);
    SiLatchPads();
    UpdateSi();
}

void DevicesUpdate(uint64_t now) {
    CardUpdate(now);
    static uint64_t s_next_icons = 0;  // auto button style follows controller hot-plug
    if (now >= s_next_icons) {
        s_next_icons = now + kTimebaseHz;
        RequestButtonIcons();
    }
    if (now >= g_next_retrace) {
        // Skip retraces we missed while the game was busy instead of bursting them.
        g_retrace_start = g_next_retrace;
        g_next_retrace += kRetraceTicks;
        while (g_next_retrace <= now) {
            g_next_retrace += kRetraceTicks;
            ++g_retraces_skipped;
        }
        VideoRetraceTick();
        static uint64_t s_quit = 0;  // asked to: a save under way is let finish
        if (dol_platform_available() && dol_platform_should_quit() && s_quit == 0)
            s_quit = now;
        if (s_quit != 0 && ((!g_card_saving && CardIsOnDisk()) || CardAtRest(now) || now - s_quit > kTimebaseHz * 5)) {
            if (MemoryCardFlush() || !AskToSaveAgain()) {
                ClearCachesOnExit();
                CloseLog();
                plat::ExitNow(0);
            }
            s_quit = TimebaseNow();
        }
    }
    DspUpdate(now);
    AdvanceAiCounter(now);
    SyncSources();
}

bool ExternalInterruptPending() {
    SyncSources();
    return dol_interrupts_external_pending(&g_irq);
}

uint64_t NextDeviceDeadline() {
    const uint64_t d = DspNextDeadline();
    return d < g_next_retrace ? d : g_next_retrace;
}

std::string DebugIrqState() {
    SyncSources();
    char b[160];
    std::snprintf(b, sizeof(b), "pi cause=%08X mask=%08X di=%08X/%08X vi30=%02X%02X%02X%02X pe=%04X",
                  dol_interrupts_pi_cause(&g_irq), dol_interrupts_pi_mask(&g_irq), g_di.status, g_di.control,
                  g_irq.vi_regs[0x30], g_irq.vi_regs[0x31], g_irq.vi_regs[0x32], g_irq.vi_regs[0x33],
                  g_pe[0x0A / 2]);
    return b;
}

uint32_t AiDspSampleRate() { return (g_ai_cr & 0x40) ? 32000u : 48000u; }

// GX fences (GXDrawDone / GXSetDrawSync). With threaded GX they complete when the render
// thread has consumed every command before them (like the real GP finishing); the game
// thread then raises the PE interrupt at its next safe point. No artificial delay.
std::atomic<uint32_t> g_pe_async{0};  // bit 0 finish, bit 1 token
std::atomic<uint32_t> g_pe_async_token{0};

void GpuFenceDone(bool is_token, uint16_t token) {  // any thread
    FrameTrace(is_token ? "tokendone" : "finishdone", token);
    if (is_token) {
        g_pe_async_token.store(token);
        g_pe_async.fetch_or(2u);
    } else {
        g_pe_async.fetch_or(1u);
    }
    WakeIdle();
}

void PollPeAsync() {
    const uint32_t f = g_pe_async.load(std::memory_order_acquire);
    if (f == 0)
        return;
    const uint32_t got = g_pe_async.exchange(0);
    if (got & 2u)
        SignalPeToken((uint16_t)g_pe_async_token.load());
    if (got & 1u)
        SignalPeFinish();
}

void SignalPeFinish() {
    g_pe[0x0A / 2] |= 0x8;
    UpdatePe();
    RaiseIrq();
}

void SignalPeToken(uint16_t token) {
    g_pe_token = token;
    g_pe[0x0E / 2] = token;
    g_pe[0x0A / 2] |= 0x4;
    UpdatePe();
    RaiseIrq();
}

// XF 0x104F = playable-character draws; XF 0x104E = depth bias (float bits). Live FIFO only.
// Notas: docs/notas_codigo.md#devices-xf-tags
// Registers the real graphics chip does not have: how the game's thread tells the renderer about the next draws.
constexpr uint32_t kLoadXf = 0x10u;  // the chip's command: a register, then its value
constexpr uint32_t kXfRenderTexture = 0x104Au, kXfHud = 0x104Bu, kXfObject = 0x104Cu, kXfDepthBias = 0x104Eu,
                   kXfPlayer = 0x104Fu;
constexpr uint32_t kXfTwoRegisters = 1u << 16;
void GxDepthBias(float ndc) {
    if (!FifoLinked())
        return;
    uint32_t bits;
    std::memcpy(&bits, &ndc, 4);
    GatherWrite(kLoadXf, 1);
    GatherWrite(kXfDepthBias, 4);
    GatherWrite(bits, 4);
}

// XF 0x104C-0x104D = which object a draw is (interp pairing): the RenderWare atomic being drawn and the
// instance (the vector its frame was translated to: one ring, one laser segment), 0 = none. One XF load
// of both, only when they change. Notas: docs/notas_codigo.md#devices-xf-tags
void GxTagObject(uint32_t atomic, uint32_t instance) {
    static uint32_t s_atomic = 0, s_instance = 0;
    if ((atomic == s_atomic && instance == s_instance) || !FifoLinked())
        return;
    s_atomic = atomic;
    s_instance = instance;
    GatherWrite(kLoadXf, 1);
    GatherWrite(kXfTwoRegisters | kXfObject, 4);
    GatherWrite(atomic, 4);
    GatherWrite(instance, 4);
}

void GxTagPlayer(bool on) {
    if (!FifoLinked())
        return;
    GatherWrite(kLoadXf, 1);
    GatherWrite(kXfPlayer, 4);
    GatherWrite(on ? 1u : 0u, 4);
}
// XF 0x104A = draws into a texture (a camera whose raster is a camera texture). Live FIFO only.
void GxTagRenderTexture(bool on) {
    static bool s_on = false;
    if (on == s_on || !FifoLinked())
        return;
    s_on = on;
    GatherWrite(kLoadXf, 1);
    GatherWrite(kXfRenderTexture, 4);
    GatherWrite(on ? 1u : 0u, 4);
}


// XF 0x104B = 1: stage HUD sprite draws (the game's HUD sprite routine); 2: the stage loading screen's
// (TObjStageTitle); from 3 on: with two players, the HUD of one of them (hle.cpp). Live FIFO only.
void GxTagHud(uint32_t kind) {
    if (!FifoLinked())
        return;
    GatherWrite(kLoadXf, 1);
    GatherWrite(kXfHud, 4);
    GatherWrite(kind, 4);
}

}  // namespace sh

using namespace sh;

namespace {

uint32_t Read16Reg(const uint16_t* regs, uint32_t off, uint32_t size) {
    if (size == 4)
        return (uint32_t)regs[(off / 2) & 0x7F] << 16 | regs[(off / 2 + 1) & 0x7F];
    return regs[(off / 2) & 0x7F];
}

void Write16Reg(uint16_t* regs, uint32_t off, uint32_t value, uint32_t size) {
    if (size == 4) {
        regs[(off / 2) & 0x7F] = (uint16_t)(value >> 16);
        regs[(off / 2 + 1) & 0x7F] = (uint16_t)value;
    } else {
        regs[(off / 2) & 0x7F] = (uint16_t)value;
    }
}

}  // namespace

uint32_t ppc_mmio_read(uint32_t ea, uint32_t size) {
    if (ea >= 0xE0000000u) {
        const uint8_t* p = GuestPtr(ea, size);
        if (!p) return 0;
        uint32_t v = 0;
        for (uint32_t i = 0; i < size; i++)
            v = v << 8 | p[i];
        return v;
    }
    const uint32_t a = ea & 0xFFFFFF00u ? ea : ea;
    if (a >= 0xCC000000u && a < 0xCC001000u) {  // CP
        const uint32_t off = a & 0x7F;
        if (off == 0x00) return 0x000C | (g_cp_bp_hit ? 0x10 : 0);  // GP idle; breakpoint
        if (off == 0x30 || off == 0x32) return 0;  // read/write distance
        if (off == 0x38) return g_cp[0x34 / 2];
        if (off == 0x3A) return g_cp[0x36 / 2];
        return Read16Reg(g_cp, off, size);
    }
    if (a >= 0xCC001000u && a < 0xCC002000u) {  // PE
        const uint32_t off = a & 0xFF;
        if (off == 0x0E) return g_pe_token;
        return Read16Reg(g_pe, off, size);
    }
    if (a >= 0xCC002000u && a < 0xCC002100u) {  // VI
        const uint32_t off = a & 0xFF;
        if (off == 0x2C || off == 0x2E) {
            const uint32_t v = ViCurrentLineRegs(TimebaseNow());
            if (size == 4 && off == 0x2C) return v;
            return off == 0x2C ? v >> 16 : v & 0xFFFF;
        }
        return (uint32_t)dol_interrupts_mmio_read(&g_irq, ea, (uint8_t)size);
    }
    if (a >= 0xCC003000u && a < 0xCC003100u) {  // PI
        switch (a & 0xFF) {
        case 0x00:
        case 0x04: SyncSources(); return (uint32_t)dol_interrupts_mmio_read(&g_irq, ea, (uint8_t)size);
        case 0x0C: return g_pi_fifo_base;
        case 0x10: return g_pi_fifo_end;
        case 0x14: return g_pi_fifo_wptr;
        case 0x2C: return 0x246500B1u;  // hardware revision
        default: return 0;
        }
    }
    if (a >= 0xCC004000u && a < 0xCC005000u)  // MI
        return Read16Reg(g_mi, a & 0xFF, size);
    if (a >= 0xCC005000u && a < 0xCC005200u) {  // DSP / ARAM / AI DMA
        const uint32_t off = a & 0x1FF;
        if (size == 4)
            return (uint32_t)DspRead16(off) << 16 | DspRead16(off + 2);
        return DspRead16(off);
    }
    if (a >= 0xCC006000u && a < 0xCC006040u) {  // DI
        SyncSources();
        return (uint32_t)dol_di_mmio_read(&g_di, ea & ~3u, 4);
    }
    if (a >= 0xCC006400u && a < 0xCC006500u)  // SI
        return SiRead(a & 0xFF);
    if (a >= 0xCC006800u && a < 0xCC006840u)  // EXI
        return ExiRead(a & 0x3F);
    if (a >= 0xCC006C00u && a < 0xCC006C20u) {  // AI
        switch (a & 0x1F) {
        case 0x00: return g_ai_cr;
        case 0x04: return g_ai_vr;
        case 0x08: AdvanceAiCounter(TimebaseNow()); return g_ai_scnt;
        case 0x0C: return g_ai_it;
        }
        return 0;
    }
    Log("unhandled MMIO read%u %08X", size * 8, ea);
    return 0;
}

void ppc_mmio_write(uint32_t ea, uint32_t value, uint32_t size) {
    if (ea >= 0xE0000000u) {
        if (uint8_t* p = GuestPtr(ea, size))
            for (uint32_t i = 0; i < size; i++)
                p[i] = (uint8_t)(value >> (8 * (size - 1 - i)));
        return;
    }
    if ((ea & 0xFFFFF000u) == 0xCC008000u) {  // write-gather pipe
        GatherWrite(value, size);
        return;
    }
    const uint32_t a = ea;
    if (a >= 0xCC000000u && a < 0xCC001000u) {
        Write16Reg(g_cp, a & 0x7F, value, size);
        const uint32_t off = a & 0x7F;
        if (off == 0x02 || off == 0x3C || off == 0x3E) {
            UpdateCpBreakpoint();
            RaiseIrq();
        }
        return;
    }
    if (a >= 0xCC001000u && a < 0xCC002000u) {
        const uint32_t off = a & 0xFF;
        if (off == 0x0A) {
            // bits 0/1: interrupt enables; bits 2/3: write one to acknowledge.
            uint16_t ctrl = g_pe[0x0A / 2];
            ctrl = (uint16_t)((ctrl & 0x0C & ~(value & 0x0C)) | (value & 0x03) | (value & ~0x0Fu & 0xFFF0));
            g_pe[0x0A / 2] = ctrl;
            UpdatePe();
            return;
        }
        Write16Reg(g_pe, off, value, size);
        return;
    }
    if (a >= 0xCC002000u && a < 0xCC002100u) {
        dol_interrupts_mmio_write(&g_irq, ea, (uint8_t)size, value);
        RaiseIrq();
        return;
    }
    if (a >= 0xCC003000u && a < 0xCC003100u) {
        switch (a & 0xFF) {
        case 0x00:
        case 0x04:
            dol_interrupts_mmio_write(&g_irq, ea, (uint8_t)size, value);
            RaiseIrq();
            return;
        case 0x0C: g_pi_fifo_base = value; return;
        case 0x10: g_pi_fifo_end = value; return;
        case 0x14: g_pi_fifo_wptr = value; return;
        default: return;
        }
    }
    if (a >= 0xCC004000u && a < 0xCC005000u) {
        Write16Reg(g_mi, a & 0xFF, value, size);
        return;
    }
    if (a >= 0xCC005000u && a < 0xCC005200u) {
        const uint32_t off = a & 0x1FF;
        if (size == 4) {
            DspWrite16(off, (uint16_t)(value >> 16));
            DspWrite16(off + 2, (uint16_t)value);
        } else {
            DspWrite16(off, (uint16_t)value);
        }
        RaiseIrq();
        return;
    }
    if (a >= 0xCC006000u && a < 0xCC006040u) {
        static const bool s_log = [] {
            const char* v = std::getenv("SH_DVD_LOG");
            return v && v[0] >= '2';
        }();
        if (s_log && (a & 0x3Fu) == 0u && (value & 0x10u))  // DISR write acking TCINT
            Log("di ack %.4f lr %s", PerfSeconds(), SymbolName(g_ctx.lr));
        if ((a & 0x3Fu) == DOL_DI_STATUS_OFF && (value & DOL_DI_STATUS_BREAK))
            DvdCancelRead();
        dol_di_mmio_write(&g_di, nullptr, ea & ~3u, 4, value);
        RaiseIrq();
        return;
    }
    if (a >= 0xCC006400u && a < 0xCC006500u) {
        SiWrite(a & 0xFF, value);
        RaiseIrq();
        return;
    }
    if (a >= 0xCC006800u && a < 0xCC006840u) {
        ExiWrite(a & 0x3F, value);
        RaiseIrq();
        return;
    }
    if (a >= 0xCC006C00u && a < 0xCC006C20u) {
        switch (a & 0x1F) {
        case 0x00: {
            AdvanceAiCounter(TimebaseNow());
            const uint32_t w1c = value & 0x8;
            g_ai_cr = (g_ai_cr & 0x8 & ~w1c) | (value & ~0x8u & 0x7F);
            if (value & 0x20) g_ai_scnt = 0, g_ai_scnt_acc = 0;
            break;
        }
        case 0x04: g_ai_vr = value; break;
        case 0x08: break;
        case 0x0C: g_ai_it = value; break;
        }
        UpdateAi();
        RaiseIrq();
        return;
    }
    Log("unhandled MMIO write%u %08X = %08X", size * 8, ea, value);
}

uint64_t ppc_mmio_read64(uint32_t ea) {
    return (uint64_t)ppc_mmio_read(ea, 4) << 32 | ppc_mmio_read(ea + 4, 4);
}

void ppc_mmio_write64(uint32_t ea, uint64_t value) {
    if ((ea & 0xFFFFF000u) == 0xCC008000u) {
        GatherWrite(value >> 32, 4);
        GatherWrite((uint32_t)value, 4);
        return;
    }
    ppc_mmio_write(ea, (uint32_t)(value >> 32), 4);
    ppc_mmio_write(ea + 4, (uint32_t)value, 4);
}
