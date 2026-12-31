// CPU-side machine state: timebase, decrementer, SPRs, MSR, exception delivery, indirect calls.
#include <thread>
#include "runtime.h"

#include "ppc_symbols.h"
namespace gxruntime::gxcore { extern std::uint64_t g_total_draws, g_total_vertices; extern bool g_hud_widescreen; extern float g_hud_area; extern bool g_stage_active; extern bool g_hud_force_4x3; extern bool g_hud_sprite_wide, g_split_screen; }

#include "platform.h"

#include <aurora/gfx.h>

#include <algorithm>
#include <atomic>
#include <cfloat>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

PpcIrqFlag g_ppc_irq_pending;
uint32_t g_rel_sec[64][32];

namespace sh {

PPCContext g_ctx;

namespace {
uint64_t g_qpc_freq = 1, g_qpc_start = 0;
int64_t g_tb_offset = 0;
bool g_dec_armed = false;
uint64_t g_dec_deadline = 0;
uint32_t g_spr[1024];

std::vector<PPCFunc*> g_func_table;
uint32_t g_func_base = 0;
std::unordered_map<uint32_t, PPCFunc*> g_func_extra;

struct ActiveRel {
    uint32_t header;
    uint32_t text_base;
    const PPCRelModule* module;
    uint32_t count;
    bool stale = false;  // unlinked, but its code still sits in guest memory
};
std::vector<ActiveRel> g_active_rels;
// Only the game's thread changes the list (and reads it without this in LookupRel); the PC menu, on the render
// thread, asks which modules are loaded.
std::mutex g_active_rels_lock;

// Native replacements of REL functions reached only through indirect calls (vtables), by their
// recompiled address (0x9000xxxx): no recompiler [wrap] needed. Set at init, before the game runs.
struct RelOverride {
    uint32_t vaddr;
    PPCFunc* func;
};
RelOverride g_rel_overrides[4];
int g_rel_override_count = 0;

PPCFunc* LookupRel(uint32_t address) {
    // Linked modules first; unlinked ones stay callable until overwritten (as on hardware,
    // where late callbacks into an unlinked module still run its code).
    for (int pass = 0; pass < 2; pass++)
    for (const ActiveRel& r : g_active_rels) {
        if (r.stale != (pass == 1))
            continue;
        if (address < r.text_base || address >= r.text_base + r.module->text_size)
            continue;
        const uint32_t v = r.module->text_vaddr + (address - r.text_base);
        const PPCFuncMapping* lo = r.module->funcs;
        const PPCFuncMapping* hi = lo + r.count;
        while (lo < hi) {
            const PPCFuncMapping* mid = lo + (hi - lo) / 2;
            if (mid->address < v)
                lo = mid + 1;
            else
                hi = mid;
        }
        if (lo == r.module->funcs + r.count || lo->address != v)
            return nullptr;
        for (int i = 0; i < g_rel_override_count; i++)
            if (g_rel_overrides[i].vaddr == v)
                return g_rel_overrides[i].func;
        return lo->func;
    }
    return nullptr;
}

void TimerThread(void*) {
    plat::RaiseThreadPriority();  // interrupts are late when it is
    plat::TimerResolution1ms();
    for (;;) {
        plat::SleepMs(1);
        g_ppc_irq_pending.raise();
    }
}
}  // namespace

uint64_t HostTicksToTimebase(uint64_t host_ticks) {
    const uint64_t f = g_qpc_freq;
    return (host_ticks / f) * kTimebaseHz + ((host_ticks % f) * kTimebaseHz) / f;
}

uint64_t TimebaseNow() {
    return HostTicksToTimebase(plat::Ticks() - g_qpc_start) + g_tb_offset;
}

void RaiseIrq() { g_ppc_irq_pending.raise(); }

// Wakes the guest idle wait early (another host thread made an interrupt pending, e.g. the render
// thread finishing a GX fence) instead of letting it sleep until its timer.
void WakeIdle() {
    RaiseIrq();
    plat::IdleWake();
}

void MachineInit() {
    g_qpc_freq = plat::TickFreq();
    g_qpc_start = plat::Ticks();
    std::memset(&g_ctx, 0, sizeof(g_ctx));
    std::memset(g_spr, 0, sizeof(g_spr));
    g_spr[287] = 0x00083214u;  // PVR: Gekko
    g_ctx.msr = 0x00002032u;   // FP, IR, DR
    plat::StartThread("timer", TimerThread, nullptr);
}

void SetRelOverride(uint32_t vaddr, PPCFunc* func) {
    if (g_rel_override_count < 4)
        g_rel_overrides[g_rel_override_count++] = {vaddr, func};
}

void FuncTableInit() {
    uint32_t lo = 0xFFFFFFFFu, hi = 0;
    for (const PPCFuncMapping* m = g_ppc_func_mappings; m->func; m++) {
        lo = m->address < lo ? m->address : lo;
        hi = m->address > hi ? m->address : hi;
    }
    g_func_base = lo;
    g_func_table.assign((hi - lo) / 4 + 1, nullptr);
    for (const PPCFuncMapping* m = g_ppc_func_mappings; m->func; m++)
        g_func_table[(m->address - lo) / 4] = m->func;
}

void RegisterNativeFunc(uint32_t address, PPCFunc* func) { g_func_extra[address] = func; }

PPCFunc* LookupFunc(uint32_t address) {
    const uint32_t idx = (address - g_func_base) / 4;
    if (!(address & 3) && address >= g_func_base && idx < g_func_table.size() && g_func_table[idx])
        return g_func_table[idx];
    if (PPCFunc* f = LookupRel(address))
        return f;
    auto it = g_func_extra.find(address);
    return it == g_func_extra.end() ? nullptr : it->second;
}

const char* SymbolName(uint32_t address) {
    static thread_local char buf[64];
    const PPCSymbolName* best = nullptr;
    for (const PPCSymbolName* s = g_ppc_symbol_names; s->name; s++) {
        if (address >= s->address && address < s->end) {
            best = s;
            break;
        }
    }
    if (!best) {
        std::snprintf(buf, sizeof(buf), "%08X", address);
        return buf;
    }
    std::snprintf(buf, sizeof(buf), "%s+0x%X", best->name, address - best->address);
    return buf;
}

namespace {
// A .rel module as it is in memory: its header and its table of sections.
struct RelHeader {
    uint32_t address;

    game::Value<uint32_t> id() const { return {address}; }
    game::Value<uint32_t> num_sections() const { return {address + 0xCu}; }
    game::Value<uint32_t> sections() const { return {address + 0x10u}; }  // offset from the header, or address
};
struct RelSection {
    static constexpr uint32_t kSize = 8u, kIsCode = 1u;
    uint32_t address;

    game::Value<uint32_t> place() const { return {address}; }  // offset or address, and kIsCode; 0 if not in the file
    game::Value<uint32_t> size() const { return {address + 4u}; }
};
}  // namespace

void RelLinked(uint32_t header, uint32_t bss) {
    const RelHeader rel{header};
    const uint32_t id = rel.id();
    const uint32_t nsec = rel.num_sections();
    uint32_t secinfo = rel.sections();
    if (secinfo < kGuestRamStart)
        secinfo += header;
    if (id >= 64 || nsec > 32) {
        Log("OSLink: bad module %08X (id %u)", header, id);
        return;
    }
    uint32_t sizes[32] = {};
    for (uint32_t i = 0; i < nsec; i++) {
        const RelSection section{secinfo + i * RelSection::kSize};
        uint32_t off = section.place() & ~RelSection::kIsCode;
        const uint32_t size = section.size();
        sizes[i] = size;
        if (off)
            g_rel_sec[id][i] = off >= kGuestRamStart ? off : header + off;
        else if (size)
            g_rel_sec[id][i] = bss;
        else
            g_rel_sec[id][i] = 0;
    }
    for (const PPCRelModule* m = g_ppc_rel_modules; m->funcs; m++) {
        if (m->id != id || m->text_section >= nsec || sizes[m->text_section] != m->text_size)
            continue;
        uint32_t count = 0;
        while (m->funcs[count].func)
            count++;
        const uint32_t text = g_rel_sec[id][m->text_section];
        {
            std::lock_guard lock(g_active_rels_lock);
            std::erase_if(g_active_rels, [&](const ActiveRel& r) { return r.header == header || r.module->id == id; });
            std::erase_if(g_active_rels, [&](const ActiveRel& r) {
                return r.header == header ||
                       (r.stale && r.text_base < text + m->text_size && text < r.text_base + r.module->text_size);
            });
            g_active_rels.push_back({header, text, m, count});
        }
        Log("OSLink: %s (id %u) code at %08X, bss %08X", m->name, id, g_rel_sec[id][m->text_section], bss);
        PerfRel("link", m->name);
        ApplyHudMode();
        ApplyRingLod();
        ApplyFrameRate();
        return;
    }
    Fatal("OSLink: module id %u (code size %X) was not recompiled", id, sizes[2]);
}

void RelUnlinked(uint32_t header) {
    {
        std::lock_guard lock(g_active_rels_lock);
        for (ActiveRel& r : g_active_rels)
            if (r.header == header && !r.stale) {
                r.stale = true;
                Log("OSUnlink: %s", r.module->name);
                PerfRel("unlink", r.module->name);
            }
    }
    ApplyHudMode();
    ApplyFrameRate();
}

// A level is running while one of the stageNND modules is linked; menus, team select, videos and
// the title only use the DOL, advertiseD and movieD.
bool StageLoaded() {
    std::lock_guard lock(g_active_rels_lock);
    for (const ActiveRel& r : g_active_rels)
        if (!r.stale && std::strncmp(r.module->name, "stage", 5) == 0)
            return true;
    return false;
}

// A level, or its loading screen: the game shows it as soon as it asks for the module, and a slow disk (or the
// antivirus scan) can take seconds to give it.
bool StageOrLoading() {
    if (StageLoaded())
        return true;
    const game::ModeSwitch settings = game::mode_switch();
    return IsGuestRam(settings.address, 0x3Cu) && settings.mode() == game::Mode::Stage &&
           game::action().state() == game::ActionState::Loading;
}

bool StagePlaying() {
    return StageLoaded() && game::action().state() == game::ActionState::Playing &&
           game::action().pause_allowed() != 0u;
}

bool RelLoaded(const char* name) {
    std::lock_guard lock(g_active_rels_lock);
    for (const ActiveRel& r : g_active_rels)
        if (!r.stale && std::strcmp(r.module->name, name) == 0)
            return true;
    return false;
}

bool MovieLoaded() {
    std::lock_guard lock(g_active_rels_lock);
    for (const ActiveRel& r : g_active_rels)
        if (!r.stale && std::strncmp(r.module->name, "movie", 5) == 0)
            return true;
    return false;
}

// HUD at the window edges (16:9) only inside levels: menus draw their layouts with the same
// flat-plane HUD technique and would be pulled apart.
void ApplyHudMode() {
    gxruntime::gxcore::g_stage_active = StageOrLoading();
    ApplyFrameRate();
    // Goal sequence and results screen: the whole layout stays 4:3, centred, so its panels never split towards
    // the window edges.
    const game::ModeSwitch settings = game::mode_switch();
    const game::ActionState state = game::action().state();
    bool results = settings.address != 0u && settings.mode() == game::Mode::Stage &&
                   state >= game::ActionState::Goal && state <= game::ActionState::ResultsEnd;
#ifdef SH_DEBUG_TOOLS
    static const bool s_frozen = std::getenv("SH_DBG_FREEZE") != nullptr;  // cheats.cpp: ResultsEnd is the stage there
    results &= !s_frozen;
#endif
    // Two players: the HUD is built for two halves and falls apart when anchored to the window edges. Each player's
    // follows the HUD mode inside its half (kTagPlayerHud); the rest stays plain 4:3, except the loading screen.
    const bool split = sh::IsGuestRam(settings.address, 0x20u) && settings.two_players() != 0u;
    gxruntime::gxcore::g_split_screen = split && gxruntime::gxcore::g_stage_active;
    gxruntime::gxcore::g_hud_widescreen =
        g_settings.hud_layout != 0 && gxruntime::gxcore::g_stage_active && !results && !split;
    constexpr float kHudAreas[] = {4.f / 3.f, 1.6f, 0.f};  // by HUD layout: 4:3, 16:10, the whole window
    gxruntime::gxcore::g_hud_area = kHudAreas[g_settings.hud_layout];
    gxruntime::gxcore::g_hud_force_4x3 = results || (split && gxruntime::gxcore::g_stage_active);
    // The HUD's own sprites (tagged, wrap_fn_8016E840: chain score popups still up or ending during
    // the goal sequence) keep the window-edge layout there; only split screen takes it from them.
    gxruntime::gxcore::g_hud_sprite_wide =
        g_settings.hud_layout != 0 && gxruntime::gxcore::g_stage_active && !split;
}

// stage00D.rel (stage 1, the grey test level) was linked against an older main.dol: its calls into the
// DOL land mid-function (12319 calls the recompiler could not resolve; the other RELs have none), so it
// cannot run. `name`: the module ("stage00D") or its entry in the game's table of stages ("stage00").
bool RelBuiltForOtherDol(const char* name) {
    return std::strncmp(name, "stage00", 7) == 0 && (name[7] == '\0' || std::strcmp(name + 7, "D") == 0);
}

// Rings (TObjRing::Disp and the set-ring groups' Disp, in every stage REL) draw OBJ_RINGL.DFF, a
// low-poly ring, instead of OBJ_RING.DFF when Distance2P2P(ring, eye) > ringLargeRange, a float
// constant (22500.0 = 150 units squared) in the REL's .rodata that only those two Disp functions
// read. Nitpick nitpick_ring_lod: the constant becomes FLT_MAX so the full model is always picked;
// off writes the game's value back. The recompiled code loads it from guest memory every frame.
void ApplyRingLod() {
    // As bits, to compare them exactly.
    constexpr uint32_t kGameRange = std::bit_cast<uint32_t>(22500.0f);
    constexpr uint32_t kNoLod = std::bit_cast<uint32_t>(FLT_MAX);  // no finite distance is larger
    constexpr uint32_t kInMostStages = 0x1E0u, kInStage13 = 0x1F0u, kInStage40 = 0x1DCu;  // where it is in .rodata
    std::lock_guard lock(g_active_rels_lock);
    for (const ActiveRel& r : g_active_rels) {
        if (r.stale || std::strncmp(r.module->name, "stage", 5) != 0)
            continue;
        const char* n = r.module->name;
        uint32_t off = kInMostStages;
        if (std::strcmp(n, "stage13D") == 0)
            off = kInStage13;
        else if (std::strcmp(n, "stage40D") == 0)
            off = kInStage40;
        else if (RelBuiltForOtherDol(n))
            continue;
        const uint32_t rodata = g_rel_sec[r.module->id][game::kConstants];
        if (rodata == 0)
            continue;
        const uint32_t cur = Read32(rodata + off);
        if (cur != kGameRange && cur != kNoLod) {
            Log("ring LOD: %s .rodata+%X = %08X, not the expected range; left alone", n, off, cur);
            continue;
        }
        const uint32_t want = g_settings.nitpick_ring_lod ? kNoLod : kGameRange;
        if (cur != want) {
            Write32(rodata + off, want);
            Log("ring LOD: %s %s (%08X)", n, g_settings.nitpick_ring_lod ? "full model always" : "game distance", rodata + off);
        }
    }
}

void CallGuest(PPCContext& ctx, uint32_t address) { ppc_call_indirect(ctx, g_base, address); }

uint32_t g_exc_count[16];

void DeliverException(PPCContext& ctx, uint32_t exc, uint32_t resume_pc) {
    g_exc_count[exc & 15]++;
    const game::OsContext context{game::current_context() | kGuestRamStart};
    for (int i = 0; i < 32; i++)
        context.r(i) = ctx.r[i];
    context.cr() = ctx.get_cr();
    context.lr() = ctx.lr;
    context.ctr() = ctx.ctr;
    context.xer() = ctx.get_xer();
    context.srr0() = resume_pc;
    context.srr1() = ctx.msr;
    for (int i = 0; i < 8; i++)
        context.gqr(i) = ctx.gqr[i];
    context.state() = context.state() | context.kSavedByException;

    const PPCContext saved = ctx;
    DeliveryFrame frame;
    frame.guest_context = context.address;
    BindContextToCurrentFiber(context.address);
    PushDelivery(&frame);

    ctx.srr0 = resume_pc;
    ctx.srr1 = ctx.msr;
    ctx.msr &= ~game::kMsrInterruptsOn;
    ctx.r[3] = exc;
    ctx.r[4] = context.address;
    const uint32_t handler = game::exception_handler(exc);
    if (setjmp(frame.jb) == 0) {
        if (handler)
            CallGuest(ctx, handler);
        else
            Log("exception %u with no handler", exc);
    }
    PopDelivery(&frame);

    // Return from interrupt: registers come back from the guest context (the OS may have edited
    // them); FPRs/paired singles from the host snapshot.
    ctx = saved;
    for (int i = 0; i < 32; i++)
        ctx.r[i] = context.r(i);
    const uint32_t cr = context.cr();
    for (int i = 0; i < 8; i++)
        ctx.set_crf(i, cr);
    ctx.lr = context.lr();
    ctx.ctr = context.ctr();
    ctx.set_xer(context.xer());
    for (int i = 0; i < 8; i++)
        ctx.gqr[i] = context.gqr(i);
    ctx.msr = context.srr1();
    context.state() = context.state() & ~context.kSavedByException;
    const uint32_t srr0 = context.srr0();
    if (srr0 != resume_pc)
        Log("interrupt return to %08X instead of %08X (ignored)", srr0, resume_pc);
}

}  // namespace sh

using namespace sh;

namespace sh { extern uint32_t g_exc_count[16]; std::string DebugIrqState(); }
extern uint32_t g_present_count;
static uint64_t g_idle_tb = 0;
static std::atomic<uint64_t> g_idle_total_tb{0};  // never reset: perf.log idle share of a long frame
double sh::GuestIdleSeconds() { return (double)g_idle_total_tb.load(std::memory_order_relaxed) / (double)kTimebaseHz; }
namespace {
// Who called whom where a thread went to sleep, from the last one, for the logs.
std::string CallersOf(game::OsThread thread, int depth) {
    constexpr uint32_t kStackPointer = 1u;  // r1
    std::string chain;
    game::StackFrame frame{thread.context().r(kStackPointer)};
    for (int k = 0; k < depth && IsGuestRam(frame.address); k++) {
        const game::StackFrame caller{frame.caller()};
        if (!caller.address || !IsGuestRam(caller.address))
            break;
        chain += " <- ";
        chain += SymbolName(caller.return_address());
        frame = caller;
    }
    return chain;
}

// The settings of the game's frame swap (fn_801ABE94): with bit 0 it waits a 2nd retrace, 30 fps.
constexpr game::Value<uint32_t> frame_swap_settings() { return {0x8042CA3Cu}; }
constexpr int kMostThreads = 32;                 // listed in the logs
constexpr uint32_t kSelectThreadSize = 0x228u;   // SelectThread: the OS idle loop is in it
}  // namespace

void ppc_interrupt_check(PPCContext& ctx, uint8_t*, uint32_t resume_pc) {
    // Cleared with a full barrier before the interrupt state is read: a plain store could land after
    // those reads and wipe a RaiseIrq made in between (the interrupt waited for the next timer tick).
    g_ppc_irq_pending.take();
    PollPeAsync();
    const uint64_t now = TimebaseNow();
    {
        static uint64_t next_sample = 0;
        static bool trace = std::getenv("SH_TRACE_PC") != nullptr;
        if (trace && now >= next_sample) {
            next_sample = now + kTimebaseHz;
            const std::string pc = SymbolName(resume_pc);
            const uint32_t fr_ptr = frame_swap_settings();
            const uint32_t fr_mode = IsGuestRam(fr_ptr) ? Read32(fr_ptr) : 0xFFFFFFFFu;
            static uint64_t last_draws = 0, last_verts = 0;
            static uint32_t last_presents = 0;
            const uint64_t td = gxruntime::gxcore::g_total_draws, tv = gxruntime::gxcore::g_total_vertices;
            const uint32_t np = g_present_count - last_presents ? g_present_count - last_presents : 1;
            static uint32_t last_retrace = 0;
            const uint32_t retrace = game::retrace_count();
            Log("pc~%s lr=%s msr=%08X exc4=%u exc8=%u presents=%u retraces/s=%u draws=%u idle=%u%% frmode=%08X "
                "perframe d=%llu v=%llu %s",
                pc.c_str(), SymbolName(ctx.lr), ctx.msr, g_exc_count[4], g_exc_count[8], g_present_count,
                retrace - last_retrace, aurora_get_stats().drawCallCount, (unsigned)(g_idle_tb * 100 / kTimebaseHz), fr_mode,
                (unsigned long long)((td - last_draws) / np), (unsigned long long)((tv - last_verts) / np),
                DebugIrqState().c_str());
            last_draws = td;
            last_verts = tv;
            last_presents = g_present_count;
            last_retrace = retrace;
            g_idle_tb = 0;
            static unsigned n = 0;
            if (++n % 5 == 0) {
                game::OsThread t{game::first_thread()};
                for (int i = 0; t.address && i < kMostThreads; i++) {
                    const uint16_t state = t.state();
                    const std::string chain = CallersOf(t, 10);
                    Log("  thread %08X state=%u susp=%d prio=%d queue=%08X%s", t.address, state, (int)t.suspended(),
                        (int)t.priority(), uint32_t(t.queue()), chain.c_str());
                    t = {t.next()};
                }
            }
        }
    }
    DevicesUpdate(now);
    if (!(ctx.msr & game::kMsrInterruptsOn))
        return;
    bool delivered = true;
    if (ExternalInterruptPending()) {
        DeliverException(ctx, game::kExternalInterrupt, resume_pc);
    } else if (g_dec_armed && now >= g_dec_deadline) {
        g_dec_armed = false;
        DeliverException(ctx, game::kDecrementer, resume_pc);
    } else {
        delivered = false;
    }
    // Once one is delivered a thread may have work: the OS idle loop looks before it sleeps here.
    if (delivered || ExternalInterruptPending() || (g_dec_armed && TimebaseNow() >= g_dec_deadline) ||
        TimebaseNow() >= NextDeviceDeadline()) {  // an AI block held back above starts at once
        RaiseIrq();
        return;
    }
    // The OS idle loop (no runnable thread): sleep until the next device or decrementer event
    // instead of spinning.
    if (resume_pc - SH_SYM_SelectThread < kSelectThreadSize) {
        if (PerfStallCheck()) {
            // perf.log: no guest frame for 30 ms and every guest thread asleep: who waits on what.
            game::OsThread th{game::first_thread()};
            for (int i = 0; th.address && i < kMostThreads; i++) {
                const std::string chain = CallersOf(th, 8);
                char line[1024];
                std::snprintf(line, sizeof line, "espera: hilo %08X estado %u prio %d cola %08X%s", th.address,
                              unsigned(th.state()), (int)th.priority(), uint32_t(th.queue()), chain.c_str());
                PerfText(line);
                th = {th.next()};
            }
        }
        const uint64_t t = TimebaseNow();
        uint64_t deadline = NextDeviceDeadline();
        if (g_dec_armed && g_dec_deadline < deadline)
            deadline = g_dec_deadline;
        if (deadline > t + kTimebaseHz / 5000) {  // more than 0.2 ms away
            const uint64_t wait_tb = std::min<uint64_t>(deadline - t, kTimebaseHz / 500);  // cap 2 ms
            plat::IdleWait(wait_tb * 1000000000ull / kTimebaseHz);
            const uint64_t slept = TimebaseNow() - t;
            g_idle_tb += slept;
            g_idle_total_tb.fetch_add(slept, std::memory_order_relaxed);
        } else {
            // the next event is close: give the CPU to the render thread meanwhile (few-core CPUs)
            std::this_thread::yield();
        }
        RaiseIrq();
    } else if (uint32_t(ctx.lr) - SH_SYM_SelectThread < kSelectThreadSize) {
        RaiseIrq();  // about to enter the idle loop, which would spin until the next timer tick
    }
}

// The game thread spins on GPU progress (RenderWare's draw-sync token check, fn_801B2894): sleep
// until the render thread completes a fence (GpuFenceDone -> WakeIdle) instead, at most 0.25 ms and
// never past the next device / decrementer event. Spinning took ~25% of the game thread in levels and
// competed with the render thread on CPUs with few cores. SH_GPU_SPIN=1: spin as before.
void sh::IdleForGpu() {
    static const bool spin = std::getenv("SH_GPU_SPIN") != nullptr;
    if (spin)
        return;
    const uint64_t t = TimebaseNow();
    uint64_t deadline = NextDeviceDeadline();
    if (g_dec_armed && g_dec_deadline < deadline)
        deadline = g_dec_deadline;
    if (deadline <= t + kTimebaseHz / 20000)  // under 50 us away: just go on
        return;
    const uint64_t wait_tb = std::min<uint64_t>(deadline - t, kTimebaseHz / 4000);
    plat::IdleWait(wait_tb * 1000000000ull / kTimebaseHz);
    const uint64_t slept = TimebaseNow() - t;
    g_idle_tb += slept;
    g_idle_total_tb.fetch_add(slept, std::memory_order_relaxed);
    RaiseIrq();  // the caller's loop runs ppc_interrupt_check: PE token, devices
}

// The end of a frame waits inside the renderer until there is room for one more (gx_thread_present). Asleep there the
// game made no sound: with a slow graphics card, for most of the frame.
int sh::ServeInterrupts() {
    constexpr int kMost = 64;  // a block of sound takes two, and 8 can be owed (DspUpdate)
    for (int i = 0; i < kMost; ++i) {
        ppc_interrupt_check(g_ctx, g_base, uint32_t(g_ctx.lr));
        if (!g_ppc_irq_pending)
            break;
    }
    constexpr uint64_t kShortestUs = 100, kLongestUs = 1000;  // the disc's thread can finish a read meanwhile
    const uint64_t now = TimebaseNow(), next = std::min(NextDeviceDeadline(), g_dec_armed ? g_dec_deadline : UINT64_MAX);
    return int(std::clamp<uint64_t>(next > now ? (next - now) / (kTimebaseHz / 1000000) : 0, kShortestUs, kLongestUs));
}

void ppc_mtmsr(PPCContext& ctx, uint8_t* base, uint32_t value, uint32_t next_pc) {
    const uint32_t old = ctx.msr;
    ctx.msr = value;
    if (!(old & 0x8000u) && (value & 0x8000u))
        ppc_interrupt_check(ctx, base, next_pc);
}

uint32_t ppc_mftb(PPCContext&, uint32_t tbr) {
    const uint64_t tb = TimebaseNow();
    return tbr == 269 ? (uint32_t)(tb >> 32) : (uint32_t)tb;
}

uint32_t ppc_mfspr(PPCContext& ctx, uint32_t spr) {
    switch (spr) {
    case 22: {
        const int64_t left = (int64_t)g_dec_deadline - (int64_t)TimebaseNow();
        return (uint32_t)(int32_t)left;
    }
    case 26: return ctx.srr0;
    case 27: return ctx.srr1;
    case 268: return (uint32_t)TimebaseNow();
    case 269: return (uint32_t)(TimebaseNow() >> 32);
    default: return g_spr[spr & 1023];
    }
}

void ppc_mtspr(PPCContext& ctx, uint8_t*, uint32_t spr, uint32_t value) {
    switch (spr) {
    case 22:
        g_dec_deadline = TimebaseNow() + (uint64_t)((int32_t)value < 0 ? 0 : (int32_t)value);
        g_dec_armed = true;
        RaiseIrq();
        return;
    case 26: ctx.srr0 = value; return;
    case 27: ctx.srr1 = value; return;
    case 284:
    case 285: {
        const uint64_t tb = TimebaseNow();
        const uint64_t want = spr == 284 ? ((tb & 0xFFFFFFFF00000000ull) | value)
                                         : ((uint64_t)value << 32) | (tb & 0xFFFFFFFFull);
        g_tb_offset += (int64_t)(want - tb);
        return;
    }
    case 923:  // DMA_L: locked cache DMA
        if (value & 2) {
            const uint32_t dmau = g_spr[922];
            uint32_t lines = ((dmau & 0x1F) << 2) | ((value >> 2) & 3);
            if (lines == 0)
                lines = 128;
            const uint32_t mem = dmau & ~0x1Fu, lc = value & ~0x1Fu;
            uint8_t* m = GuestPtr(mem, lines * 32);
            uint8_t* c = GuestPtr(lc, lines * 32);
            if (m && c) {
                if (value & 0x10)
                    std::memcpy(c, m, lines * 32);
                else
                    std::memcpy(m, c, lines * 32);
            }
            value &= ~2u;
        }
        break;
    }
    g_spr[spr & 1023] = value;
}

void ppc_call_indirect(PPCContext& ctx, uint8_t* base, uint32_t target) {
    if (PPCFunc* f = LookupFunc(target)) {
        f(ctx, base);
        return;
    }
    if (target == 0x60) {  // debugger entry hook
        return;
    }
    Fatal("indirect call to unknown address %08X (lr=%08X)", target, ctx.lr);
}

void ppc_unresolved_jump(PPCContext& ctx, uint8_t* base, uint32_t cia, uint32_t target) {
    if (PPCFunc* f = LookupFunc(target)) {
        f(ctx, base);
        return;
    }
    Fatal("unresolved jump %s -> %08X", SymbolName(cia), target);
}

void ppc_sc(PPCContext&, uint8_t*, uint32_t) {}  // only used as a sync point by the SDK
void ppc_rfi(PPCContext&, uint8_t*, uint32_t cia) { Fatal("rfi reached at %s", SymbolName(cia)); }
void ppc_trap(PPCContext& ctx, uint8_t*, uint32_t cia) {
    Log("trap at %s (r3=%08X)", SymbolName(cia), ctx.r[3]);
}
void ppc_illegal(PPCContext&, uint8_t*, uint32_t cia, uint32_t raw) {
    Fatal("illegal instruction %08X at %s", raw, SymbolName(cia));
}

void ppc_dcbz(uint8_t*, uint32_t ea) {
    if (uint8_t* p = GuestPtr(ea, 32))
        std::memset(p, 0, 32);
}
void ppc_dcbz_l(uint8_t*, uint32_t ea) {
    if (uint8_t* p = GuestPtr(ea, 32))
        std::memset(p, 0, 32);
}
void ppc_cache_op(uint8_t*, uint32_t, uint32_t) {}
void ppc_idle_wait(PPCContext& ctx, uint8_t* base, uint32_t resume_pc) {
    ppc_interrupt_check(ctx, base, resume_pc);
}
