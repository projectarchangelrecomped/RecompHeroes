// Sonic Heroes - native PC runtime entry point.
//
// Boots the recompiled main.dol against the game data exported from the user's own disc into
// game/ (next to the executable), the way the console's IPL and apploader would.
#include <algorithm>
#include <atomic>
#include <array>
#include <unordered_map>
#include <chrono>
#include <cwchar>
#include <cstdlib>
#include "background.h"
#include "bytes.h"
#include "card_file.h"
#include "log_file.h"
#include "runtime.h"
#include "anim_retarget.h"

#include "ppc_config.h"

extern "C" {
#include "gxruntime/aurora_backend.h"
#include <aurora/aurora.h>
#include "gxruntime/platform.h"
}

#include "platform.h"

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keyboard.h>

#ifdef _WIN32
#include <windows.h>
#include <dbghelp.h>
#include <tlhelp32.h>
#include <timeapi.h>
#include <shellapi.h>
#else
#include <SDL3/SDL_hints.h>
#include <SDL3/SDL_init.h>
#include <execinfo.h>
#include <signal.h>
#include <strings.h>
#include <unistd.h>
#endif

#include <csignal>
#include <exception>

#include <cstdio>
#include <cstring>
#include <fstream>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>
#ifdef __linux__
#include <sys/prctl.h>
#endif

extern "C" void aurora_vsync_mode_init(int mode);  // gpu.cpp: vsync off = immediate, fast = mailbox
extern "C" void dol_aurora_render_status(unsigned long long* beat, int* phase);  // aurora_gx_thread.cpp
extern "C" void dol_aurora_picture_status(unsigned long long* drawn, unsigned long long* presented, const char** why);
extern "C" unsigned long long dol_aurora_draws();  // since the start
extern "C" unsigned long dol_aurora_render_tid();
extern "C" unsigned long dol_aurora_game_tid();
extern "C" unsigned long dol_aurora_present_tid();
extern "C" unsigned long aurora_render_worker_tid();

namespace sh {
uint32_t g_guest_scratch = 0;  // runtime.h
// Game-thread beat (each game frame): the render watchdog cannot see a game thread stuck
// in a loop, since the render thread keeps beating while it waits for frames.
std::atomic<unsigned long long> g_game_beat{0};
std::atomic<unsigned long> g_game_tid{0};
void NoteGameBeat() {
#ifdef _WIN32
    if (g_game_tid.load(std::memory_order_relaxed) == 0)
        g_game_tid.store(GetCurrentThreadId(), std::memory_order_relaxed);
#endif
    g_game_beat.fetch_add(1, std::memory_order_relaxed);
}
extern "C" const char* aurora_get_gpu_info(void);

namespace {

LogFile* g_log = nullptr;
// Something has the process already (an error box, a crash report): the watchdog keeps out of it and the log doesn't wait.
std::atomic<bool> g_ending{false};


std::filesystem::path ExeDir() { return plat::ExeDir(); }

bool ReadFileBytes(const std::filesystem::path& p, std::vector<uint8_t>* out) {
    std::ifstream f(p, std::ios::binary);
    if (!f)
        return false;
    out->assign(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
    return true;
}

uint64_t Fnv1a(const std::vector<uint8_t>& bytes) {
    uint64_t h = 0xcbf29ce484222325ull;
    for (uint8_t b : bytes) {
        h ^= b;
        h *= 0x100000001b3ull;
    }
    return h;
}

bool LoadDol(const std::vector<uint8_t>& dol) {
    if (dol.size() < game::DolHeader::kSize)
        return false;
    const game::DolHeader header{dol.data()};
    for (uint32_t i = 0; i < header.kNumSections; i++) {
        const uint32_t off = header.offset(i), addr = header.address(i), size = header.size(i);
        if (!size)
            continue;
        uint8_t* dst = GuestPtr(addr, size);
        if (!dst || (uint64_t)off + size > dol.size())
            return false;
        std::memcpy(dst, header.data + off, size);
    }
    const uint32_t bss = header.bss(), bss_size = header.bss_size();
    if (uint8_t* p = GuestPtr(bss, bss_size)) {
        // BSS overlaps the small data sections in the DOL; only clear what no section covers.
        for (uint32_t a = bss; a < bss + bss_size; a += 4) {
            bool covered = false;
            for (uint32_t i = header.kFirstDataSection; i < header.kNumSections && !covered; i++) {
                const uint32_t sa = header.address(i), ss = header.size(i);
                covered = ss && a >= sa && a < sa + ss;
            }
            if (!covered)
                std::memset(p + (a - bss), 0, 4);
        }
    }
    return true;
}

// What the console leaves at the start of its memory for the game.
namespace low_memory {
constexpr uint32_t kDiscId = 0x80000000u, kDiscIdSize = 0x20u;  // the first bytes of boot.bin
constexpr game::Value<uint32_t> boot_kind() { return {0x80000020u}; }
constexpr game::Value<uint32_t> version() { return {0x80000024u}; }
constexpr game::Value<uint32_t> physical_ram() { return {0x80000028u}; }
constexpr game::Value<uint32_t> console_type() { return {0x8000002Cu}; }
// The part of the RAM the game may use.
constexpr game::Value<uint32_t> arena_low() { return {0x80000030u}; }
constexpr game::Value<uint32_t> arena_high() { return {0x80000034u}; }
constexpr game::Value<uint32_t> fst() { return {0x80000038u}; }  // the disc's table of files, and its most size
constexpr game::Value<uint32_t> fst_max_size() { return {0x8000003Cu}; }
constexpr game::Value<uint32_t> tv_mode() { return {0x800000CCu}; }
constexpr game::Value<uint32_t> aram_size() { return {0x800000D0u}; }  // the sound chip's memory
constexpr game::Value<uint32_t> simulated_ram() { return {0x800000F0u}; }
constexpr game::Value<uint32_t> bi2() { return {0x800000F4u}; }  // sys/bi2.bin
constexpr game::Value<uint32_t> bus_clock() { return {0x800000F8u}; }
constexpr game::Value<uint32_t> cpu_clock() { return {0x800000FCu}; }

constexpr uint32_t kBootedFromDisc = 0x0D15EA5Eu, kRetailConsole = 3u, kNtsc = 0u;
constexpr uint32_t kRamEnd = 0x81800000u;  // of the console
}  // namespace low_memory
constexpr uint32_t kBootBinSize = 0x440u, kBootFstMaxSize = 0x42Cu;  // boot.bin, and where the table's size is in it

bool SetupBoot(const std::filesystem::path& game) {
    std::vector<uint8_t> boot, bi2;
    const std::vector<uint8_t>& fst = DvdFst();
    if (!ReadFileBytes(game / "sys" / "boot.bin", &boot) || boot.size() < kBootBinSize || fst.empty() ||
        !ReadFileBytes(game / "sys" / "bi2.bin", &bi2))
        return false;
    std::memcpy(GuestPtr(low_memory::kDiscId, low_memory::kDiscIdSize), boot.data(), low_memory::kDiscIdSize);
    low_memory::boot_kind() = low_memory::kBootedFromDisc;
    low_memory::version() = 1;
    low_memory::physical_ram() = kMem1Size;
    low_memory::console_type() = low_memory::kRetailConsole;
    const uint32_t fst_size = (uint32_t)fst.size();
    const uint32_t fst_addr = (low_memory::kRamEnd - fst_size) & ~31u;
    const uint32_t bi2_addr = (fst_addr - (uint32_t)bi2.size()) & ~31u;
    g_guest_scratch = (bi2_addr - kGuestScratchSize) & ~31u;  // below bi2, out of the arena
    std::memset(GuestPtr(g_guest_scratch, kGuestScratchSize), 0, kGuestScratchSize);
    std::memcpy(GuestPtr(fst_addr, fst_size), fst.data(), fst_size);
    std::memcpy(GuestPtr(bi2_addr, (uint32_t)bi2.size()), bi2.data(), bi2.size());
    low_memory::arena_low() = 0;  // from the DOL
    low_memory::arena_high() = g_guest_scratch;  // the runtime's scratch above it
    low_memory::fst() = fst_addr;
    low_memory::fst_max_size() = Be32(&boot[kBootFstMaxSize]);
    low_memory::tv_mode() = low_memory::kNtsc;
    low_memory::aram_size() = 16u * 1024u * 1024u;
    low_memory::simulated_ram() = kMem1Size;
    low_memory::bi2() = bi2_addr;
    low_memory::bus_clock() = 162000000u;
    low_memory::cpu_clock() = 486000000u;
    return true;
}

bool ResolveGuest(void*, u32 address, u32 size, DolGuestAddressSpace space, DolGuestResourceKind,
                  const void** data, u32* available) {
    uint32_t phys;
    if (space == DOL_GUEST_ADDRESS_PHYSICAL || address < kGuestRamStart)
        phys = address & kPhysicalMask;
    else
        phys = address & kPhysicalMask;
    if (phys >= kGuestRamSize)
        return false;
    *data = g_base + kGuestRamStart + phys;
    *available = kGuestRamSize - phys;
    (void)size;
    return true;
}

// Call stack of the current thread into the log (abort / terminate: no exception record).
#ifndef _WIN32
void LogStack() {
    void* frames[48];
    const int n = backtrace(frames, 48);
    char** names = backtrace_symbols(frames, n);
    for (int i = 1; i < n; i++)
        Log("  #%d %s", i - 1, names ? names[i] : "?");
    std::free(names);
}
#else
void LogStack() {
    void* frames[48];
    const USHORT n = CaptureStackBackTrace(1, 48, frames, nullptr);
    HANDLE proc = GetCurrentProcess();
    static const bool sym_ok = [proc] {
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        return SymInitialize(proc, nullptr, TRUE) != FALSE;
    }();
    alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256];
    auto* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
    for (USHORT i = 0; i < n; i++) {
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 255;
        DWORD64 disp = 0;
        HMODULE mod = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)frames[i], &mod);
        char mod_name[MAX_PATH] = "?";
        if (mod)
            GetModuleFileNameA(mod, mod_name, MAX_PATH);
        const char* base = std::strrchr(mod_name, '\\');
        if (sym_ok && SymFromAddr(proc, (DWORD64)frames[i], &disp, sym))
            Log("  #%u %s!%s+0x%llX", i, base ? base + 1 : mod_name, sym->Name, (unsigned long long)disp);
        else
            Log("  #%u %s+0x%llX", i, base ? base + 1 : mod_name,
                (unsigned long long)((uint8_t*)frames[i] - (uint8_t*)mod));
    }
}
#endif

void OnAbort(int) {
    g_ending = true;
    plat::BlockShiftShortcuts(false);
    Log("CRASH: abort() en hilo %lu", plat::ThreadId());
    LogStack();
}

void OnTerminate() {
    const char* what = "(sin excepcion)";
    std::string msg;
    if (auto e = std::current_exception()) {
        try {
            std::rethrow_exception(e);
        } catch (const std::exception& ex) {
            msg = ex.what();
            what = msg.c_str();
        } catch (...) {
            what = "(excepcion desconocida)";
        }
    }
    Log("CRASH: std::terminate: %s", what);
    std::abort();
}

// Freeze diagnosis: the render loop stops beating for 4 s (Windows then closes the game as hung,
// with no crash log): log what the render thread was doing and where the game thread is, and how
// long it took if it comes back.
#ifdef _WIN32
// Walks a suspended thread's stack with the unwind tables; faulting reads end the walk.
// Notas: docs/notas_codigo.md#main-stack-sampler
static void SampleStack(CONTEXT ctx, DWORD64* pcs, int max) {
    __try {
        for (int n = 0; n < max && ctx.Rip != 0; ++n) {
            pcs[n] = ctx.Rip;
            DWORD64 base = 0;
            PRUNTIME_FUNCTION fe = RtlLookupFunctionEntry(ctx.Rip, &base, nullptr);
            if (fe == nullptr) {  // leaf: return address on top of the stack
                ctx.Rip = *reinterpret_cast<const DWORD64*>(ctx.Rsp);
                ctx.Rsp += 8;
            } else {
                void* hd = nullptr;
                DWORD64 ef = 0;
                RtlVirtualUnwind(UNW_FLAG_NHANDLER, base, ctx.Rip, fe, &ctx, &hd, &ef, nullptr);
            }
        }
    } __except (EXCEPTION_EXECUTE_HANDLER) {
    }
}

// Hang watchdog: the render thread's stack (suspended a moment), symbols from the pdb.
void LogThreadStack(unsigned long tid, const char* tag = "render", bool ours_only = false) {
    HANDLE th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
    if (th == nullptr)
        return;
    HANDLE proc = GetCurrentProcess();
    static const bool sym_ok = [proc] {
        SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
        return SymInitialize(proc, nullptr, TRUE) != FALSE;
    }();
    DWORD64 pcs[40]{};
    if (SuspendThread(th) != (DWORD)-1) {
        CONTEXT ctx{};
        ctx.ContextFlags = CONTEXT_FULL;
        if (GetThreadContext(th, &ctx))
            SampleStack(ctx, pcs, 40);  // no memory asked for: the thread may hold the heap's lock
        ResumeThread(th);  // before any logging: the log may need a lock the thread holds
    }
    CloseHandle(th);
    alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256];
    auto* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
    std::vector<std::string> lines;
    bool ours = false;
    const HMODULE exe = GetModuleHandleW(nullptr);
    for (int i = 0; i < 40 && pcs[i] != 0; i++) {
        sym->SizeOfStruct = sizeof(SYMBOL_INFO);
        sym->MaxNameLen = 255;
        DWORD64 disp = 0;
        HMODULE mod = nullptr;
        GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)pcs[i], &mod);
        ours |= mod == exe;
        char line[400];
        if (sym_ok && SymFromAddr(proc, pcs[i], &disp, sym))
            std::snprintf(line, sizeof line, "  %s #%d %s+0x%llX", tag, i, sym->Name, (unsigned long long)disp);
        else
            std::snprintf(line, sizeof line, "  %s #%d %llX", tag, i, (unsigned long long)pcs[i]);
        lines.emplace_back(line);
    }
    if (ours_only && !ours)
        return;  // a system / driver pool thread: no code of ours on its stack
    for (const std::string& l : lines)
        Log("%s", l.c_str());
}
#endif

#ifdef _WIN32
#ifdef SH_PGO_GEN
extern "C" int __llvm_profile_write_file(void);
#endif

// SH_PROF="start:secs[:game|worker|present]": sampling profiler. From start (s after launch) for secs,
// every ms the render (or game, render worker, present) thread is suspended and its stack walked;
// prof.txt gets the hottest functions, self (top frame) and inclusive (anywhere in the first 24 frames).
void StartSampler() {
    const char* env = std::getenv("SH_PROF");
    if (env == nullptr)
        return;
    double start = 0, secs = 0;
    char which[16] = "";
    if (std::sscanf(env, "%lf:%lf:%15s", &start, &secs, which) < 2)
        return;
    const bool game = std::strcmp(which, "game") == 0;
    const bool worker = std::strcmp(which, "worker") == 0;
    const bool present = std::strcmp(which, "present") == 0;
    std::thread([start, secs, game, worker, present] {
        std::this_thread::sleep_for(std::chrono::milliseconds(int(start * 1000)));
        const unsigned long tid = game      ? dol_aurora_game_tid()
                                  : worker  ? aurora_render_worker_tid()
                                  : present ? dol_aurora_present_tid()
                                            : dol_aurora_render_tid();
        HANDLE th = OpenThread(THREAD_SUSPEND_RESUME | THREAD_GET_CONTEXT | THREAD_QUERY_INFORMATION, FALSE, tid);
        if (th == nullptr)
            return;
        HANDLE proc = GetCurrentProcess();
        static const bool sym_ok = [proc] {
            SymSetOptions(SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS | SYMOPT_LOAD_LINES);
            return SymInitialize(proc, nullptr, TRUE) != FALSE;
        }();
        timeBeginPeriod(1);
        std::vector<std::array<DWORD64, 24>> samples;
        const auto end = std::chrono::steady_clock::now() + std::chrono::milliseconds(int(secs * 1000));
        while (std::chrono::steady_clock::now() < end) {
            std::array<DWORD64, 24> pcs{};
            if (SuspendThread(th) != (DWORD)-1) {
                CONTEXT ctx{};
                ctx.ContextFlags = CONTEXT_FULL;
                if (GetThreadContext(th, &ctx))
                    SampleStack(ctx, pcs.data(), 24);
                ResumeThread(th);
                samples.push_back(pcs);
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
        timeEndPeriod(1);
        CloseHandle(th);
        // Symbolize (function start address -> name), count self and inclusive.
        std::unordered_map<DWORD64, std::string> names;
        auto name_of = [&](DWORD64 pc, DWORD64& fn) -> const std::string& {
            alignas(SYMBOL_INFO) char buf[sizeof(SYMBOL_INFO) + 256];
            auto* sym = reinterpret_cast<SYMBOL_INFO*>(buf);
            sym->SizeOfStruct = sizeof(SYMBOL_INFO);
            sym->MaxNameLen = 255;
            DWORD64 disp = 0;
            fn = pc;
            std::string nm = "?";
            if (sym_ok && SymFromAddr(proc, pc, &disp, sym)) {
                fn = pc - disp;
                nm = sym->Name;
            }
            return names.emplace(fn, nm).first->second;
        };
        std::unordered_map<std::string, unsigned> self, incl, lines, under_self, under_child;
        // SH_PROF_UNDER=<part of a function name>: also what the samples inside that function spend
        // (their top frame) and its direct callees.
        const char* under_env = std::getenv("SH_PROF_UNDER");
        const std::string under = under_env != nullptr ? under_env : "";
        unsigned under_n = 0;
        for (const auto& s : samples) {
            if (s[0] != 0) {
                IMAGEHLP_LINE64 ln{};
                ln.SizeOfStruct = sizeof ln;
                DWORD ldisp = 0;
                if (sym_ok && SymGetLineFromAddr64(proc, s[0], &ldisp, &ln)) {
                    const char* f = std::strrchr(ln.FileName, '\\');
                    char key[300];
                    std::snprintf(key, sizeof key, "%s:%lu", f ? f + 1 : ln.FileName, ln.LineNumber);
                    ++lines[key];
                }
            }
            if (!under.empty()) {
                for (int i = 0; i < 24 && s[i] != 0; ++i) {
                    DWORD64 fn = 0;
                    if (name_of(s[i], fn).find(under) == std::string::npos)
                        continue;
                    ++under_n;
                    DWORD64 f0 = 0;
                    ++under_self[name_of(s[0], f0)];
                    ++under_child[i > 0 ? name_of(s[i - 1], f0) : std::string("(propio)")];
                    break;
                }
            }
            std::vector<std::string> seen;
            for (int i = 0; i < 24 && s[i] != 0; ++i) {
                DWORD64 fn = 0;
                const std::string nm = name_of(s[i], fn);
                if (i == 0)
                    ++self[nm];
                if (std::find(seen.begin(), seen.end(), nm) == seen.end()) {
                    seen.push_back(nm);
                    ++incl[nm];
                }
            }
        }
        FILE* out = std::fopen("prof.txt", "w");
        if (out == nullptr)
            return;
        auto dump = [&](const char* title, const std::unordered_map<std::string, unsigned>& m) {
            std::vector<std::pair<unsigned, std::string>> v;
            for (const auto& [k, c] : m)
                v.emplace_back(c, k);
            std::sort(v.rbegin(), v.rend());
            std::fprintf(out, "== %s (%zu muestras, hilo %s)\n", title, samples.size(), game ? "juego" : "render");
            for (size_t i = 0; i < v.size() && i < 45; ++i)
                std::fprintf(out, "%6.2f%%  %s\n", 100.0 * v[i].first / samples.size(), v[i].second.c_str());
        };
        dump("propio", self);
        dump("inclusivo", incl);
        dump("lineas (propio)", lines);
        if (!under.empty()) {
            std::fprintf(out, "== bajo %s: %u muestras (%.2f%%)\n", under.c_str(), under_n,
                         samples.empty() ? 0.0 : 100.0 * under_n / samples.size());
            dump("bajo: propio", under_self);
            dump("bajo: hijos directos", under_child);
        }
        std::fclose(out);
    }).detach();
}
#endif

// The game runs but the player sees nothing new: a counter that stands still while the game's advances.
const auto g_started = std::chrono::steady_clock::now();

// A graphics driver that never returns from a call cannot be interrupted, and everything that is drawn waits for it:
// nothing in this process brings the picture back. The game saves and starts again by itself. Only once: if the new one
// ends up the same soon after its start, the player is told.
[[noreturn]] void StartAgain() {
    constexpr auto kSoon = std::chrono::minutes(10);
    constexpr const char* kMark = "SH_STARTED_AGAIN";
    g_ending = true;
    const bool saved = MemoryCardWait();
    if (!saved)
        Log("tarjeta: la ultima partida no se ha podido guardar");
    const bool again = !plat::HasEnv(kMark) || std::chrono::steady_clock::now() - g_started > kSoon;
    Log("cuelgue: la grafica no responde: %s", again ? "el juego se abre otra vez" : "ya se abrio otra vez hace poco, se cierra");
    CloseLog();  // the new one keeps it as SonicHeroes.previous.log
    if (!again || !OpenAgain(kMark))
        if (!plat::HasEnv("SH_NO_ERRORBOX"))
            plat::ErrorBox("HeroesRecomp", saved
                ? "The driver of the graphics card has stopped answering and the game has to close.\n"
                  "Your progress is saved. Update the driver, or choose another renderer in PC Settings."
                : "The driver of the graphics card has stopped answering and the game has to close.\n"
                  "Your last save could not be written. Update the driver, or choose another renderer in PC Settings.");
    plat::EndNow();
}

// Once a minute, what became of its frames: with the picture frozen it tells where they stop.
void LogPictureMinute(unsigned long long game, unsigned long long drawn, unsigned long long shown) {
    static auto s_next = std::chrono::steady_clock::now() + std::chrono::minutes(1);
    static unsigned long long s_game = 0, s_drawn = 0, s_shown = 0, s_draws = 0;
    static AuroraPictureCounts s_counts{};
    const auto now = std::chrono::steady_clock::now();
    if (now < s_next)
        return;
    s_next = now + std::chrono::minutes(1);
    AuroraPictureCounts counts{};
    aurora_picture_counts(&counts);
    const unsigned long long draws = dol_aurora_draws();
    Log("imagen: ultimo minuto: el juego hizo %llu, dibujadas %llu (%llu dibujos), en la ventana %llu, retenidas %llu, "
        "rechazadas %llu, graficos hechos %u veces",
        game - s_game, drawn - s_drawn, draws - s_draws, shown - s_shown, counts.held - s_counts.held,
        counts.refused - s_counts.refused, counts.devices);
    s_game = game, s_drawn = drawn, s_shown = shown, s_draws = draws, s_counts = counts;
}

struct PictureWatch {
    const char* what;
    unsigned long long last = 0;
    unsigned long long game = 0;  // game frames when `last` changed
    unsigned long long game_look = 0;
    std::chrono::steady_clock::time_point since{};
    bool told = false;
    // Remake: looks, one each 0.5 s, without one though the game goes on or `stuck` (a sleeping PC takes none)
    unsigned looks = 0, next_try = kTry;
    static constexpr unsigned kTry = 12;
    static constexpr unsigned kStuck = 20;     // 10 s: longer than any shader takes to compile
    static constexpr unsigned kHopeless = 90;  // 45 s: not even after giving up the device

    void Check(unsigned long long count, unsigned long long beat, const char* why, bool stuck) {
        const auto now = std::chrono::steady_clock::now();
        const double secs = std::chrono::duration<double>(now - since).count();
        if (beat != std::exchange(game_look, beat) || stuck)
            ++looks;
        const bool hidden = why && std::strncmp(why, "window", 6) == 0;
        if (hidden || count != last || since == std::chrono::steady_clock::time_point{}) {
            if (!hidden && told)
                Log("imagen: %s de nuevo tras %.1f s", what, secs);
            last = count;
            game = beat;
            since = now;
            told = false;
            looks = 0;
            next_try = kTry;
        } else if (!told && secs >= 4.0 && beat - game >= 60) {
            told = true;
            Log("imagen: el juego sigue (%llu imagenes) y hace %.1f s que no hay %s%s%s", beat - game, secs, what,
                why ? ": " : "", why ? why : "");
        }
    }

    // Whatever the reason, the player gets the picture back: everything in the graphics is made again, at 6 s, 12 s,
    // 24 s... and no less than once a minute (gpu.cpp sets the pace). `stuck`: the render thread is waiting for something, and the game for it.
    void Remake(unsigned long long beat, bool stuck) {
        if (looks < next_try || (beat - game < 60 && !stuck))
            return;
        if (aurora_lose_graphics(stuck ? "the render thread is stuck" : "no new picture in the window", stuck))
            next_try = (std::min)(next_try * 2, looks + 120u);
    }
};

void StartHangWatchdog() {
    std::thread([] {
        using Clock = std::chrono::steady_clock;
        unsigned long long last = 0;
        auto since = Clock::now();
        bool reported = false;
        for (;;) {
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
            unsigned long long beat = 0;
            int phase = 0;
            dol_aurora_render_status(&beat, &phase);
            {
                static PictureWatch shown{"imagen nueva en la ventana"}, drawn{"nada dibujado"};
                unsigned long long n_drawn = 0, n_shown = 0;
                const char* why = nullptr;
                dol_aurora_picture_status(&n_drawn, &n_shown, &why);
                const unsigned long long game = g_game_beat.load(std::memory_order_relaxed);
                static unsigned long long s_beat = 0;
                static unsigned s_still = 0;  // looks with the render thread at the same piece of work
                constexpr int kWindow = 3;    // Windows has the thread, or it looks at its messages while it waits
                if (beat == 0 || beat != s_beat || phase == 0)
                    s_still = 0;
                else if (phase != kWindow)
                    ++s_still;
                s_beat = beat;
                if (s_still >= PictureWatch::kHopeless && !g_ending)
                    StartAgain();
                shown.Check(n_shown, game, why, s_still != 0);
                shown.Remake(game, s_still >= PictureWatch::kStuck);
                drawn.Check(n_drawn, game, why, false);
                LogPictureMinute(game, n_drawn, n_shown);
                WatchForBlackPicture();
            }
            const auto now = Clock::now();
            const double secs = std::chrono::duration<double>(now - since).count();
            {
                static unsigned long long g_last = 0;
                static auto g_since = now;
                static bool g_told = false;
                const unsigned long long gb = g_game_beat.load(std::memory_order_relaxed);
                if (gb != g_last || gb == 0) {
                    g_last = gb;
                    g_since = now;
                    g_told = false;
                } else if (!g_told && std::chrono::duration<double>(now - g_since).count() >= 4.0) {
                    g_told = true;
                    Log("cuelgue: juego parado 4 s; juego en lr=%s r1=%08X", SymbolName(g_ctx.lr), g_ctx.r[1]);
#ifdef _WIN32
                    if (const unsigned long gt = g_game_tid.load(std::memory_order_relaxed))
                        LogThreadStack(gt, "juego");
#endif
                }
            }
            if (beat != last) {
                if (reported)
                    Log("cuelgue: render reanudado tras %.1f s", secs);
                last = beat;
                since = now;
                reported = false;
                continue;
            }
            if (beat == 0 || reported || secs < 4.0)
                continue;  // renderer not threaded yet, already told, or still short
            static const char* const kPhase[] = {"esperando", "interpolacion", "GX", "eventos de ventana"};
            Log("cuelgue: render parado %.1f s (fase %s); juego en lr=%s r1=%08X", secs,
                phase >= 0 && phase < 4 ? kPhase[phase] : "?", SymbolName(g_ctx.lr), g_ctx.r[1]);
#ifdef _WIN32
            if (const unsigned long tid = dol_aurora_render_tid()) {
                LogThreadStack(tid);
                // Every other thread too (who holds the lock the render thread waits on).
                HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPTHREAD, 0);
                if (snap != INVALID_HANDLE_VALUE) {
                    THREADENTRY32 te{};
                    te.dwSize = sizeof te;
                    const DWORD pid = GetCurrentProcessId(), self = GetCurrentThreadId();
                    int dumped = 0;
                    for (BOOL ok = Thread32First(snap, &te); ok && dumped < 200; ok = Thread32Next(snap, &te)) {
                        if (te.th32OwnerProcessID != pid || te.th32ThreadID == self || te.th32ThreadID == tid)
                            continue;
                        char tag[24];
                        std::snprintf(tag, sizeof tag, "hilo %lu", te.th32ThreadID);
                        LogThreadStack(te.th32ThreadID, tag, true);
                        ++dumped;
                    }
                    CloseHandle(snap);
                }
            }
#endif
            reported = true;
        }
    }).detach();
}

// A hardware register (0xCC00xxxx) reached by a load/store emitted without the MMIO check lands on
// the reservation's never-mapped 0xCC00xxxx: name it. Notas: docs/notas_codigo.md#recomp-mmio
void LogUncheckedMmio(uint64_t guest) {
    constexpr uint32_t kRegisters = 0xCC000000u, kRegistersEnd = 0xCC010000u;
    if (guest >= kRegisters && guest < kRegistersEnd)
        Log("CRASH: registro de hardware %08llX accedido sin comprobacion MMIO: la funcion debe ir en [mmio] de "
            "config/recomp.ini", (unsigned long long)guest);
}

// The game's functions that were running at a crash, from the last one. Only meaningful for the
// main guest thread (g_ctx).
void LogGuestStack() {
    game::StackFrame frame{uint32_t(g_ctx.r[1])};
    for (int i = 0; i < 16; ++i) {
        if (!IsGuestRam(frame.address) || (frame.address & 3u) != 0u)
            break;
        const game::StackFrame caller{frame.caller()};
        if (caller.address <= frame.address || caller.address >= kGuestRamEnd)
            break;
        Log("  guest #%d %s", i, SymbolName(caller.return_address()));
        frame = caller;
    }
}

#ifndef _WIN32
// SIGSEGV & co.: log where (host and guest address) and the stack, then let the default action run.
void CrashSignal(int sig, siginfo_t* info, void*) {
    g_ending = true;
    const uint64_t addr = (uint64_t)(uintptr_t)info->si_addr;
    Log("CRASH: senal %d, acceso %llX (guest %08llX); lr=%s r1=%08X", sig, (unsigned long long)addr,
        (unsigned long long)(addr - (uint64_t)(uintptr_t)g_base), SymbolName(g_ctx.lr), g_ctx.r[1]);
    LogUncheckedMmio(addr - (uint64_t)(uintptr_t)g_base);
    LogStack();
    LogGuestStack();
    signal(sig, SIG_DFL);
    raise(sig);
}

void InstallCrashHandlers() {
    struct sigaction sa {};
    sa.sa_sigaction = CrashSignal;
    sa.sa_flags = SA_SIGINFO | SA_RESETHAND;
    sigemptyset(&sa.sa_mask);
    for (int sig : {SIGSEGV, SIGBUS, SIGILL, SIGFPE})
        sigaction(sig, &sa, nullptr);
}
#else
// "module.dll+0x1234": no symbols, DbgHelp takes memory and locks that the crash may have left broken.
void LogHostAddress(const char* tag, const void* at) {
    HMODULE mod = nullptr;
    char path[MAX_PATH] = "?";
    if (GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCWSTR)at, &mod))
        GetModuleFileNameA(mod, path, MAX_PATH);
    const char* const name = std::strrchr(path, '\\');
    Log("%s%s+0x%llX", tag, name ? name + 1 : path, (unsigned long long)((const uint8_t*)at - (const uint8_t*)mod));
}

LONG WINAPI CrashFilter(EXCEPTION_POINTERS* info) {
    g_ending = true;
    plat::BlockShiftShortcuts(false);
    const auto* rec = info->ExceptionRecord;
    uint64_t guest = 0;
    if (rec->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && rec->NumberParameters >= 2)
        guest = rec->ExceptionInformation[1] - (uint64_t)g_base;
    LogHostAddress("CRASH: ", rec->ExceptionAddress);
    Log("CRASH: code %08lX at %p, access %llX (guest %08llX); lr=%s r1=%08X", rec->ExceptionCode,
        rec->ExceptionAddress, (unsigned long long)(rec->NumberParameters >= 2 ? rec->ExceptionInformation[1] : 0),
        (unsigned long long)guest, SymbolName(g_ctx.lr), g_ctx.r[1]);
    LogUncheckedMmio(guest);
    LogGuestStack();
    DWORD64 pcs[40] = {};
    SampleStack(*info->ContextRecord, pcs, 40);
    Log("CRASH: hilo %lu%s", GetCurrentThreadId(),
        GetCurrentThreadId() == g_game_tid.load(std::memory_order_relaxed) ? " (juego)"
        : GetCurrentThreadId() == dol_aurora_render_tid()                  ? " (grafico)"
                                                                           : "");
    for (int i = 0; i < 40 && pcs[i] != 0; ++i)
        LogHostAddress("  ", reinterpret_cast<const void*>(pcs[i]));
    return EXCEPTION_CONTINUE_SEARCH;
}

void InstallCrashHandlers() {
    SetUnhandledExceptionFilter(CrashFilter);
    AddVectoredExceptionHandler(1, [](EXCEPTION_POINTERS* info) -> LONG {
        if (info->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION)
            CrashFilter(info);
        return EXCEPTION_CONTINUE_SEARCH;
    });
}
#endif

// Players post their log, and their folder often has their name: it says "~".
void HideHome(char* text) {
#ifdef _WIN32
    static const char* const kVariable = "USERPROFILE";
#else
    static const char* const kVariable = "HOME";
#endif
    static const std::string home = std::getenv(kVariable) != nullptr ? std::getenv(kVariable) : "";
    if (home.size() < 4)
        return;
    while (char* const at = std::strstr(text, home.c_str())) {
        *at = '~';
        std::memmove(at + 1, at + home.size(), std::strlen(at + home.size()) + 1);
    }
}

}  // namespace

void Log(const char* fmt, ...) {
    char buf[2048];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    HideHome(buf);
    if (g_log) {
        g_log->Write(buf);
        if (g_ending)
            g_log->Flush();
    }
    std::fprintf(stderr, "%s\n", buf);
    plat::DebugOut(buf);
}

void CloseLog() {
    if (g_log)
        g_log->Close();
}

void Fatal(const char* fmt, ...) {
    char buf[2048];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    Log("FATAL: %s", buf);
    g_ending = true;
    if (!MemoryCardWait())  // a save of the last seconds may not be on the disk yet
        Log("tarjeta: la ultima partida no se ha podido guardar");
    // Tests: SH_NO_ERRORBOX=1, no box (it takes the focus and waits for a click); the log has the line.
    if (std::getenv("SH_NO_ERRORBOX") == nullptr)
        plat::ErrorBox("HeroesRecomp", buf);
    CloseLog();
    plat::ExitNow(1);
}

}  // namespace sh

using namespace sh;

static int RunGame();

// Aurora's static main library expects this symbol; the Windows entry point below is used.
static int RunGameImpl();
static std::filesystem::path g_start_dir;  // working folder at launch
// A path given on the command line: a relative one is from the folder it was typed in. (An absolute one replaces it.)
static std::filesystem::path PathArgument(const std::string& arg) { return g_start_dir / plat::PathFromUtf8(arg); }
bool sh::OpenAgain(const char* mark, const char* value) {
    std::error_code ec;
    std::filesystem::current_path(g_start_dir, ec);
    return plat::StartAnother(mark, value);
}
extern "C" void (*gx_aurora_log_sink)(const char* line);  // aurora_backend.cpp

static int RunGame() {
    {
        std::error_code ec;
        g_start_dir = std::filesystem::current_path(ec);
    }
    gx_aurora_log_sink = [](const char* line) { sh::Log("%s", line); };  // controller lines in the log
    // Files opened by a relative name (renderer_errors.log and the opt-in debug logs) land in the game's folder, whatever
    // folder a launcher, a shortcut or a terminal starts it in.
    {
        std::error_code ec;
        std::filesystem::current_path(plat::ExeDir(), ec);
    }
    try {
        const int result = RunGameImpl();
        CloseLog();
        return result;
    } catch (const std::exception& e) {
        Fatal("unhandled exception: %s", e.what());
    }
}

extern "C" int aurora_main(int argc, char** argv) {
#ifdef __linux__
    // Tests: SH_NO_CORE=1, no core dump on a crash. WSL collects them through a pipe whatever
    // RLIMIT_CORE says (%TEMP%\wsl-crashes, ~10 GB each, filled the disk); not dumpable = none made.
    if (std::getenv("SH_NO_CORE") != nullptr)
        prctl(PR_SET_DUMPABLE, 0, 0, 0, 0);
#endif
    plat::SetArgs(argc, argv);
    return RunGame();
}

// clear_cache_on_exit: the caches are still open while the game exits, so a hidden helper deletes
// them a moment after this process is gone.
void sh::ClearCachesOnExit() {
    static bool done = false;
    if (done || !g_settings.clear_cache_on_exit)
        return;
    done = true;
#ifndef _WIN32
    // POSIX: open files can be unlinked; the space is freed when this process closes them.
    const std::filesystem::path dir = plat::UserDataDir();
    std::error_code ec;
    for (const char* base : {"pipeline_cache.db", "dawn_cache.db"})
        for (const char* ext : {"", "-wal", "-shm"})
            std::filesystem::remove(dir / (std::string(base) + ext), ec);
#else
    const std::filesystem::path cache = plat::UserDataDir();  // RecompLauncher: {data}/cache/shaders
    if (cache.empty())
        return;
    const std::wstring dir = cache.wstring() + L"\\";
    std::wstring cmd = L"cmd.exe /c ping -n 3 127.0.0.1 >nul & del /f /q \"" + dir + L"pipeline_cache.db*\" \"" +
                       dir + L"dawn_cache.db*\"";
    STARTUPINFOW si{};
    si.cb = sizeof si;
    PROCESS_INFORMATION pi{};
    if (CreateProcessW(nullptr, cmd.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW | DETACHED_PROCESS, nullptr,
                       nullptr, &si, &pi)) {
        CloseHandle(pi.hThread);
        CloseHandle(pi.hProcess);
    }
#endif
}

#ifdef _WIN32
// Laptops with two graphics cards: the drivers of NVIDIA and AMD read these in the program and use the fast one.
extern "C" {
__declspec(dllexport) DWORD NvOptimusEnablement = 1;
__declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) { return RunGame(); }
#endif

extern "C" void sh_gpu_process_events();

#ifndef _WIN32
// Linux window identity: app id "sonicheroes" as the .desktop file's StartupWMClass (X11 WM_CLASS,
// Wayland xdg app_id) and the recomp's logo (icon.png in SonicHeroes.pak, the 256 px PNG of
// runtime/res/icon.ico) as the window icon. Windows takes its icon from app.rc.
static void LinuxWindowIdentity(AuroraBackendConfig& cfg) {
    SDL_SetHint(SDL_HINT_APP_ID, "sonicheroes");
    SDL_SetAppMetadata("HeroesRecomp", nullptr, "sonicheroes");
    static std::vector<uint8_t> icon;
    static uint32_t w = 0, h = 0;
    if (icon.empty() && !PakLoad("icon.png", icon, w, h)) {
        icon.clear();
        Log("icono: icon.png no esta en SonicHeroes.pak (ventana sin icono)");
    }
    if (!icon.empty() && icon.size() == size_t(w) * h * 4) {
        cfg.icon_rgba8 = icon.data();
        cfg.icon_width = w;
        cfg.icon_height = h;
    }
}
#endif

// --precompile: compile the bundled pipeline list and exit. RecompLauncher: caches in the game folder.
// Notas: docs/notas_codigo.md#main-precompile-and-launcher-paths
// Otherwise both are the per-user folder (plat::UserDataDir, HeroesRecomp), given to aurora so it never
// picks its own with SDL_GetPrefPath.
static void LauncherPaths(AuroraBackendConfig& cfg) {
    static std::string user, cache;
    std::filesystem::path data = plat::LauncherGameDir();
    if (data.empty())
        data = plat::UserDataDir();
    if (data.empty())
        return;
    auto utf8 = [](const std::filesystem::path& p) {
        const auto s = p.u8string();
        return std::string(s.begin(), s.end());
    };
    std::error_code ec;
    std::filesystem::create_directories(plat::UserDataDir(), ec);
    user = utf8(data);
    cache = utf8(plat::UserDataDir());
    cfg.user_path = user.c_str();
    cfg.cache_path = cache.c_str();
}

static int RunPrecompile() {
    SettingsLoad(ExeDir() / "SonicHeroes.ini");
    AuroraBackendConfig cfg{};
    cfg.app_name = plat::UserDataName();
    cfg.window_title = "HeroesRecomp";
    cfg.window_width = 640;
    cfg.window_height = 360;
    cfg.vsync = false;
    cfg.start_fullscreen = false;
    cfg.msaa = g_settings.msaa;  // same MSAA variants the game will ask for
    LauncherPaths(cfg);
#ifndef _WIN32
    static const std::string res_dir = plat::ResourceDir().string();  // the seed list (AppImage: inside)
    cfg.resources_path = res_dir.c_str();
#endif
#ifndef _WIN32
    LinuxWindowIdentity(cfg);
#endif
    char arg0[] = "SonicHeroes";
    char* argv[] = {arg0, nullptr};
    if (!dol_aurora_initialize(1, argv, &cfg)) {
        Log("precompile: no se pudo abrir el renderer");
        return 1;
    }
#ifdef _WIN32
    const HANDLE out = GetStdHandle(STD_OUTPUT_HANDLE);
#endif
    const auto t0 = std::chrono::steady_clock::now();
    uint32_t peak = 0, last_done = UINT32_MAX;
    for (;;) {
        sh_gpu_process_events();
        const uint32_t queued = PipelinesQueued();
        peak = (std::max)(peak, queued);
        const uint32_t done = peak - queued;
        if (done != last_done) {
            char line[48];
            const int n = std::snprintf(line, sizeof line, "%u %u\n", done, peak);
#ifdef _WIN32
            if (out != nullptr && out != INVALID_HANDLE_VALUE) {
                DWORD written = 0;
                WriteFile(out, line, (DWORD)n, &written, nullptr);
            }
#else
            if (write(STDOUT_FILENO, line, (size_t)n) < 0) {
            }
#endif
            last_done = done;
        }
        const double secs = std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count();
        if (queued == 0 || secs > 300.0)
            break;
        plat::SleepMs(15);
    }
    Log("precompile: %u pipelines en %.1f s", peak,
        std::chrono::duration<double>(std::chrono::steady_clock::now() - t0).count());
    dol_aurora_shutdown();
#ifndef _WIN32
    // Static wgpu objects (a sampler) released by the exit handlers drop the last Dawn GL device
    // after Mesa has torn down EGL: SIGSEGV (status 139). Everything is saved: skip them.
    CloseLog();
    std::_Exit(0);
#endif
    return 0;
}

static int RunGameImpl() {
    const auto exe_dir = ExeDir();
    const std::vector<std::string>& args = plat::Args();
    if (std::find(args.begin() + (args.empty() ? 0 : 1), args.end(), "--precompile") != args.end()) {
        g_log = LogFile::Open(exe_dir / "precompile.log");
        return RunPrecompile();
    }
    // The one before is kept: whoever reports a frozen game has usually opened it again since.
    plat::MoveOver(exe_dir / "SonicHeroes.log", exe_dir / "SonicHeroes.previous.log");
    g_log = LogFile::Open(exe_dir / "SonicHeroes.log");
    InstallCrashHandlers();
    RunBackground("precarga del programa", plat::PreloadProgram);
    std::signal(SIGABRT, OnAbort);
    std::set_terminate(OnTerminate);
    StartHangWatchdog();
#ifdef _WIN32
    StartSampler();
#endif
#ifdef SH_PGO_GEN
    // Instrumented build (SH_PGO_GEN): SH_PGO_DUMP=secs writes the profile then (LLVM_PROFILE_FILE);
    // test runs end by being killed, before the runtime would write it at exit.
    if (const char* e = std::getenv("SH_PGO_DUMP")) {
        const double secs = std::atof(e);
        std::thread([secs] {
            std::this_thread::sleep_for(std::chrono::milliseconds(int(secs * 1000)));
            __llvm_profile_write_file();
        }).detach();
    }
#endif

    std::filesystem::path game = exe_dir / "game";
    bool show_launcher = false;  // --launcher: preview the launcher art
    bool update_preview = false;  // --update-preview: the update window alone
    // --disc <image>: the player's disc image. Not installed yet: the setup window opens with it
    // and exports it at once, then the game starts. Installed: ignored (game/ is already there).
    std::filesystem::path disc;
    for (size_t i = 1; i < args.size(); i++) {
        const std::string& a = args[i];
        if (a == "--launcher" || a == "--LAUNCHER")
            show_launcher = true;
        else if (a == "--update-preview")
            update_preview = true;
        else if (a == "--disc" && i + 1 < args.size()) {
            disc = PathArgument(args[++i]);  // RecompLauncher Easy Setup: {input:game}
        } else if (a.size() >= 2 && a[0] == '-' && a[1] == '-') {
            // other --flags take a value
            if (i + 1 < args.size() && !args[i + 1].empty() && args[i + 1][0] != '-')
                i++;
        } else
            game = PathArgument(a);
    }
    SettingsLoad(exe_dir / "SonicHeroes.ini");
    if (update_preview) {
        UpdatePreview();
        return 0;
    }
    if (UpdateCheck(exe_dir))  // updating: this process closes, the update starts the new one
        return 0;
    if (show_launcher || !std::filesystem::exists(game / "sys" / "main.dol")) {
        if (!RunInstaller(game, show_launcher ? std::filesystem::path() : disc) &&
            !std::filesystem::exists(game / "sys" / "main.dol"))
            return 0;
    }
#ifdef SH_DEBUG_TOOLS
    if (!DebugStart())  // debugHeroes: team and stage
        return 0;
#endif

    std::vector<uint8_t> dol;
    if (!ReadFileBytes(game / "sys" / "main.dol", &dol))
        Fatal("Can't read main.dol");
    if (dol.size() != PPC_CONFIG_DOL_SIZE || Fnv1a(dol) != PPC_CONFIG_DOL_HASH)
        Fatal("game/sys/main.dol doesn't match the executable this build was recompiled from.");

    if (!MemoryInit())
        Fatal("Can't reserve guest memory");
    MachineInit();
    FuncTableInit();
    CoopInit();
    ThreadsInit();
    if (!LoadDol(dol))
        Fatal("main.dol is malformed");
    if (!DvdPrepare(game, exe_dir / "mods", g_settings.mods))
        Fatal("Can't read game/sys/fst.bin");
    if (!SetupBoot(game))
        Fatal("game/sys is incomplete");
    if (!DvdInit(game))
        Fatal("Can't map the disc file system");

    // clear_cache_on_exit (ini): the shader / pipeline caches in %APPDATA%\HeroesRecomp are deleted
    // when the game closes, and at start too (in case it was killed), so every run is a first run.
    if (g_settings.clear_cache_on_exit) {
        if (const std::filesystem::path dir = plat::UserDataDir(); !dir.empty()) {
            std::error_code ec;
            for (const char* base : {"pipeline_cache.db", "dawn_cache.db"})
                for (const char* ext : {"", "-wal", "-shm"})
                    std::filesystem::remove(dir / (std::string(base) + ext), ec);
        }
        std::atexit(ClearCachesOnExit);
        Log("caches: se borran al cerrar (clear_cache_on_exit)");
    }
    AuroraBackendConfig cfg{};
    cfg.app_name = plat::UserDataName();
    cfg.window_title = "HeroesRecomp";
    cfg.window_width = g_settings.window_width;
    cfg.window_height = g_settings.window_height;
    // The game paces itself on the emulated 60 Hz retrace. A blocking host vsync inside the frame
    // halves the frame rate, so the swap chain uses a non-blocking tear-free mode (mailbox)
    // unless the user forces classic vsync.
    cfg.vsync = g_settings.vsync == 0;
    aurora_vsync_mode_init(g_settings.vsync);
    cfg.start_fullscreen = g_settings.fullscreen;
    // Play pressed in RecompLauncher's Big Picture mode (a controller, the couch): full screen for
    // this run; the ini keeps the player's own choice.
    if (const char* mode = std::getenv("RECOMPLAUNCHER_MODE"); mode != nullptr && std::strcmp(mode, "bigpicture") == 0)
        cfg.start_fullscreen = true;
    cfg.msaa = g_settings.msaa;
    cfg.backend = RendererToStart();
    LauncherPaths(cfg);
#ifndef _WIN32
    static const std::string res_dir = plat::ResourceDir().string();  // AppImage: inside the image
    cfg.resources_path = res_dir.c_str();
#endif
    cfg.force_untextured = plat::HasEnv("SH_UNTEXTURED");
    cfg.graphics_logging = plat::HasEnv("SH_GFX_LOG");
#ifndef _WIN32
    LinuxWindowIdentity(cfg);
    EnsureLinuxShortcuts();
#endif
    char arg0[] = "SonicHeroes";
    char* argv[] = {arg0, nullptr};
    PerfDropsInit();  // before the renderer: the GPU timestamps are a device feature
    if (!dol_aurora_initialize(1, argv, &cfg))
        Fatal("The graphics card could not be started, neither with Direct3D nor with Vulkan.\n"
              "Update its driver and start the game again. Details in renderer_errors.log.");
    SDL_AddEventWatch([](void*, SDL_Event* event) {
        if (event->type == SDL_EVENT_WINDOW_FOCUS_GAINED || event->type == SDL_EVENT_WINDOW_FOCUS_LOST) {
            g_window_focused = event->type == SDL_EVENT_WINDOW_FOCUS_GAINED;
            plat::BlockShiftShortcuts(g_window_focused);
        }
        return true;
    }, nullptr);
    g_window_focused = SDL_GetKeyboardFocus() != nullptr;
    plat::BlockShiftShortcuts(g_window_focused);
    {
        static const char* const kNames[] = {"auto", "d3d11", "d3d12", "metal", "vulkan", "opengl", "opengles", "webgpu", "null"};
        const int b = aurora_get_backend();
        Log("renderer: %s (pedido %s)", b >= 0 && b < 9 ? kNames[b] : "?", kNames[g_settings.renderer & 7]);
        Log("gpu: %s", aurora_get_gpu_info());  // for bug reports (issue #4: driver-specific artifacts)
    }
    ReplacementsInit();
    ModsMenuInit(exe_dir / "mods");
    if (g_settings.mods) {
        ModsLoadTextures(exe_dir / "mods");
        ModsLoadCheats(exe_dir / "mods", dol);
    }
    std::vector<uint8_t>().swap(dol);
    ButtonIconsInit();
    SettingsApplyRenderer();  // after the mods: the PC Settings art picks its HD title by them
    dol_platform_set_guest_address_resolver(ResolveGuest, nullptr);
    dol_platform_pad_init();

    // SH_CARD=<file>: another memory card image (tests: an empty card shows the format dialogs).
    const char* card = std::getenv("SH_CARD");
    const bool custom_card = card != nullptr && *card;
    const std::filesystem::path card_path = custom_card ? std::filesystem::path(card) : ExeDir() / "saves" / "MemoryCardA.raw";
    // Saves from Dolphin: import/ always; Dolphin's own folders only for the default card (SH_DOLPHIN_DIR: tests).
    ImportDolphinSaves(card_path, !custom_card);
    card_file::SetPath(card_path);
    DevicesInit();
    sh::anim::PrepareWall();  // after DspInit, before the game thread starts
    Log("booting %08X", PPC_CONFIG_ENTRY);
    // Threaded GX (default): the game runs on its own thread and only queues GX FIFO bytes;
    // this thread (window/WebGPU owner) parses, renders and presents in parallel.
    // SH_GX_SINGLE_THREAD=1 keeps the old single-thread path.
    if (!plat::HasEnv("SH_GX_SINGLE_THREAD")) {
        dol_aurora_set_retrace_source([] { return LastRetraceSteadyNs(); });
        dol_aurora_set_game_events(ServeInterrupts);
        dol_aurora_set_present_callback([] {
            PerfPresent();
            const auto t = std::chrono::steady_clock::now();
            SettingsUpdateFrame();
            PerfMenuMs(std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t).count());
        });
        plat::SetThreadName("render");
        StartProfiler("render");  // this thread renders from here on
        dol_aurora_run_threaded(
            [](void*) -> int {
                ThreadsInit();  // this thread becomes the guest's fiber host
                plat::SetThreadName("game");
                StartProfiler();
                try {
                    CallGuest(g_ctx, PPC_CONFIG_ENTRY);
                } catch (const std::exception& e) {
                    Fatal("unhandled exception: %s", e.what());
                }
                return 0;
            },
            nullptr, 16u << 20);
    } else {
        StartProfiler();
        CallGuest(g_ctx, PPC_CONFIG_ENTRY);
    }
    Log("entry point returned");
    plat::BlockShiftShortcuts(false);
    dol_aurora_shutdown();
    return 0;
}
