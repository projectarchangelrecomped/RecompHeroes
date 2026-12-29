#include "emitter.hpp"

#include <map>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <cstring>

namespace hr {
namespace {

void Emit(std::string& o, const char* fmt, ...) {
    char buf[1024];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    o += "\t";
    o += buf;
    o += "\n";
}

std::string Fmt(const char* fmt, ...) {
    char buf[512];
    va_list args;
    va_start(args, fmt);
    std::vsnprintf(buf, sizeof(buf), fmt, args);
    va_end(args);
    return buf;
}

// Instruction fields.
inline uint32_t OPCD(uint32_t r) { return r >> 26; }
inline uint32_t RD(uint32_t r) { return (r >> 21) & 31; }
inline uint32_t RA(uint32_t r) { return (r >> 16) & 31; }
inline uint32_t RB(uint32_t r) { return (r >> 11) & 31; }
inline uint32_t RC(uint32_t r) { return (r >> 6) & 31; }
inline int32_t SIMM(uint32_t r) { return (int16_t)(r & 0xFFFF); }
inline uint32_t UIMM(uint32_t r) { return r & 0xFFFF; }
inline bool Rc(uint32_t r) { return r & 1; }
inline bool OE(uint32_t r) { return (r >> 10) & 1; }
inline uint32_t XO10(uint32_t r) { return (r >> 1) & 0x3FF; }
inline uint32_t XO9(uint32_t r) { return (r >> 1) & 0x1FF; }
inline uint32_t XO5(uint32_t r) { return (r >> 1) & 0x1F; }
inline uint32_t MB(uint32_t r) { return (r >> 6) & 31; }
inline uint32_t ME(uint32_t r) { return (r >> 1) & 31; }
inline uint32_t CRFD(uint32_t r) { return (r >> 23) & 7; }
inline uint32_t CRFS(uint32_t r) { return (r >> 18) & 7; }
inline uint32_t SPR(uint32_t r) { return ((r >> 16) & 0x1F) | (((r >> 11) & 0x1F) << 5); }

std::string Ra0(uint32_t a) { return a ? Fmt("ctx.r[%u]", a) : std::string("0u"); }
std::string Hex(uint32_t v) { return v < 10 ? Fmt("%uu", v) : Fmt("0x%Xu", v); }
// The same number read as signed: -0x30 is easier to follow than 0xFFFFFFD0.
std::string SignedHex(int32_t v) {
    const char* sign = v < 0 ? "-" : "";
    const int32_t size = v < 0 ? -v : v;
    return size < 10 ? Fmt("%s%d", sign, size) : Fmt("%s0x%X", sign, size);
}

// "ctx.r[1] - 0x30u": register `a` moved by a fixed amount.
std::string Offset(uint32_t a, int32_t by) {
    if (by == 0)
        return Fmt("ctx.r[%u]", a);
    return Fmt("ctx.r[%u] %c %s", a, by < 0 ? '-' : '+', Hex(by < 0 ? 0u - uint32_t(by) : uint32_t(by)).c_str());
}

std::string Indented(const std::string& lines) {
    std::string out = "\t";
    for (size_t i = 0; i < lines.size(); i++) {
        out += lines[i];
        if (lines[i] == '\n' && i + 1 < lines.size() && lines[i + 1] != '\n')
            out += '\t';
    }
    return out;
}

// `body` run only if `condition`; a single statement stays on the line of its "if".
std::string OnlyIf(const std::string& condition, const std::string& body) {
    const bool one_line = std::count(body.begin(), body.end(), '\n') == 1;
    if (one_line && (body[1] == '{' || std::count(body.begin(), body.end(), ';') == 1))
        return "\tif (" + condition + ") " + body.substr(1);
    return "\tif (" + condition + ") {\n" + Indented(body) + "\t}\n";
}

std::string CrBit(uint32_t bit) {
    static const char* names[4] = {"lt", "gt", "eq", "so"};
    return Fmt("ctx.cr[%u].%s", bit >> 2, names[bit & 3]);
}

std::string Record(uint32_t reg) {
    return Fmt("ctx.cr[0].compare<int32_t>((int32_t)ctx.r[%u], 0, ctx.xer_so);", reg);
}

std::string Mask(uint32_t mb, uint32_t me) {
    const uint32_t begin = 0xFFFFFFFFu >> mb;
    const uint32_t end = me < 31 ? (0xFFFFFFFFu >> (me + 1)) : 0u;
    const uint32_t m = begin ^ end;
    return Hex(mb <= me ? m : ~m);
}

constexpr size_t kCommentColumn = 60;

// `code` with `comment` at the right of its first line, in a column of its own.
std::string Beside(const std::string& code, const std::string& comment) {
    if (code.empty() || comment.empty())
        return code;
    const size_t end = code.find('\n');
    const size_t width = end + 3;  // the tab counts as 4
    return code.substr(0, end) + std::string(width < kCommentColumn ? kCommentColumn - width : 2, ' ') + "// " + comment +
           code.substr(end);
}

}  // namespace

// What is known about the registers at the instruction being written, for the comments: the values the function has
// put in them (the game builds an address in two halves) and what it has just compared.
class KnownValues {
public:
    explicit KnownValues(const RecompConfig& config) : config_(config) { Forget(); }

    // A place other code jumps to: nothing is known, but for the two registers the game never changes.
    void Forget() {
        known_ = 0;
        Set(2, config_.r2);
        Set(13, config_.r13);
        for (Comparison& c : compared_)
            c = {};
    }
    bool Known(uint32_t reg) const { return known_ >> reg & 1; }
    uint32_t operator[](uint32_t reg) const { return value_[reg]; }

    // "r0 == -1": what a conditional jump asks, or empty.
    std::string Condition(uint32_t raw) const {
        static const char* const kTrue[] = {" < ", " > ", " == "};
        static const char* const kFalse[] = {" >= ", " <= ", " != "};
        const uint32_t bo = RD(raw), bit = RA(raw);
        const Comparison& c = compared_[bit >> 2];
        if ((bo & 0x14) != 4 || (bit & 3) == 3 || c.left.empty())
            return {};
        return c.left + (bo & 8 ? kTrue : kFalse)[bit & 3] + c.right;
    }

    // `opaque`: the instruction's number is not the one it runs with (a patch, or an address of a module).
    void After(uint32_t raw, bool opaque) {
        const uint32_t op = OPCD(raw), d = RD(raw), a = RA(raw);
        const bool from_a = a == 0 || Known(a);
        const uint32_t base = a == 0 ? 0 : value_[a];
        Compare(raw, opaque);
        if (op == 14 && from_a && !opaque)  // addi, li
            Set(d, base + uint32_t(SIMM(raw)));
        else if (op == 15 && from_a && !opaque)  // addis, lis
            Set(d, base + (UIMM(raw) << 16));
        else if (op == 24 && Known(d) && !opaque)  // ori
            Set(a, value_[d] | UIMM(raw));
        else if (op == 31 && XO10(raw) == 444 && d == RB(raw) && Known(d))  // mr
            Set(a, value_[d]);
        else if ((op == 16 || op == 18 || op == 19) && Rc(raw))  // a call: it may change r0 and r3 to r12
            known_ &= ~0x1FF9u;
        else if ((op >= 7 && op <= 15) || (op >= 32 && op <= 35) || (op >= 40 && op <= 43))
            known_ &= ~(1u << d);
        else if (op >= 20 && op <= 29)
            known_ &= ~(1u << a);
        else if (op == 31 || op == 4)
            known_ &= ~(1u << d | 1u << a);
        else if (op == 46)  // lmw
            known_ &= (1u << d) - 1;
        if ((op >= 32 && op <= 55 && (op & 1) && op != 47) || op == 57 || op == 61)  // the forms that move the base
            known_ &= ~(1u << a);
    }

private:
    struct Comparison {
        std::string left, right;
    };

    void Set(uint32_t reg, uint32_t value) {
        value_[reg] = value;
        known_ = value != 0 ? known_ | 1u << reg : known_ & ~(1u << reg);
    }

    void Compare(uint32_t raw, bool opaque) {
        const uint32_t op = OPCD(raw), xo = XO10(raw), a = RA(raw), b = RB(raw);
        Comparison& c = compared_[CRFD(raw)];
        if (op == 10 || op == 11)  // cmplwi, cmpwi
            c = {opaque ? "" : Fmt("r%u", a), Fmt("%d", op == 10 ? int(UIMM(raw)) : SIMM(raw))};
        else if (op == 31 && (xo == 0 || xo == 32))  // cmpw, cmplw
            c = {Fmt("r%u", a), Fmt("r%u", b)};
        else if (op == 63 && (xo == 0 || xo == 32))  // fcmpu, fcmpo
            c = {Fmt("f%u", a), Fmt("f%u", b)};
        else if (op == 13 || op == 28 || op == 29 || (Rc(raw) && (op == 31 || (op >= 20 && op <= 23))))  // "add.", "and."...
            compared_[0] = {};
        else if ((op == 16 || op == 18 || op == 19) && Rc(raw))  // a call
            for (Comparison& every : compared_)
                every = {};
    }

    const RecompConfig& config_;
    uint32_t value_[32] = {};
    uint32_t known_ = 0;
    Comparison compared_[8];
};

// Float registers known to hold a single at this instruction: bit n = f[n], bit 32 + n = ps1[n].
uint64_t g_singles = 0;

// The registers known to hold a single after this instruction. Anything not listed is not known.
uint64_t SinglesAfter(uint32_t raw, uint64_t in) {
    const uint32_t op = OPCD(raw), d = RD(raw), a = RA(raw), b = RB(raw), c = RC(raw);
    const uint64_t f = 1ull << d, ps = f << 32;
    auto has = [&](uint32_t r) { return ((in >> r) & 1) != 0; };
    auto set = [&](uint64_t mask, bool single) { return single ? in | mask : in & ~mask; };
    switch (op) {
    case 48: case 49: case 56: case 57: case 59: return in | f | ps;  // lfs, psq_l, single arithmetic
    case 50: case 51: return in & ~f;                                 // lfd
    case 16: case 18: case 19: return (raw & 1) ? 0 : in;             // calls: the callee may change any
    case 17: return 0;                                                // sc
    case 31:  // integer, and indexed memory
        if (XO10(raw) == 535 || XO10(raw) == 567) return in | f | ps;  // lfsx
        if (XO10(raw) == 599 || XO10(raw) == 631) return in & ~f;      // lfdx
        return in;
    case 63:  // double floats
        if (XO5(raw) == 23) return set(f, has(b) && has(c));  // fsel
        switch (XO10(raw)) {
        case 0: case 32: return in;                                 // compares
        case 40: case 72: case 136: case 264: return set(f, has(b));  // fneg, fmr, fnabs, fabs
        }
        return in & ~f;
    case 4: {  // paired singles
        const uint32_t xo6 = (raw >> 1) & 0x3F;
        if (xo6 == 6 || xo6 == 38) return in | f | ps;  // psq_lx
        if (xo6 == 7 || xo6 == 39) return in;           // psq_stx
        switch (XO5(raw)) {
        // The arithmetic: ps_sum, ps_muls, ps_madds, ps_div, ps_sub, ps_add, ps_res, ps_mul, ps_rsqrte, ps_madd...
        case 10: case 11: case 12: case 13: case 14: case 15: case 18: case 20: case 21:
        case 24: case 25: case 26: case 28: case 29: case 30: case 31: return in | f | ps;
        case 23:  // ps_sel
            in = set(f, has(b) && has(c));
            return set(ps, has(b + 32) && has(c + 32));
        }
        switch (XO10(raw)) {
        case 0: case 32: case 64: case 96: case 1014: return in;  // compares, dcbz_l
        case 40: case 72: case 136: case 264: {                   // ps_neg, ps_mr, ps_nabs, ps_abs
            const bool p1 = has(b + 32);
            in = set(f, has(b));
            return set(ps, p1);
        }
        case 528: case 560: case 592: case 624: return in | f | ps;  // ps_merge
        }
        return in & ~(f | ps);
    }
    }
    (void)a;
    return in;
}

// a * c + b rounded once. The product of two singles is exact in a double: no check needed at run time.
bool IsSingle(const std::string& reg) {
    unsigned n = 0;
    if (std::sscanf(reg.c_str(), "ctx.f[%u]", &n) == 1) return ((g_singles >> n) & 1) != 0;
    if (std::sscanf(reg.c_str(), "ctx.ps1[%u]", &n) == 1) return ((g_singles >> (32 + n)) & 1) != 0;
    return false;
}
std::string FmaCall(const std::string& a, const std::string& c, const std::string& b) {
    return (IsSingle(a) && IsSingle(c) ? "ppc_fma_s(" : "ppc_fma(") + a + ", " + c + ", " + b + ")";
}

std::string FuncName(uint32_t address) { return Fmt("sub_%08X", address); }

void Emitter::EmitCall(uint32_t pc, uint32_t target, std::string& o) {
    Emit(o, "ctx.lr = 0x%Xu;", pc + 4);
    if (analysis_.FindStart(target) || (external_ && external_->FindStart(target))) {
        Emit(o, "%s(ctx, base);", FuncName(target).c_str());
    } else {
        warnings_.push_back(Fmt("call into the middle of a function: %08X -> %08X", pc, target));
        Emit(o, "ppc_call_indirect(ctx, base, 0x%Xu);", target);
    }
}

void Emitter::EmitJump(const Function& f, uint32_t pc, uint32_t target, std::string& o) {
    if (target >= f.start && target < f.end) {
        if (target <= pc)
            Emit(o, "if (g_ppc_irq_pending) ppc_interrupt_check(ctx, base, 0x%Xu);", target);
        Emit(o, "goto loc_%08X;", target);
        return;
    }
    if (analysis_.FindStart(target) || (external_ && external_->FindStart(target))) {
        Emit(o, "%s(ctx, base); return;", FuncName(target).c_str());
    } else {
        warnings_.push_back(Fmt("jump into the middle of a function: %08X -> %08X", pc, target));
        Emit(o, "ppc_unresolved_jump(ctx, base, 0x%Xu, 0x%Xu); return;", pc, target);
    }
}

bool Emitter::EmitBranch(const Function& f, uint32_t pc, uint32_t raw, std::string& o) {
    const uint32_t opcd = OPCD(raw);
    const bool lk = raw & 1;
    if (opcd == 18) {
        const uint32_t target = dol_.BranchTargetAt(pc, raw);
        if (lk) {
            if (target == pc + 4)
                Emit(o, "ctx.lr = 0x%Xu;", pc + 4);
            else
                EmitCall(pc, target, o);
        } else {
            EmitJump(f, pc, target, o);
        }
        return true;
    }

    // Conditional forms: bc / bclr / bcctr.
    const uint32_t bo = RD(raw);
    const uint32_t bi = RA(raw);
    std::string cond;
    const bool decrement = !(bo & 4);
    if (decrement) {
        Emit(o, "--ctx.ctr;");
        cond = (bo & 2) ? "ctx.ctr == 0" : "ctx.ctr != 0";
    }
    if (!(bo & 0x10)) {
        const std::string bit = CrBit(bi);
        const std::string c = (bo & 8) ? bit : "!" + bit;
        cond = cond.empty() ? c : cond + " && " + c;
    }
    const bool always = cond.empty();
    std::string body;

    if (opcd == 16) {
        const uint32_t target = dol_.BranchTargetAt(pc, raw);
        if (lk) {
            if (target == pc + 4)
                Emit(body, "ctx.lr = 0x%Xu;", pc + 4);
            else
                EmitCall(pc, target, body);
        } else {
            EmitJump(f, pc, target, body);
        }
        o += always ? body : OnlyIf(cond, body);
        return true;
    }

    const uint32_t xo = XO10(raw);
    if (xo == 16) {  // bclr
        if (lk)
            Emit(body, "{ uint32_t t = ctx.lr; ctx.lr = 0x%Xu; ppc_call_indirect(ctx, base, t); }", pc + 4);
        else
            Emit(body, "return;");
        o += always ? body : OnlyIf(cond, body);
        return true;
    }
    if (xo == 528) {  // bcctr
        if (lk) {
            Emit(body, "ctx.lr = 0x%Xu; ppc_call_indirect(ctx, base, ctx.ctr);", pc + 4);
        } else if (!f.data_labels.empty()) {
            if (dol_.is_rel)
                body += Fmt("\tswitch (ctx.ctr - g_rel_sec[%u][%u] + 0x%Xu) {\n", dol_.rel_id,
                         dol_.text_section, dol_.text_vaddr);
            else
                body += "\tswitch (ctx.ctr) {\n";
            for (uint32_t l : f.data_labels)
                body += Fmt("\tcase 0x%Xu: goto loc_%08X;\n", l, l);
            body += "\tdefault: ppc_call_indirect(ctx, base, ctx.ctr); return;\n\t}\n";
        } else {
            Emit(body, "ppc_call_indirect(ctx, base, ctx.ctr); return;");
        }
        o += always ? body : OnlyIf(cond, body);
        return true;
    }
    return false;
}

bool Emitter::EmitInstruction(const Function& f, uint32_t pc, uint32_t raw, std::string& o) {
    const uint32_t op = OPCD(raw);
    const uint32_t d = RD(raw), a = RA(raw), b = RB(raw), c = RC(raw);
    const int32_t simm = SIMM(raw);
    const uint32_t uimm = UIMM(raw);
    // Immediate operand as C++ expressions; relocated immediates (RELs) are runtime values.
    std::string IS = simm < 0 ? SignedHex(simm) : Hex((uint32_t)simm);
    std::string IU = Hex(uimm), ISH = Hex(uimm << 16);
    bool reloc_imm = false;
    if (auto it = dol_.imm_exprs.find(pc); it != dol_.imm_exprs.end()) {
        IS = "(uint32_t)(int32_t)(int16_t)" + it->second;
        IU = "(uint32_t)" + it->second;
        ISH = "((uint32_t)" + it->second + " << 16)";
        reloc_imm = true;
    }
    // A register plus the immediate: an address, or an addi.
    const std::string ea_d = !a ? IS : reloc_imm ? Fmt("ctx.r[%u] + %s", a, IS.c_str()) : Offset(a, simm);
    const std::string ea_x = a ? Fmt("ctx.r[%u] + ctx.r[%u]", a, b) : Fmt("ctx.r[%u]", b);
    // Accesses skip the inline hardware-register (MMIO) check when they can only reach RAM: every
    // access of a function outside the [mmio] ranges, and d-form ones off r1 (stack), r2 and r13
    // (small-data bases, reserved by the ABI).
    bool ram_fn = !config_.mmio.empty();
    for (const auto& [lo, hi] : config_.mmio)
        ram_fn &= !(f.start >= lo && f.start < hi);
    const bool ram_d = ram_fn || a == 1 || a == 2 || a == 13;
    auto ram = [&](bool indexed) { return indexed ? ram_fn : ram_d; };
    auto mem_fn = [&](const char* fn, bool indexed) -> std::string {
        return ram(indexed) ? std::string(fn) + "_ram" : std::string(fn);
    };

    // `code` as it is, or, for the forms that also move the base register, with the address in `ea`.
    auto moving_base = [&](const std::string& code, bool update, bool indexed) {
        if (update)
            Emit(o, "{ uint32_t ea = %s; %s ctx.r[%u] = ea; }", (indexed ? ea_x : ea_d).c_str(), code.c_str(), a);
        else
            Emit(o, "%s", code.c_str());
    };
    auto load = [&](const char* fn, const char* conversion, bool update, bool indexed) {
        const std::string ea = update ? "ea" : indexed ? ea_x : ea_d;
        moving_base(Fmt("ctx.r[%u] = %s(base, %s)%s;", d, (conversion + mem_fn(fn, indexed)).c_str(), ea.c_str(),
                        std::strchr(conversion, '(') && conversion[0] != '(' ? ")" : ""),
                    update, indexed);
    };
    auto store = [&](const char* fn, bool update, bool indexed) {
        const std::string ea = update ? "ea" : indexed ? ea_x : ea_d;
        moving_base(Fmt("%s(base, %s, ctx.r[%u]);", mem_fn(fn, indexed).c_str(), ea.c_str(), d), update, indexed);
    };
    auto fload = [&](bool single, bool update, bool indexed) {
        const std::string ea = update ? "ea" : indexed ? ea_x : ea_d;
        const char* sfx = ram(indexed) ? "_ram" : "";
        const std::string code =
            single ? Fmt("ctx.ps1[%u] = ctx.f[%u] = ppc_lfs%s(base, %s);", d, d, sfx, ea.c_str())
                   : Fmt("ctx.f[%u] = ppc_lfd%s(base, %s);", d, sfx, ea.c_str());
        moving_base(code, update, indexed);
    };
    auto fstore = [&](int kind, bool update, bool indexed) {  // 0 single, 1 double, 2 int word
        const std::string ea = update ? "ea" : indexed ? ea_x : ea_d;
        const char* sfx = ram(indexed) ? "_ram" : "";
        const char* const kStore[] = {"ppc_stfs", "ppc_stfd", "ppc_stfiw"};
        moving_base(Fmt("%s%s(base, %s, ctx.f[%u]);", kStore[kind], sfx, ea.c_str(), d), update, indexed);
    };
    auto paired_memory = [&](bool is_store, const std::string& ea, uint32_t w, uint32_t i, bool update) {
        const char* what = is_store ? "store" : "load";
        if (update)
            Emit(o, "{ uint32_t ea = %s; ppc_psq_%s(ctx, base, %u, ea, %u, %u); ctx.r[%u] = ea; }", ea.c_str(), what, d, w, i, a);
        else
            Emit(o, "ppc_psq_%s(ctx, base, %u, %s, %u, %u);", what, d, ea.c_str(), w, i);
    };
    auto rec = [&](uint32_t reg) {
        if (Rc(raw))
            Emit(o, "%s", Record(reg).c_str());
    };
    auto frec = [&]() {
        if (Rc(raw))
            Emit(o, "ctx.cr[1].set(ctx.fpscr >> 28);");
    };
    auto single_result = [&](const std::string& expr) {
        Emit(o, "ctx.ps1[%u] = ctx.f[%u] = ppc_round_single(%s);", d, d, expr.c_str());
        frec();
    };
    auto ps_result = [&](const std::string& e0, const std::string& e1) {
        Emit(o, "{ double v0 = ppc_round_single(%s); double v1 = ppc_round_single(%s); ctx.f[%u] = v0; ctx.ps1[%u] = v1; }",
             e0.c_str(), e1.c_str(), d, d);
        frec();
    };
    auto set_ov_add = [&](const std::string& x, const std::string& y) {
        if (OE(raw))
            Emit(o, "ctx.xer_ov = ((((%s) ^ ctx.r[%u]) & ((%s) ^ ctx.r[%u])) >> 31); ctx.xer_so |= ctx.xer_ov;",
                 x.c_str(), d, y.c_str(), d);
    };

    switch (op) {
    case 3:  // twi
    {
        const uint32_t to = d;
        std::string cond;
        auto add = [&](const std::string& c) { cond = cond.empty() ? c : cond + " || " + c; };
        const std::string va = Fmt("ctx.r[%u]", a), vb = IS;
        if (to & 16) add(Fmt("(int32_t)%s < (int32_t)%s", va.c_str(), vb.c_str()));
        if (to & 8) add(Fmt("(int32_t)%s > (int32_t)%s", va.c_str(), vb.c_str()));
        if (to & 4) add(Fmt("%s == %s", va.c_str(), vb.c_str()));
        if (to & 2) add(Fmt("%s < %s", va.c_str(), vb.c_str()));
        if (to & 1) add(Fmt("%s > %s", va.c_str(), vb.c_str()));
        if (!cond.empty())
            Emit(o, "if (%s) ppc_trap(ctx, base, 0x%Xu);", cond.c_str(), pc);
        return true;
    }
    case 4:  // paired singles
        break;  // paired singles, below
    case 7:  // mulli
        Emit(o, "ctx.r[%u] = ctx.r[%u] * %s;", d, a, IS.c_str());  // modular: the low 32 bits, no signed overflow (UB)
        return true;
    case 8:  // subfic
        Emit(o, "{ uint8_t ca = 1; ctx.r[%u] = ppc_adde(~ctx.r[%u], 0x%Xu, &ca); ctx.xer_ca = ca; }", d, a,
             (uint32_t)simm);
        return true;
    case 10:  // cmplwi
        Emit(o, "ctx.cr[%u].compare<uint32_t>(ctx.r[%u], %s, ctx.xer_so);", CRFD(raw), a, IU.c_str());
        return true;
    case 11:  // cmpwi
        Emit(o, "ctx.cr[%u].compare<int32_t>((int32_t)ctx.r[%u], %s, ctx.xer_so);", CRFD(raw), a,
             reloc_imm ? ("(int32_t)" + IS).c_str() : SignedHex(simm).c_str());
        return true;
    case 12:  // addic
    case 13:  // addic.
        Emit(o, "ctx.r[%u] = ppc_add_ca(ctx.r[%u], %s, &ctx.xer_ca);", d, a, IS.c_str());
        if (op == 13)
            Emit(o, "%s", Record(d).c_str());
        return true;
    case 14:  // addi, li
        Emit(o, "ctx.r[%u] = %s;", d, ea_d.c_str());
        return true;
    case 15:  // addis, lis
        Emit(o, "ctx.r[%u] = %s;", d,
             a ? Fmt("ctx.r[%u] + %s", a, ISH.c_str()).c_str() : ISH.c_str());
        return true;
    case 16:  // bc
    case 18:  // b, bl
        return EmitBranch(f, pc, raw, o);
    case 17:  // sc
        Emit(o, "ppc_sc(ctx, base, 0x%Xu);", pc);
        return true;
    case 19: {  // condition bits, and jumps to lr or ctr
        const uint32_t xo = XO10(raw);
        switch (xo) {
        case 0:  // mcrf
            Emit(o, "ctx.cr[%u] = ctx.cr[%u];", CRFD(raw), CRFS(raw));
            return true;
        case 16:  // bclr
        case 528:  // bcctr
            return EmitBranch(f, pc, raw, o);
        case 33: Emit(o, "%s = !(%s | %s);", CrBit(d).c_str(), CrBit(a).c_str(), CrBit(b).c_str()); return true;  // crnor
        case 129: Emit(o, "%s = %s & !%s;", CrBit(d).c_str(), CrBit(a).c_str(), CrBit(b).c_str()); return true;  // crandc
        case 193: Emit(o, "%s = %s ^ %s;", CrBit(d).c_str(), CrBit(a).c_str(), CrBit(b).c_str()); return true;  // crxor
        case 225: Emit(o, "%s = !(%s & %s);", CrBit(d).c_str(), CrBit(a).c_str(), CrBit(b).c_str()); return true;  // crnand
        case 257: Emit(o, "%s = %s & %s;", CrBit(d).c_str(), CrBit(a).c_str(), CrBit(b).c_str()); return true;  // crand
        case 289: Emit(o, "%s = !(%s ^ %s);", CrBit(d).c_str(), CrBit(a).c_str(), CrBit(b).c_str()); return true;  // creqv
        case 417: Emit(o, "%s = %s | !%s;", CrBit(d).c_str(), CrBit(a).c_str(), CrBit(b).c_str()); return true;  // crorc
        case 449: Emit(o, "%s = %s | %s;", CrBit(d).c_str(), CrBit(a).c_str(), CrBit(b).c_str()); return true;  // cror
        case 50:  // rfi
            Emit(o, "ppc_rfi(ctx, base, 0x%Xu); return;", pc);
            return true;
        case 150:  // isync
            return true;  // isync
        }
        return false;
    }
    case 20:  // rlwimi
        Emit(o, "{ uint32_t m = %s; ctx.r[%u] = (ppc_rotl(ctx.r[%u], %u) & m) | (ctx.r[%u] & ~m); }",
             Mask(MB(raw), ME(raw)).c_str(), a, d, b, a);
        rec(a);
        return true;
    case 21:  // rlwinm
        if (b == 0)
            Emit(o, "ctx.r[%u] = ctx.r[%u] & %s;", a, d, Mask(MB(raw), ME(raw)).c_str());
        else
            Emit(o, "ctx.r[%u] = ppc_rotl(ctx.r[%u], %u) & %s;", a, d, b, Mask(MB(raw), ME(raw)).c_str());
        rec(a);
        return true;
    case 23:  // rlwnm
        Emit(o, "ctx.r[%u] = ppc_rotl(ctx.r[%u], ctx.r[%u]) & %s;", a, d, b, Mask(MB(raw), ME(raw)).c_str());
        rec(a);
        return true;
    case 24:  // ori
        if (!(d == 0 && a == 0 && uimm == 0 && !reloc_imm))
            Emit(o, "ctx.r[%u] = ctx.r[%u] | %s;", a, d, IU.c_str());
        return true;
    case 25: Emit(o, "ctx.r[%u] = ctx.r[%u] | %s;", a, d, ISH.c_str()); return true;  // oris
    case 26: Emit(o, "ctx.r[%u] = ctx.r[%u] ^ %s;", a, d, IU.c_str()); return true;  // xori
    case 27: Emit(o, "ctx.r[%u] = ctx.r[%u] ^ %s;", a, d, ISH.c_str()); return true;  // xoris
    case 28: Emit(o, "ctx.r[%u] = ctx.r[%u] & %s;", a, d, IU.c_str()); Emit(o, "%s", Record(a).c_str()); return true;  // andi.
    case 29: Emit(o, "ctx.r[%u] = ctx.r[%u] & %s;", a, d, ISH.c_str()); Emit(o, "%s", Record(a).c_str()); return true;  // andis.
    case 31:  // integer
        break;  // below
    case 32: load("ppc_ld32", "", false, false); return true;  // lwz
    case 33: load("ppc_ld32", "", true, false); return true;  // lwzu
    case 34: load("ppc_ld8", "", false, false); return true;  // lbz
    case 35: load("ppc_ld8", "", true, false); return true;  // lbzu
    case 36: store("ppc_st32", false, false); return true;  // stw
    case 37: store("ppc_st32", true, false); return true;  // stwu
    case 38: store("ppc_st8", false, false); return true;  // stb
    case 39: store("ppc_st8", true, false); return true;  // stbu
    case 40: load("ppc_ld16", "", false, false); return true;  // lhz
    case 41: load("ppc_ld16", "", true, false); return true;  // lhzu
    case 42: load("ppc_ld16", "(int16_t)", false, false); return true;  // lha
    case 43: load("ppc_ld16", "(int16_t)", true, false); return true;  // lhau
    case 44: store("ppc_st16", false, false); return true;  // sth
    case 45: store("ppc_st16", true, false); return true;  // sthu
    case 46:  // lmw
        Emit(o, "{ uint32_t ea = %s; for (uint32_t i = %u; i < 32; i++, ea += 4) ctx.r[i] = ppc_ld32%s(base, ea); }",
             ea_d.c_str(), d, ram_d ? "_ram" : "");
        return true;
    case 47:  // stmw
        Emit(o, "{ uint32_t ea = %s; for (uint32_t i = %u; i < 32; i++, ea += 4) ppc_st32%s(base, ea, ctx.r[i]); }",
             ea_d.c_str(), d, ram_d ? "_ram" : "");
        return true;
    case 48: fload(true, false, false); return true;  // lfs
    case 49: fload(true, true, false); return true;  // lfsu
    case 50: fload(false, false, false); return true;  // lfd
    case 51: fload(false, true, false); return true;  // lfdu
    case 52: fstore(0, false, false); return true;  // stfs
    case 53: fstore(0, true, false); return true;  // stfsu
    case 54: fstore(1, false, false); return true;  // stfd
    case 55: fstore(1, true, false); return true;  // stfdu
    case 56:  // psq_l
    case 57:  // psq_lu
    case 60:  // psq_st
    case 61: {  // psq_stu
        const uint32_t w = (raw >> 15) & 1, i = (raw >> 12) & 7;
        const int32_t off = (int32_t)((raw & 0xFFF) << 20) >> 20;
        const std::string ea = a ? Offset(a, off) : Hex((uint32_t)off);
        const bool st = op >= 60;
        const bool upd = op == 57 || op == 61;
        paired_memory(st, ea, w, i, upd);
        return true;
    }
    case 59: {  // single floats
        const std::string fa = Fmt("ctx.f[%u]", a), fb = Fmt("ctx.f[%u]", b), fc = Fmt("ctx.f[%u]", c);
        switch (XO5(raw)) {
        case 18: single_result(fa + " / " + fb); return true;  // fdivs
        case 20: single_result(fa + " - " + fb); return true;  // fsubs
        case 21: single_result(fa + " + " + fb); return true;  // fadds
        case 24: single_result("ppc_fres(" + fb + ")"); return true;  // fress
        case 25: single_result(fa + " * " + fc); return true;  // fmuls
        case 28: single_result(FmaCall(fa, fc, "-" + fb)); return true;  // fmsubs
        case 29: single_result(FmaCall(fa, fc, fb)); return true;  // fmadds
        case 30: single_result("-" + FmaCall(fa, fc, "-" + fb)); return true;  // fnmsubs
        case 31: single_result("-" + FmaCall(fa, fc, fb)); return true;  // fnmadds
        }
        return false;
    }
    case 63: {  // double floats
        const std::string fa = Fmt("ctx.f[%u]", a), fb = Fmt("ctx.f[%u]", b), fc = Fmt("ctx.f[%u]", c);
        auto dres = [&](const std::string& e) {
            Emit(o, "ctx.f[%u] = %s;", d, e.c_str());
            frec();
        };
        switch (XO5(raw)) {
        case 18: dres(fa + " / " + fb); return true;  // fdiv
        case 20: dres(fa + " - " + fb); return true;  // fsub
        case 21: dres(fa + " + " + fb); return true;  // fadd
        case 23: dres("ppc_fsel(" + fa + ", " + fc + ", " + fb + ")"); return true;  // fsel
        case 25: dres(fa + " * " + fc); return true;  // fmul
        case 26: dres("ppc_frsqrte(" + fb + ")"); return true;  // frsqrte
        case 28: dres(FmaCall(fa, fc, "-" + fb)); return true;  // fmsub
        case 29: dres(FmaCall(fa, fc, fb)); return true;  // fmadd
        case 30: dres("-" + FmaCall(fa, fc, "-" + fb)); return true;  // fnmsub
        case 31: dres("-" + FmaCall(fa, fc, fb)); return true;  // fnmadd
        }
        switch (XO10(raw)) {
        case 0:  // fcmpu
        case 32:  // fcmpo
            Emit(o, "ctx.cr[%u].compare_f(ctx.f[%u], ctx.f[%u]);", CRFD(raw), a, b);
            return true;
        case 12: single_result(fb); return true;  // frsp
        case 14: dres("ppc_fctiw(" + fb + ", false)"); return true;  // fctiw
        case 15: dres("ppc_fctiw(" + fb + ", true)"); return true;  // fctiwz
        case 38: Emit(o, "ctx.fpscr |= 0x%Xu;", 0x80000000u >> d); frec(); return true;  // mtfsb1
        case 70: Emit(o, "ctx.fpscr &= ~0x%Xu;", 0x80000000u >> d); frec(); return true;  // mtfsb0
        case 40: dres("-" + fb); return true;  // fneg
        case 64:  // mcrfs
            Emit(o, "ctx.cr[%u].set((ctx.fpscr >> (28 - 4 * %u)) & 0xF);", CRFD(raw), CRFS(raw));
            return true;
        case 72: dres(fb); return true;  // fmr
        case 134: {  // mtfsfi
            const uint32_t field = CRFD(raw), imm = (raw >> 12) & 0xF;
            Emit(o, "ctx.fpscr = (ctx.fpscr & ~0x%Xu) | 0x%Xu;", 0xF0000000u >> (4 * field),
                 (imm << 28) >> (4 * field));
            frec();
            return true;
        }
        case 136: dres("-std::fabs(" + fb + ")"); return true;  // fnabs
        case 264: dres("std::fabs(" + fb + ")"); return true;  // fabs
        case 583: Emit(o, "ctx.f[%u] = ppc_bits_f64((uint64_t)ctx.fpscr);", d); frec(); return true;  // mffs
        case 711: {  // mtfsf
            const uint32_t fm = (raw >> 17) & 0xFF;
            uint32_t mask = 0;
            for (int i = 0; i < 8; i++)
                if (fm & (0x80 >> i))
                    mask |= 0xF0000000u >> (4 * i);
            Emit(o, "ctx.fpscr = (ctx.fpscr & ~0x%Xu) | ((uint32_t)ppc_f64_bits(ctx.f[%u]) & 0x%Xu);", mask, b, mask);
            frec();
            return true;
        }
        }
        return false;
    }
    default:
        return false;
    }

    if (op == 4) {
        const std::string a0 = Fmt("ctx.f[%u]", a), a1 = Fmt("ctx.ps1[%u]", a);
        const std::string b0 = Fmt("ctx.f[%u]", b), b1 = Fmt("ctx.ps1[%u]", b);
        const std::string c0 = Fmt("ctx.f[%u]", c), c1 = Fmt("ctx.ps1[%u]", c);
        switch (XO5(raw)) {
        case 10: ps_result(a0 + " + " + b1, c1); return true;                            // ps_sum0
        case 11: ps_result(c0, a0 + " + " + b1); return true;                            // ps_sum1
        case 12: ps_result(a0 + " * " + c0, a1 + " * " + c0); return true;               // ps_muls0
        case 13: ps_result(a0 + " * " + c1, a1 + " * " + c1); return true;               // ps_muls1
        case 14: ps_result(FmaCall(a0, c0, b0), FmaCall(a1, c0, b1)); return true;  // ps_madds0
        case 15: ps_result(FmaCall(a0, c1, b0), FmaCall(a1, c1, b1)); return true;  // ps_madds1
        case 18: ps_result(a0 + " / " + b0, a1 + " / " + b1); return true;  // ps_div
        case 20: ps_result(a0 + " - " + b0, a1 + " - " + b1); return true;  // ps_sub
        case 21: ps_result(a0 + " + " + b0, a1 + " + " + b1); return true;  // ps_add
        case 23: ps_result("ppc_fsel(" + a0 + ", " + c0 + ", " + b0 + ")", "ppc_fsel(" + a1 + ", " + c1 + ", " + b1 + ")"); return true;  // ps_sel
        case 24: ps_result("ppc_fres(" + b0 + ")", "ppc_fres(" + b1 + ")"); return true;  // ps_res
        case 25: ps_result(a0 + " * " + c0, a1 + " * " + c1); return true;  // ps_mul
        case 26: ps_result("ppc_frsqrte(" + b0 + ")", "ppc_frsqrte(" + b1 + ")"); return true;  // ps_rsqrte
        case 28: ps_result(FmaCall(a0, c0, "-" + b0), FmaCall(a1, c1, "-" + b1)); return true;  // ps_msub
        case 29: ps_result(FmaCall(a0, c0, b0), FmaCall(a1, c1, b1)); return true;  // ps_madd
        case 30: ps_result("-" + FmaCall(a0, c0, "-" + b0), "-" + FmaCall(a1, c1, "-" + b1)); return true;  // ps_nmsub
        case 31: ps_result("-" + FmaCall(a0, c0, b0), "-" + FmaCall(a1, c1, b1)); return true;  // ps_nmadd
        }
        const uint32_t xo6 = (raw >> 1) & 0x3F;
        if (xo6 == 6 || xo6 == 7 || xo6 == 38 || xo6 == 39) {
            const uint32_t w = (raw >> 10) & 1, i = (raw >> 7) & 7;
            const bool st = xo6 & 1, upd = xo6 >= 38;
            paired_memory(st, ea_x, w, i, upd);
            return true;
        }
        switch (XO10(raw)) {
        case 0:  // ps_cmpu0
        case 32: Emit(o, "ctx.cr[%u].compare_f(%s, %s);", CRFD(raw), a0.c_str(), b0.c_str()); return true;  // ps_cmpo0
        case 64:  // ps_cmpu1
        case 96: Emit(o, "ctx.cr[%u].compare_f(%s, %s);", CRFD(raw), a1.c_str(), b1.c_str()); return true;  // ps_cmpo1
        case 40: Emit(o, "ctx.f[%u] = -%s; ctx.ps1[%u] = -%s;", d, b0.c_str(), d, b1.c_str()); frec(); return true;  // ps_neg
        case 72: Emit(o, "{ double v0 = %s, v1 = %s; ctx.f[%u] = v0; ctx.ps1[%u] = v1; }", b0.c_str(), b1.c_str(), d, d); frec(); return true;  // ps_mr
        case 136: Emit(o, "ctx.f[%u] = -std::fabs(%s); ctx.ps1[%u] = -std::fabs(%s);", d, b0.c_str(), d, b1.c_str()); frec(); return true;  // ps_nabs
        case 264: Emit(o, "ctx.f[%u] = std::fabs(%s); ctx.ps1[%u] = std::fabs(%s);", d, b0.c_str(), d, b1.c_str()); frec(); return true;  // ps_abs
        case 528: ps_result(a0, b0); return true;  // ps_merge00
        case 560: ps_result(a0, b1); return true;  // ps_merge01
        case 592: ps_result(a1, b0); return true;  // ps_merge10
        case 624: ps_result(a1, b1); return true;  // ps_merge11
        case 1014: Emit(o, "ppc_dcbz_l(base, (%s) & ~31u);", ea_x.c_str()); return true;  // dcbz_l
        }
        return false;
    }

    // Opcode 31.
    const uint32_t xo = XO10(raw);
    const std::string rs = Fmt("ctx.r[%u]", d), ra = Fmt("ctx.r[%u]", a), rb = Fmt("ctx.r[%u]", b);
    switch (xo) {
    case 0:  // cmpw
        Emit(o, "ctx.cr[%u].compare<int32_t>((int32_t)ctx.r[%u], (int32_t)ctx.r[%u], ctx.xer_so);", CRFD(raw), a, b);
        return true;
    case 32:  // cmplw
        Emit(o, "ctx.cr[%u].compare<uint32_t>(ctx.r[%u], ctx.r[%u], ctx.xer_so);", CRFD(raw), a, b);
        return true;
    case 4: {  // tw
        std::string cond;
        auto add = [&](const std::string& cc) { cond = cond.empty() ? cc : cond + " || " + cc; };
        if (d & 16) add(Fmt("(int32_t)%s < (int32_t)%s", ra.c_str(), rb.c_str()));
        if (d & 8) add(Fmt("(int32_t)%s > (int32_t)%s", ra.c_str(), rb.c_str()));
        if (d & 4) add(Fmt("%s == %s", ra.c_str(), rb.c_str()));
        if (d & 2) add(Fmt("%s < %s", ra.c_str(), rb.c_str()));
        if (d & 1) add(Fmt("%s > %s", ra.c_str(), rb.c_str()));
        if (!cond.empty())
            Emit(o, "if (%s) ppc_trap(ctx, base, 0x%Xu);", cond.c_str(), pc);
        return true;
    }
    case 19: Emit(o, "ctx.r[%u] = ctx.get_cr();", d); return true;  // mfcr
    case 144: {  // mtcrf
        const uint32_t crm = (raw >> 12) & 0xFF;
        for (int i = 0; i < 8; i++)
            if (crm & (0x80 >> i))
                Emit(o, "ctx.set_crf(%d, ctx.r[%u]);", i, d);
        return true;
    }
    case 512:  // mcrxr
        Emit(o, "ctx.cr[%u].lt = ctx.xer_so; ctx.cr[%u].gt = ctx.xer_ov; ctx.cr[%u].eq = ctx.xer_ca; ctx.cr[%u].so = 0; ctx.xer_so = ctx.xer_ov = ctx.xer_ca = 0;",
             CRFD(raw), CRFD(raw), CRFD(raw), CRFD(raw));
        return true;
    case 20:  // lwarx
        Emit(o, "{ uint32_t ea = %s; ctx.reserve = 1; ctx.reserve_addr = ea; ctx.r[%u] = ppc_ld32(base, ea); }", ea_x.c_str(), d);
        return true;
    case 150:  // stwcx.
        Emit(o, "{ uint32_t ea = %s; bool ok = ctx.reserve && ctx.reserve_addr == ea; if (ok) ppc_st32(base, ea, ctx.r[%u]); ctx.reserve = 0; ctx.cr[0].lt = 0; ctx.cr[0].gt = 0; ctx.cr[0].eq = ok; ctx.cr[0].so = ctx.xer_so; }",
             ea_x.c_str(), d);
        return true;
    case 23: load("ppc_ld32", "", false, true); return true;  // lwzx
    case 55: load("ppc_ld32", "", true, true); return true;  // lwzux
    case 87: load("ppc_ld8", "", false, true); return true;  // lbzx
    case 119: load("ppc_ld8", "", true, true); return true;  // lbzux
    case 279: load("ppc_ld16", "", false, true); return true;  // lhzx
    case 311: load("ppc_ld16", "", true, true); return true;  // lhzux
    case 343: load("ppc_ld16", "(int16_t)", false, true); return true;  // lhax
    case 375: load("ppc_ld16", "(int16_t)", true, true); return true;  // lhaux
    case 534: load("ppc_ld32", "PPC_BSWAP32(", false, true); return true;  // lwbrx
    case 790: load("ppc_ld16", "PPC_BSWAP16(", false, true); return true;  // lhbrx
    case 151: store("ppc_st32", false, true); return true;  // stwx
    case 183: store("ppc_st32", true, true); return true;  // stwux
    case 215: store("ppc_st8", false, true); return true;  // stbx
    case 247: store("ppc_st8", true, true); return true;  // stbux
    case 407: store("ppc_st16", false, true); return true;  // sthx
    case 439: store("ppc_st16", true, true); return true;  // sthux
    case 662: Emit(o, "ppc_st32(base, %s, PPC_BSWAP32(ctx.r[%u]));", ea_x.c_str(), d); return true;  // stwbrx
    case 918: Emit(o, "ppc_st16(base, %s, PPC_BSWAP16((uint16_t)ctx.r[%u]));", ea_x.c_str(), d); return true;  // sthbrx
    case 535: fload(true, false, true); return true;  // lfsx
    case 567: fload(true, true, true); return true;  // lfsux
    case 599: fload(false, false, true); return true;  // lfdx
    case 631: fload(false, true, true); return true;  // lfdux
    case 663: fstore(0, false, true); return true;  // stfsx
    case 695: fstore(0, true, true); return true;  // stfsux
    case 727: fstore(1, false, true); return true;  // stfdx
    case 759: fstore(1, true, true); return true;  // stfdux
    case 983: fstore(2, false, true); return true;  // stfiwx
    case 597: Emit(o, "ppc_lsw(ctx, base, %u, %s, %u);", d, Ra0(a).c_str(), b ? b : 32); return true;  // lswi
    case 533: Emit(o, "ppc_lsw(ctx, base, %u, %s, ctx.xer_bytes);", d, ea_x.c_str()); return true;  // lswx
    case 725: Emit(o, "ppc_stsw(ctx, base, %u, %s, %u);", d, Ra0(a).c_str(), b ? b : 32); return true;  // stswi
    case 661: Emit(o, "ppc_stsw(ctx, base, %u, %s, ctx.xer_bytes);", d, ea_x.c_str()); return true;  // stswx
    case 24:  // slw
        Emit(o, "ctx.r[%u] = (ctx.r[%u] & 0x20) ? 0u : (ctx.r[%u] << (ctx.r[%u] & 31));", a, b, d, b);
        rec(a);
        return true;
    case 536:  // srw
        Emit(o, "ctx.r[%u] = (ctx.r[%u] & 0x20) ? 0u : (ctx.r[%u] >> (ctx.r[%u] & 31));", a, b, d, b);
        rec(a);
        return true;
    case 792: Emit(o, "ctx.r[%u] = ppc_sraw(ctx.r[%u], ctx.r[%u], &ctx.xer_ca);", a, d, b); rec(a); return true;  // sraw
    case 824: Emit(o, "ctx.r[%u] = ppc_sraw(ctx.r[%u], %u, &ctx.xer_ca);", a, d, b); rec(a); return true;  // srawi
    case 26: Emit(o, "ctx.r[%u] = ppc_cntlzw(ctx.r[%u]);", a, d); rec(a); return true;  // cntlzw
    case 28: Emit(o, "ctx.r[%u] = %s & %s;", a, rs.c_str(), rb.c_str()); rec(a); return true;  // and
    case 60: Emit(o, "ctx.r[%u] = %s & ~%s;", a, rs.c_str(), rb.c_str()); rec(a); return true;  // andc
    case 124: Emit(o, "ctx.r[%u] = ~(%s | %s);", a, rs.c_str(), rb.c_str()); rec(a); return true;  // nor
    case 284: Emit(o, "ctx.r[%u] = ~(%s ^ %s);", a, rs.c_str(), rb.c_str()); rec(a); return true;  // eqv
    case 316: Emit(o, "ctx.r[%u] = %s ^ %s;", a, rs.c_str(), rb.c_str()); rec(a); return true;  // xor
    case 412: Emit(o, "ctx.r[%u] = %s | ~%s;", a, rs.c_str(), rb.c_str()); rec(a); return true;  // orc
    case 444:  // or
        if (d == b)  // the console's way to copy a register
            Emit(o, "ctx.r[%u] = %s;", a, rs.c_str());
        else
            Emit(o, "ctx.r[%u] = %s | %s;", a, rs.c_str(), rb.c_str());
        rec(a);
        return true;
    case 476: Emit(o, "ctx.r[%u] = ~(%s & %s);", a, rs.c_str(), rb.c_str()); rec(a); return true;  // nand
    case 922: Emit(o, "ctx.r[%u] = (int16_t)%s;", a, rs.c_str()); rec(a); return true;  // extsh
    case 954: Emit(o, "ctx.r[%u] = (int8_t)%s;", a, rs.c_str()); rec(a); return true;  // extsb
    case 83: Emit(o, "ctx.r[%u] = ctx.msr;", d); return true;  // mfmsr
    case 146: Emit(o, "ppc_mtmsr(ctx, base, ctx.r[%u], 0x%Xu);", d, pc + 4); return true;  // mtmsr
    case 210:  // mtsr
    case 242: return true;  // mtsr / mtsrin
    case 595:  // mfsr
    case 659: Emit(o, "ctx.r[%u] = 0;", d); return true;  // mfsr / mfsrin
    case 339: {  // mfspr
        const uint32_t spr = SPR(raw);
        if (spr == 8) Emit(o, "ctx.r[%u] = ctx.lr;", d);
        else if (spr == 9) Emit(o, "ctx.r[%u] = ctx.ctr;", d);
        else if (spr == 1) Emit(o, "ctx.r[%u] = ctx.get_xer();", d);
        else if (spr >= 912 && spr <= 919) Emit(o, "ctx.r[%u] = ctx.gqr[%u];", d, spr - 912);
        else Emit(o, "ctx.r[%u] = ppc_mfspr(ctx, %u);", d, spr);
        return true;
    }
    case 467: {  // mtspr
        const uint32_t spr = SPR(raw);
        if (spr == 8) Emit(o, "ctx.lr = ctx.r[%u];", d);
        else if (spr == 9) Emit(o, "ctx.ctr = ctx.r[%u];", d);
        else if (spr == 1) Emit(o, "ctx.set_xer(ctx.r[%u]);", d);
        else if (spr >= 912 && spr <= 919) Emit(o, "ctx.gqr[%u] = ctx.r[%u];", spr - 912, d);
        else Emit(o, "ppc_mtspr(ctx, base, %u, ctx.r[%u]);", spr, d);
        return true;
    }
    case 371: Emit(o, "ctx.r[%u] = ppc_mftb(ctx, %u);", d, SPR(raw)); return true;  // mftb
    case 54:  // dcbst
    case 86:  // dcbf
    case 246:  // dcbtst
    case 278:  // dcbt
    case 982:  // icbi
        return true;  // dcbst, dcbf, dcbtst, dcbt, icbi
    case 470: Emit(o, "ppc_cache_op(base, 0, %s);", ea_x.c_str()); return true;  // dcbi
    case 1014: Emit(o, "ppc_dcbz(base, (%s) & ~31u);", ea_x.c_str()); return true;  // dcbz
    case 598:  // sync
    case 854:  // eieio
    case 306:  // tlbie
    case 566:  // tlbsync
        return true;  // sync, eieio, tlbie, tlbsync
    case 310: Emit(o, "ctx.r[%u] = ppc_ld32(base, %s);", d, ea_x.c_str()); return true;  // eciwx
    case 438: Emit(o, "ppc_st32(base, %s, ctx.r[%u]);", ea_x.c_str(), d); return true;  // ecowx
    }

    // XO-form arithmetic (OE in bit 10: also set the overflow flag).
    auto close_block = [&]() {
        if (OE(raw))
            o += "\t}\n";
        else
            o.insert(o.size() - 1, " }");  // one line
    };
    switch (XO9(raw)) {
    case 266:  // add
        if (!OE(raw)) {
            Emit(o, "ctx.r[%u] = ctx.r[%u] + ctx.r[%u];", d, a, b);
            rec(d);
            return true;
        }
        Emit(o, "{ uint32_t x = ctx.r[%u], y = ctx.r[%u]; ctx.r[%u] = x + y;", a, b, d);
        Emit(o, "ctx.xer_ov = (((x ^ ctx.r[%u]) & (y ^ ctx.r[%u])) >> 31); ctx.xer_so |= ctx.xer_ov;", d, d);
        close_block();
        rec(d);
        return true;
    case 10:  // addc
        Emit(o, "{ uint32_t x = ctx.r[%u], y = ctx.r[%u]; ctx.r[%u] = ppc_add_ca(x, y, &ctx.xer_ca);", a, b, d);
        set_ov_add("x", "y");
        close_block();
        rec(d);
        return true;
    case 138:  // adde
        Emit(o, "{ uint32_t x = ctx.r[%u], y = ctx.r[%u]; ctx.r[%u] = ppc_adde(x, y, &ctx.xer_ca);", a, b, d);
        set_ov_add("x", "y");
        close_block();
        rec(d);
        return true;
    case 202:  // addze
        Emit(o, "{ uint32_t x = ctx.r[%u], y = 0; ctx.r[%u] = ppc_adde(x, y, &ctx.xer_ca);", a, d);
        set_ov_add("x", "y");
        close_block();
        rec(d);
        return true;
    case 234:  // addme
        Emit(o, "{ uint32_t x = ctx.r[%u], y = 0xFFFFFFFFu; ctx.r[%u] = ppc_adde(x, y, &ctx.xer_ca);", a, d);
        set_ov_add("x", "y");
        close_block();
        rec(d);
        return true;
    case 40:  // subf
        if (!OE(raw)) {
            Emit(o, "ctx.r[%u] = ctx.r[%u] - ctx.r[%u];", d, b, a);
            rec(d);
            return true;
        }
        Emit(o, "{ uint32_t x = ~ctx.r[%u], y = ctx.r[%u]; ctx.r[%u] = y - ctx.r[%u];", a, b, d, a);
        set_ov_add("x", "y");
        close_block();
        rec(d);
        return true;
    case 8:  // subfc
        Emit(o, "{ uint32_t x = ~ctx.r[%u], y = ctx.r[%u]; ctx.xer_ca = 1; ctx.r[%u] = ppc_adde(x, y, &ctx.xer_ca);", a, b, d);
        set_ov_add("x", "y");
        close_block();
        rec(d);
        return true;
    case 136:  // subfe
        Emit(o, "{ uint32_t x = ~ctx.r[%u], y = ctx.r[%u]; ctx.r[%u] = ppc_adde(x, y, &ctx.xer_ca);", a, b, d);
        set_ov_add("x", "y");
        close_block();
        rec(d);
        return true;
    case 200:  // subfze
        Emit(o, "{ uint32_t x = ~ctx.r[%u], y = 0; ctx.r[%u] = ppc_adde(x, y, &ctx.xer_ca);", a, d);
        set_ov_add("x", "y");
        close_block();
        rec(d);
        return true;
    case 232:  // subfme
        Emit(o, "{ uint32_t x = ~ctx.r[%u], y = 0xFFFFFFFFu; ctx.r[%u] = ppc_adde(x, y, &ctx.xer_ca);", a, d);
        set_ov_add("x", "y");
        close_block();
        rec(d);
        return true;
    case 104:  // neg
        Emit(o, "ctx.r[%u] = 0u - ctx.r[%u];", d, a);
        if (OE(raw)) Emit(o, "ctx.xer_ov = ctx.r[%u] == 0x80000000u; ctx.xer_so |= ctx.xer_ov;", d);
        rec(d);
        return true;
    case 235:  // mullw
        Emit(o, "{ int64_t p = (int64_t)(int32_t)ctx.r[%u] * (int32_t)ctx.r[%u]; ctx.r[%u] = (uint32_t)p;", a, b, d);
        if (OE(raw)) Emit(o, "ctx.xer_ov = p != (int64_t)(int32_t)p; ctx.xer_so |= ctx.xer_ov;");
        close_block();
        rec(d);
        return true;
    case 75:  // mulhw
        Emit(o, "ctx.r[%u] = (uint32_t)(((int64_t)(int32_t)ctx.r[%u] * (int32_t)ctx.r[%u]) >> 32);", d, a, b);
        rec(d);
        return true;
    case 11:  // mulhwu
        Emit(o, "ctx.r[%u] = (uint32_t)(((uint64_t)ctx.r[%u] * ctx.r[%u]) >> 32);", d, a, b);
        rec(d);
        return true;
    case 491:  // divw
        if (OE(raw))
            Emit(o, "ctx.xer_ov = ctx.r[%u] == 0 || (ctx.r[%u] == 0x80000000u && ctx.r[%u] == 0xFFFFFFFFu); ctx.xer_so |= ctx.xer_ov;", b, a, b);
        Emit(o, "ctx.r[%u] = ppc_divw(ctx.r[%u], ctx.r[%u]);", d, a, b);
        rec(d);
        return true;
    case 459:  // divwu
        if (OE(raw)) Emit(o, "ctx.xer_ov = ctx.r[%u] == 0; ctx.xer_so |= ctx.xer_ov;", b);
        Emit(o, "ctx.r[%u] = ppc_divwu(ctx.r[%u], ctx.r[%u]);", d, a, b);
        rec(d);
        return true;
    }
    return false;
}

// What an instruction is about, when the C++ does not say it: the function called, the variable at an address, the
// number of a constant, or what an "if" compares.
std::string Emitter::Comment(uint32_t pc, uint32_t raw, const KnownValues& values) const {
    const uint32_t op = OPCD(raw), a = RA(raw);
    if (op == 18)
        return names_.Function(dol_.BranchTargetAt(pc, raw));
    if (op == 16 || op == 19)
        return values.Condition(raw);
    const bool load_store = op >= 32 && op <= 55;
    if ((!load_store && op != 14) || a == 0 || !values.Known(a) || dol_.imm_exprs.count(pc))
        return {};
    const uint32_t address = values[a] + uint32_t(SIMM(raw));
    uint32_t constant = 0;
    if (a == 2 && op == 48 && dol_.Read32(address, &constant)) {  // lfs from the constants
        float number = 0;
        std::memcpy(&number, &constant, sizeof(number));
        return Fmt("%g", number);
    }
    const std::string name = names_.Data(address);
    return name.empty() && a == 13 ? Fmt("%08X", address) : name;
}

std::string Emitter::EmitCommented(const Function& f, uint32_t pc, uint32_t raw, const KnownValues& values) {
    std::string code;
    if (!EmitInstruction(f, pc, raw, code)) {
        ++unhandled_;
        Emit(code, "ppc_illegal(ctx, base, 0x%Xu, 0x%08Xu); return;", pc, raw);
    }
    return Beside(code, Comment(pc, raw, values));
}

std::string Emitter::EmitFunction(const Function& f) {
    std::string o;
    o.reserve((f.end - f.start) * 24);
    const std::string known = names_.Function(f.start), file = names_.SourceFile(f.start);
    o += Fmt("// %08X-%08X %s", f.start, f.end, (known.empty() ? f.name : known).c_str());
    o += file.empty() ? "\n" : "  (" + file + ")\n";
    if (const std::string text = names_.Description(f.start); !text.empty())
        o += "// " + text + "\n";
    if (!f.name.empty() && config_.wraps.count(f.name)) {
        // Native wrapper around the recompiled body (code before and after it). Declared here,
        // not in the shared header, so adding one only rebuilds this unit.
        o += Fmt("void wrap_%s(PPCContext& ctx, uint8_t* base);\n", f.name.c_str());
        o += Fmt("PPC_FUNC(%s) {\n\twrap_%s(ctx, base);\n}\n", FuncName(f.start).c_str(), f.name.c_str());
        o += Fmt("PPC_FUNC(%s_orig) {\n", FuncName(f.start).c_str());
    } else {
        o += Fmt("PPC_FUNC(%s) {\n", FuncName(f.start).c_str());
    }

    if (!f.name.empty() && config_.hle.count(f.name)) {
        o += Fmt("\thle_%s(ctx, base);\n}\n\n", f.name.c_str());
        return o;
    }
    if (!f.name.empty() && config_.hooks.count(f.name))
        o += Fmt("\thook_%s(ctx, base);\n", f.name.c_str());

    bool ends_in_transfer = false;
    const uint32_t emit_end = f.emit_end ? f.emit_end : f.end;
    // Which registers hold a single at each label: what every way in agrees on (a jump table: nothing known).
    auto patched = [&](uint32_t pc) {
        return std::any_of(config_.patches.begin(), config_.patches.end(), [&](const auto& p) { return p.first == pc; });
    };
    std::map<uint32_t, uint64_t> at_label;
    bool table = false;
    for (uint32_t pc = f.start; pc < emit_end; pc += 4) {
        uint32_t raw = 0;
        dol_.Read32(pc, &raw);
        table |= OPCD(raw) == 19 && XO10(raw) == 528 && !(raw & 1);
    }
    for (uint32_t l : f.labels)
        at_label[l] = table ? 0 : ~0ull;
    for (bool again = true; again;) {
        again = false;
        uint64_t now = 0;
        auto meet = [&](uint32_t target) {
            const auto it = at_label.find(target);
            if (it != at_label.end() && (it->second & now) != it->second) {
                it->second &= now;
                again = true;
            }
        };
        for (uint32_t pc = f.start; pc < emit_end; pc += 4) {
            uint32_t raw = 0;
            dol_.Read32(pc, &raw);
            if (at_label.count(pc)) {
                meet(pc);
                now = at_label[pc];
            }
            if (patched(pc)) {
                now = 0;
                for (auto& [l, v] : at_label)
                    if (v) v = 0, again = true;
                continue;
            }
            const uint32_t op = OPCD(raw);
            if ((op == 16 || op == 18) && !(raw & 1)) {
                const int32_t off = op == 16 ? int16_t(raw & 0xFFFC) : int32_t((raw & 0x03FFFFFC) << 6) >> 6;
                meet((raw & 2) ? uint32_t(off) : pc + uint32_t(off));
            }
            const bool leaves = (op == 18 && !(raw & 1)) || ((op == 16 || op == 19) && (RD(raw) & 0x14) == 0x14 && !(raw & 1));
            now = leaves ? ~0ull : SinglesAfter(raw, now);  // nothing falls through a jump
        }
    }
    g_singles = 0;
    KnownValues values(config_);
    for (uint32_t pc = f.start; pc < emit_end; pc += 4) {
        uint32_t raw = 0;
        dol_.Read32(pc, &raw);
        if (f.labels.count(pc)) {
            o += Fmt("loc_%08X:\n", pc);
            g_singles = at_label[pc];
            values.Forget();
        }
        int patch = -1;
        for (size_t i = 0; i < config_.patches.size(); ++i)
            if (config_.patches[i].first == pc)
                patch = int(i);
        if (patch >= 0) {
            o += Fmt("\tif (g_ppc_patch_on[%d]) {\n", patch);
            o += Indented(EmitCommented(f, pc, config_.patches[size_t(patch)].second, values));
            o += "\t} else {\n";
            o += Indented(EmitCommented(f, pc, raw, values));
            o += "\t}\n";
        } else {
            o += EmitCommented(f, pc, raw, values);
        }
        values.After(raw, patch >= 0 || dol_.imm_exprs.count(pc));
        g_singles = patch >= 0 ? 0 : SinglesAfter(raw, g_singles);
        // Unconditional transfers that never fall through.
        const uint32_t op = OPCD(raw);
        const bool uncond_b = op == 18 && !(raw & 1);
        const bool uncond_bclr = op == 19 && XO10(raw) == 16 && (RD(raw) & 0x14) == 0x14 && !(raw & 1);
        const bool uncond_bcctr = op == 19 && XO10(raw) == 528 && (RD(raw) & 0x14) == 0x14 && !(raw & 1);
        const bool uncond_bc = op == 16 && (RD(raw) & 0x14) == 0x14 && !(raw & 1);
        ends_in_transfer = uncond_b || uncond_bclr || uncond_bcctr || uncond_bc ||
                           (op == 19 && XO10(raw) == 50);
    }
    if (!ends_in_transfer) {
        // Falls through into the next function.
        if (analysis_.FindStart(emit_end))
            o += Fmt("\t%s(ctx, base);\n", FuncName(emit_end).c_str());
        else
            o += Fmt("\tppc_unresolved_jump(ctx, base, 0x%Xu, 0x%Xu);\n", emit_end - 4, emit_end);
    }
    o += "}\n\n";
    return o;
}

}  // namespace hr
