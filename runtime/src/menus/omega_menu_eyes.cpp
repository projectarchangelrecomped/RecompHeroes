// Omega's eyes and body lights on menu screens (Otros > Arreglos, nitpick_omega_menu_eyes).
// OMEGA_LOCATOR.DFF in advertise/adv_pl_omega.one is the only menu model using RenderWare's GC
// MultiTexture effect "no_tx_light.mte" (red eyes 255,6,0 and green lights 0,255,0). In gameplay,
// sub_800721F0 and every stage REL call sub_800F46B0(clump) to install sub_800F474C as the
// render callback, copying mat->color into the effect's TEV register before each draw.
// advertiseD (sub_90005D08) skips sub_800F46B0, leaving them stuck at mte_gcn.mtd's white default.
#include <cstdint>
#include <unordered_map>

#include "ppc_recomp_shared.h"
#include "runtime.h"

namespace sh {

namespace {
constexpr uint32_t kNoTxLightName = 0x80259C08u;     // "no_tx_light.mte" in main.dol .rodata
constexpr uint32_t kFindNoTxLightCb = 0x800F47B0u;   // atomic material finder callback
constexpr uint32_t kApplyNoTxLightCb = 0x800F474Cu;  // copies mat->color to TEV blk+0x2E..0x31
constexpr int kMaxMatches = 64;
}  // namespace

void ApplyOmegaMenuEyes(PPCContext& ctx, uint8_t* base, uint32_t character) {
    static uint32_t s_adv_base = 0u;
    static std::unordered_map<uint32_t, int8_t> s_clump_state;  // -1 none, 0 off, 1 on
    static bool s_orig_valid = false;
    static uint8_t s_orig_rgba[4] = {};

    const uint32_t adv_base = g_rel_sec[game::kMenuModule][game::kCode];
    if (adv_base != s_adv_base) {
        s_adv_base = adv_base;
        s_clump_state.clear();
        s_orig_valid = false;
    }
    if (adv_base == 0u || !IsGuestRam(character, 0xC4u))
        return;

    const uint32_t clump = Read32(character + 0xC0u);
    if (!IsGuestRam(clump, 0x30u))
        return;

    const int8_t want = g_settings.nitpick_omega_menu_eyes ? 1 : 0;
    if (auto it = s_clump_state.find(clump); it != s_clump_state.end()) {
        if (it->second == -1 || it->second == want)
            return;
    }

    PPCContext sub = ctx;
    sub.r[1] -= 0x20u;
    const uint32_t arg = sub.r[1] + 8u;
    uint32_t prev = 0u;
    bool found_any = false;

    for (int iter = 0; iter < kMaxMatches; ++iter) {
        Write32(arg + 0u, 0u);
        Write32(arg + 4u, prev);
        Write32(arg + 8u, kNoTxLightName);
        sub.r[3] = clump;
        sub.r[4] = kFindNoTxLightCb;
        sub.r[5] = arg;
        sub_8014FFBC(sub, base);  // RpClumpForAllAtomics

        const uint32_t mat = Read32(arg + 0u);
        if (!IsGuestRam(mat, 0x20u))
            break;

        found_any = true;
        prev = mat;

        sub.r[3] = mat;
        sub.r[4] = 6u;
        sub_80146BC8(sub, base);  // RpMaterialGetMultiTexture
        const uint32_t mt = sub.r[3];
        if (!IsGuestRam(mt, 0x38u))
            continue;

        sub.r[3] = mt;
        sub_80146918(sub, base);  // RpMultiTextureGetEffect
        const uint32_t eff = sub.r[3];
        if (IsGuestRam(eff, 0x64u)) {
            sub.r[3] = eff;
            sub_801439D8(sub, base);  // effect data block (eff + 0x30)
            const uint32_t blk = sub.r[3];
            if (IsGuestRam(blk, 0x34u)) {
                if (!s_orig_valid) {
                    for (uint32_t i = 0; i < 4u; ++i)
                        s_orig_rgba[i] = uint8_t(ppc_ld8(base, blk + 0x2Eu + i));
                    s_orig_valid = true;
                }
                if (want == 0) {
                    for (uint32_t i = 0; i < 4u; ++i)
                        ppc_st8(base, blk + 0x2Eu + i, s_orig_rgba[i]);
                }
            }
        }

        sub.r[3] = mt;
        sub.r[4] = want != 0 ? kApplyNoTxLightCb : 0u;
        sub.r[5] = 0u;
        sub.r[6] = 0u;
        sub_80145EF8(sub, base);  // RpMultiTextureSetRenderCallBack
    }

    s_clump_state[clump] = found_any ? want : -1;
}

}  // namespace sh
