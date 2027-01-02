// Optional shoulder-button (L/R, LB/RB, L1/R1, Q/E) team switching in the Challenge menu
// (Otros > Comodidad, challenge_shoulder_team). Aurora's menu scheme already maps shoulder bumpers
// across all controllers to PAD_TRIGGER_L / PAD_TRIGGER_R, and the game's repeat mask includes both.
#include <cstdint>

#include "ppc_recomp_shared.h"
#include "runtime.h"

PPC_EXTERN_FUNC(sub_90009F0C_orig);

namespace sh {
namespace {
constexpr uint32_t kModeStages = 5u;
constexpr uint32_t kSoundPtr = 0x8042C388u;
constexpr uint32_t kCursorSe = 0xE007u;  // 0x10000 - 0x1FF9, matching sub_90009F0C
constexpr uint32_t kTeamCursorOffset = 0x10Cu;
constexpr uint32_t kTeamOffset = 0x228u;
constexpr uint32_t kModeOffset = 0x28u;
constexpr uint32_t kNextModeOffset = 0x2Cu;

uint32_t Call3(PPCContext& ctx, uint8_t* base, void (*fn)(PPCContext&, uint8_t*),
               uint32_t a0, uint32_t a1 = 0u, uint32_t a2 = 0u, uint32_t a3 = 0u) {
    const PPCContext saved = ctx;
    ctx.r[3] = a0;
    ctx.r[4] = a1;
    ctx.r[5] = a2;
    ctx.r[6] = a3;
    ctx.lr = 0u;
    fn(ctx, base);
    const uint32_t ret = uint32_t(ctx.r[3]);
    ctx = saved;
    return ret;
}
}  // namespace
}  // namespace sh

void wrap_fn_1_9E20(PPCContext& ctx, uint8_t* base) {
    const uint32_t screen = ctx.r[3];
    const uint32_t next_mode_before = sh::Read32(screen + sh::kNextModeOffset);
    const uint32_t team_before = sh::Read32(screen + sh::kTeamOffset);
    sub_90009F0C_orig(ctx, base);

    if (!sh::g_settings.challenge_shoulder_team)
        return;
    if (sh::Read32(screen + sh::kModeOffset) != sh::kModeStages)
        return;
    if (sh::Read32(screen + sh::kNextModeOffset) != next_mode_before)
        return;
    if (sh::Read32(screen + sh::kTeamOffset) != team_before)
        return;

    const sh::game::MenuCursor cursor{screen + sh::kTeamCursorOffset};
    if (uint32_t(cursor.count()) <= 1u)
        return;

    const bool left =
        sh::Call3(ctx, base, sub_800A92E0, sh::game::menu_host().address, sh::game::button::L, 0xFFFFFFFFu) != 0u;
    const bool right =
        !left && sh::Call3(ctx, base, sub_800A92E0, sh::game::menu_host().address, sh::game::button::R, 0xFFFFFFFFu) != 0u;
    const int32_t dir = left ? -1 : (right ? 1 : 0);
    if (dir == 0)
        return;

    cursor.index() = uint32_t(int32_t(uint32_t(cursor.index())) + dir);
    sh::Call3(ctx, base, sub_90011B24, cursor.address);
    const int32_t idx = int32_t(uint32_t(cursor.index()));
    if (idx < 0 || uint32_t(idx) >= uint32_t(cursor.count()))
        return;

    const uint32_t next_team = uint32_t(cursor.choice(uint32_t(idx)));
    if (next_team == team_before)
        return;

    if (const uint32_t snd = sh::Read32(sh::kSoundPtr); snd != 0u)
        sh::Call3(ctx, base, sub_800B52E8, snd, sh::kCursorSe, 0u, 0u);
    sh::Call3(ctx, base, dir < 0 ? sub_90009BAC : sub_90009BD8, screen);
    sh::Call3(ctx, base, sub_90009CE4, screen, next_team);
}
