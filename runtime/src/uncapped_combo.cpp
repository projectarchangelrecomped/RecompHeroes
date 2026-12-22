// Uncapped enemy combo bonus ("Others > Modifiers", off = original game).
// Vanilla TEnemyScoreMan::Exec caps the enemy kill chain at 5 (tier 5 = 2000 pts, "Amazing!").
// With uncapped_combo enabled, manual kills past 5 scale linearly (+500 per extra enemy:
// 6 -> 2500, 7 -> 3000, 8 -> 3500...), while Team Blast kills stay capped at vanilla 2000.
// Audio/voice keeps tier 5 so the 6-entry tables (0x8024EF18 / 0x80239EE8) are never indexed OOB;
// the native HUD popup entry's text pointer is redirected to g_guest_scratch so the exact bonus
// renders in the game's own HUD font.
// Wraps (config/recomp.ini): DestroyEnemy__14TEnemyScoreManFi, Exec__14TEnemyScoreManFv,
// fn_800908C0, fn_80090998, fn_800920E4, fn_8009C2D4, fn_8009D1F8.
#include <algorithm>
#include <cstdint>
#include <cstdio>

#include "ppc_recomp_shared.h"
#include "runtime.h"

namespace {
// Verified guest RAM addresses (G9SE8P NTSC-U).
constexpr uint32_t kTeamArray = 0x80303DC8u;          // 4 team object pointers
constexpr uint32_t kPlayerArray = 0x802AD0D0u;        // up to 8 player object pointers
constexpr uint32_t kScoreBase = 0x80303D54u;          // 4 teams x 3 members x int32
constexpr uint32_t kSfaTrigger = 0x80303D84u;         // 4 x int32 (2 = Team Blast anim)
constexpr uint32_t kActionFlow = 0x8029C328u;         // 0x8029C310 + 0x18 (1/2/3 = stage reset)
constexpr uint32_t kPopupQueue = 0x80304418u;         // 16 x 0x14 ({x,y,rgba,char*,scale})
constexpr uint32_t kPopupCountSdaOff = 0xFFFF96ECu;   // sda offset -> popup queue count
constexpr uint32_t kModeSwitchSdaOff = 0xFFFF9420u;   // sda offset -> MODESWITCH*

constexpr uint32_t kPlayerTeamNoOff = 0x25Cu;         // int8_t team_no
constexpr uint32_t kTeamNoOff = 0x38u;                // int8_t team_no
constexpr uint32_t kTeamStateOff = 0x154u;            // int32_t (9 = Team Blast anim)
constexpr uint32_t kTeamBlastWaveOff = 0x21Cu;        // int8_t != 0 during blast hit wave
constexpr uint32_t kTeamBonusTierOff = 0x24Cu;        // 8 x int8_t
constexpr uint32_t kTeamBonusTimerOff = 0x254u;       // 8 x int8_t
constexpr uint32_t kTeamBonusMemberOff = 0x25Cu;      // 8 x int8_t

constexpr uint32_t kMaxPlayers = 8u;
constexpr uint32_t kMaxTeams = 4u;
constexpr uint32_t kMaxMembers = 3u;
constexpr uint32_t kMaxSlots = 8u;
constexpr uint32_t kMaxPopups = 16u;
constexpr int32_t kMaxScore = 9999999;
constexpr int32_t kVanillaCapKills = 5;
constexpr int32_t kVanillaCapBonus = 2000;
constexpr int32_t kExtraBonusPerKill = 500;
constexpr uint32_t kBlastGraceFrames = 20u;           // ~0.33 s after blast wave ends

// g_guest_scratch layout (main_menu_cards uses 0x000..0x3B0, options_hex uses 0x400..0x5A0).
constexpr uint32_t kScComboBase = 0x700u;             // 4 teams x 8 slots x 16 B = 0x200 B
constexpr uint32_t kScComboStride = 16u;
static_assert(kScComboBase + kMaxTeams * kMaxSlots * kScComboStride <= sh::kGuestScratchSize,
              "combo strings exceed g_guest_scratch");

uint32_t g_frame_counter = 0;
uint32_t g_last_blast_frame[kMaxTeams] = {};
int32_t g_chain_manual_kills = 0;
int32_t g_pending_bonus[kMaxTeams] = {};
uint32_t g_team_ptr[kMaxTeams] = {};
int32_t g_slot_bonus[kMaxTeams][kMaxSlots] = {};

bool IsRam(uint32_t ea, uint32_t size) {
    return sh::IsGuestRam(ea, size) && sh::GuestPtr(ea, size) != nullptr;
}

uint32_t ComboStringEa(uint32_t team_no, uint32_t slot) {
    return sh::g_guest_scratch + kScComboBase + (team_no * kMaxSlots + slot) * kScComboStride;
}

void WriteComboString(uint32_t team_no, uint32_t slot, int32_t bonus) {
    if (sh::g_guest_scratch == 0 || team_no >= kMaxTeams || slot >= kMaxSlots)
        return;
    const uint32_t ea = ComboStringEa(team_no, slot);
    if (uint8_t* dst = sh::GuestPtr(ea, kScComboStride))
        std::snprintf(reinterpret_cast<char*>(dst), kScComboStride, "%d", bonus);
}

void AddMemberScoreDelta(uint8_t* base, int32_t team_no, int32_t member, int32_t delta) {
    if (team_no < 0 || uint32_t(team_no) >= kMaxTeams)
        return;
    if (member < 0 || uint32_t(member) >= kMaxMembers || delta <= 0)
        return;
    const uint32_t ea = kScoreBase + uint32_t(team_no) * 0xCu + uint32_t(member) * 4u;
    int64_t score = int64_t(int32_t(ppc_ld32(base, ea))) + int64_t(delta);
    if (score < 0)
        score = 0;
    if (score > kMaxScore)
        score = kMaxScore;
    ppc_st32(base, ea, uint32_t(int32_t(score)));
}

int32_t TeamNoFromPlayerIdx(uint8_t* base, uint32_t player_idx) {
    if (player_idx >= kMaxPlayers)
        return -1;
    const uint32_t player = ppc_ld32(base, kPlayerArray + player_idx * 4u);
    if (!IsRam(player, kPlayerTeamNoOff + 1u))
        return -1;
    const int32_t team_no = int8_t(ppc_ld8(base, player + kPlayerTeamNoOff));
    return (team_no >= 0 && uint32_t(team_no) < kMaxTeams) ? team_no : -1;
}

bool IsBlastActiveNow(uint8_t* base, uint32_t team, uint32_t team_no) {
    if (ppc_ld8(base, team + kTeamBlastWaveOff) != 0u)
        return true;
    if (int32_t(ppc_ld32(base, kSfaTrigger + team_no * 4u)) == 2)
        return true;
    return int32_t(ppc_ld32(base, team + kTeamStateOff)) == 9;
}

bool IsTeamBlastKill(uint8_t* base, uint32_t team_no) {
    if (team_no >= kMaxTeams)
        return false;
    const uint32_t team = ppc_ld32(base, kTeamArray + team_no * 4u);
    if (IsRam(team, kTeamBlastWaveOff + 1u) && IsBlastActiveNow(base, team, team_no))
        return true;
    return g_last_blast_frame[team_no] != 0u &&
           g_frame_counter - g_last_blast_frame[team_no] <= kBlastGraceFrames;
}

void ResetAllState() {
    g_chain_manual_kills = 0;
    for (uint32_t t = 0; t < kMaxTeams; ++t) {
        g_last_blast_frame[t] = 0u;
        g_pending_bonus[t] = 0;
        g_team_ptr[t] = 0u;
        for (uint32_t s = 0; s < kMaxSlots; ++s)
            g_slot_bonus[t][s] = 0;
    }
}

void FlushBonusQueueWrapper(PPCContext& ctx, uint8_t* base, void (*orig_fn)(PPCContext&, uint8_t*)) {
    const uint32_t team = ctx.r[3];
    int32_t team_no = -1;
    int8_t tier[kMaxSlots] = {};
    int8_t member[kMaxSlots] = {};
    int32_t old_bonus[kMaxSlots] = {};
    if (IsRam(team, kTeamBonusMemberOff + kMaxSlots)) {
        const int32_t tn = int8_t(ppc_ld8(base, team + kTeamNoOff));
        if (tn >= 0 && uint32_t(tn) < kMaxTeams && g_team_ptr[tn] == team) {
            team_no = tn;
            for (uint32_t i = 0; i < kMaxSlots; ++i) {
                tier[i] = int8_t(ppc_ld8(base, team + kTeamBonusTierOff + i));
                member[i] = int8_t(ppc_ld8(base, team + kTeamBonusMemberOff + i));
                old_bonus[i] = g_slot_bonus[tn][i];
            }
        }
    }
    orig_fn(ctx, base);
    if (team_no >= 0) {
        for (uint32_t i = 0; i < kMaxSlots; ++i) {
            if (tier[i] != 0 && old_bonus[i] > kVanillaCapBonus)
                AddMemberScoreDelta(base, team_no, member[i], old_bonus[i] - kVanillaCapBonus);
            g_slot_bonus[team_no][i] = 0;
        }
    }
}
}  // namespace

namespace sh {
void UncappedComboFrame() {
    ++g_frame_counter;
    if (!StageLoaded()) {
        ResetAllState();
        return;
    }
    for (uint32_t slot = 0; slot < kMaxTeams; ++slot) {
        const uint32_t team = ppc_ld32(sh::g_base, kTeamArray + slot * 4u);
        if (!IsRam(team, kTeamBlastWaveOff + 1u))
            continue;
        const int32_t team_no = int8_t(ppc_ld8(sh::g_base, team + kTeamNoOff));
        if (team_no >= 0 && uint32_t(team_no) < kMaxTeams && IsBlastActiveNow(sh::g_base, team, uint32_t(team_no)))
            g_last_blast_frame[team_no] = g_frame_counter;
    }
}
}  // namespace sh

PPC_EXTERN_FUNC(sub_8011C1DC_orig);
void wrap_DestroyEnemy__14TEnemyScoreManFi(PPCContext& ctx, uint8_t* base) {
    const uint32_t score_man = ctx.r[3];
    if (IsRam(score_man, 0x50u) && int32_t(ppc_ld32(base, score_man + 0x2Cu)) <= 0)
        g_chain_manual_kills = 0;
    const int32_t team_no = TeamNoFromPlayerIdx(base, ctx.r[4]);
    if (team_no >= 0 && !IsTeamBlastKill(base, uint32_t(team_no)))
        ++g_chain_manual_kills;
    sub_8011C1DC_orig(ctx, base);
}

PPC_EXTERN_FUNC(sub_8011C264_orig);
void wrap_Exec__14TEnemyScoreManFv(PPCContext& ctx, uint8_t* base) {
    const uint32_t score_man = ctx.r[3];
    for (uint32_t t = 0; t < kMaxTeams; ++t)
        g_pending_bonus[t] = 0;
    const int32_t flow = int32_t(ppc_ld32(base, kActionFlow));
    if (flow == 1 || flow == 2 || flow == 3) {
        g_chain_manual_kills = 0;
        sub_8011C264_orig(ctx, base);
        return;
    }
    if (sh::g_settings.uncapped_combo && IsRam(score_man, 0x50u)) {
        const uint32_t ms = ppc_ld32_ram(base, ctx.r[13] + kModeSwitchSdaOff);
        const bool force_flush = IsRam(ms, 0x28u) && int8_t(ppc_ld8(base, ms + 0x22u)) == 1;
        const int32_t timer = int32_t(ppc_ld32(base, score_man + 0x44u));
        const int32_t total_kills = int32_t(ppc_ld32(base, score_man + 0x2Cu));
        if ((force_flush || timer < 0) && total_kills > kVanillaCapKills) {
            const int32_t team_no = TeamNoFromPlayerIdx(base, ppc_ld32(base, score_man + 0x38u));
            const int32_t effective_kills =
                std::max(std::min(total_kills, kVanillaCapKills), std::min(g_chain_manual_kills, total_kills));
            if (team_no >= 0 && effective_kills > kVanillaCapKills) {
                int64_t bonus = int64_t(kVanillaCapBonus) +
                                int64_t(effective_kills - kVanillaCapKills) * int64_t(kExtraBonusPerKill);
                if (bonus > kMaxScore)
                    bonus = kMaxScore;
                g_pending_bonus[team_no] = int32_t(bonus);
            }
        }
    }
    sub_8011C264_orig(ctx, base);
    for (uint32_t t = 0; t < kMaxTeams; ++t)
        g_pending_bonus[t] = 0;
    if (IsRam(score_man, 0x50u) && int32_t(ppc_ld32(base, score_man + 0x2Cu)) <= 0)
        g_chain_manual_kills = 0;
}

PPC_EXTERN_FUNC(sub_800908C0_orig);
void wrap_fn_800908C0(PPCContext& ctx, uint8_t* base) {
    const uint32_t team = ctx.r[3];
    const int32_t tier = int32_t(ctx.r[5]);
    int32_t team_no = -1;
    int32_t free_slot = -1;
    if (IsRam(team, kTeamBonusMemberOff + kMaxSlots)) {
        const int32_t tn = int8_t(ppc_ld8(base, team + kTeamNoOff));
        if (tn >= 0 && uint32_t(tn) < kMaxTeams) {
            team_no = tn;
            for (uint32_t i = 0; i < kMaxSlots; ++i) {
                if (int8_t(ppc_ld8(base, team + kTeamBonusTierOff + i)) == 0) {
                    free_slot = int32_t(i);
                    break;
                }
            }
        }
    }
    sub_800908C0_orig(ctx, base);
    if (team_no < 0)
        return;
    if (g_team_ptr[team_no] != team) {
        g_team_ptr[team_no] = team;
        for (uint32_t i = 0; i < kMaxSlots; ++i)
            g_slot_bonus[team_no][i] = 0;
    }
    if (ctx.r[3] == 1u && free_slot >= 0 && uint32_t(free_slot) < kMaxSlots) {
        if (tier == kVanillaCapKills && g_pending_bonus[team_no] > kVanillaCapBonus) {
            g_slot_bonus[team_no][free_slot] = g_pending_bonus[team_no];
            WriteComboString(uint32_t(team_no), uint32_t(free_slot), g_pending_bonus[team_no]);
            g_pending_bonus[team_no] = 0;
        } else {
            g_slot_bonus[team_no][free_slot] = 0;
        }
    }
}

PPC_EXTERN_FUNC(sub_80090998_orig);
void wrap_fn_80090998(PPCContext& ctx, uint8_t* base) {
    const uint32_t team = ctx.r[3];
    int32_t team_no = -1;
    int8_t tier[kMaxSlots] = {};
    int8_t timer[kMaxSlots] = {};
    int8_t member[kMaxSlots] = {};
    int32_t old_bonus[kMaxSlots] = {};
    if (IsRam(team, kTeamBonusMemberOff + kMaxSlots)) {
        const int32_t tn = int8_t(ppc_ld8(base, team + kTeamNoOff));
        if (tn >= 0 && uint32_t(tn) < kMaxTeams && g_team_ptr[tn] == team) {
            team_no = tn;
            for (uint32_t i = 0; i < kMaxSlots; ++i) {
                tier[i] = int8_t(ppc_ld8(base, team + kTeamBonusTierOff + i));
                timer[i] = int8_t(ppc_ld8(base, team + kTeamBonusTimerOff + i));
                member[i] = int8_t(ppc_ld8(base, team + kTeamBonusMemberOff + i));
                old_bonus[i] = g_slot_bonus[tn][i];
            }
        }
    }
    sub_80090998_orig(ctx, base);
    if (team_no < 0)
        return;
    int32_t next_bonus[kMaxSlots] = {};
    uint32_t dst = 0;
    for (uint32_t i = 0; i < kMaxSlots; ++i) {
        if (tier[i] == 0)
            continue;
        if (int32_t(timer[i]) + 1 >= 0x7F) {
            if (old_bonus[i] > kVanillaCapBonus)
                AddMemberScoreDelta(base, team_no, member[i], old_bonus[i] - kVanillaCapBonus);
        } else {
            next_bonus[dst] = old_bonus[i];
            if (next_bonus[dst] > kVanillaCapBonus && dst != i)
                WriteComboString(uint32_t(team_no), dst, next_bonus[dst]);
            ++dst;
        }
    }
    for (uint32_t i = 0; i < kMaxSlots; ++i)
        g_slot_bonus[team_no][i] = next_bonus[i];
}

PPC_EXTERN_FUNC(sub_8009C2D4_orig);
void wrap_fn_8009C2D4(PPCContext& ctx, uint8_t* base) {
    FlushBonusQueueWrapper(ctx, base, sub_8009C2D4_orig);
}

PPC_EXTERN_FUNC(sub_8009D1F8_orig);
void wrap_fn_8009D1F8(PPCContext& ctx, uint8_t* base) {
    FlushBonusQueueWrapper(ctx, base, sub_8009D1F8_orig);
}

PPC_EXTERN_FUNC(sub_800920E4_orig);
void wrap_fn_800920E4(PPCContext& ctx, uint8_t* base) {
    const uint32_t team = ctx.r[3];
    const uint32_t r13 = ctx.r[13];
    const int32_t before_count = int32_t(ppc_ld32_ram(base, r13 + kPopupCountSdaOff));
    sub_800920E4_orig(ctx, base);
    const int32_t after_count = int32_t(ppc_ld32_ram(base, r13 + kPopupCountSdaOff));
    if (after_count <= before_count || sh::g_guest_scratch == 0 || !IsRam(team, kTeamBonusMemberOff + kMaxSlots))
        return;
    const int32_t team_no = int8_t(ppc_ld8(base, team + kTeamNoOff));
    if (team_no < 0 || uint32_t(team_no) >= kMaxTeams || g_team_ptr[team_no] != team)
        return;
    int32_t pushed = 0;
    for (uint32_t i = 0; i < kMaxSlots; ++i) {
        if (int8_t(ppc_ld8(base, team + kTeamBonusTierOff + i)) == 0) {
            g_slot_bonus[team_no][i] = 0;
            continue;
        }
        const int32_t idx = before_count + pushed++;
        if (idx >= 0 && idx < after_count && uint32_t(idx) < kMaxPopups && g_slot_bonus[team_no][i] > kVanillaCapBonus) {
            WriteComboString(uint32_t(team_no), i, g_slot_bonus[team_no][i]);
            ppc_st32(base, kPopupQueue + uint32_t(idx) * 0x14u + 0x0Cu, ComboStringEa(uint32_t(team_no), i));
        }
    }
}
