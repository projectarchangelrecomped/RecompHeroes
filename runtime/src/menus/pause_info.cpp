// In-stage pause menu progress panel: reads verified guest RAM state and pushes it to Aurora.
#include <algorithm>
#include <cstdint>

#include <aurora/recomp_bridge.h>

#include "runtime.h"

extern "C" void aurora_set_pause_info(const AuroraPauseInfo* info);
extern "C" bool aurora_pcmenu_is_open();

namespace sh {
namespace {

constexpr uint32_t kModeSwitchPtr = 0x8042C180u;
constexpr uint32_t kManager = 0x8029C310u;
constexpr uint32_t kTeams = 0x80303DC8u;
constexpr uint32_t kScore = 0x80303D54u;
constexpr uint32_t kGameTime = 0x8042C2FBu;
constexpr uint32_t kSave = 0x803E774Cu;

// Verified in CheckScoreRank (sub_8012D780) and CheckTimeRank (sub_8012D4C4).
constexpr uint32_t kScoreNormTbl = 0x8028A2C0u;
constexpr uint32_t kScoreExtraTbl = 0x8028A4DCu;
constexpr uint32_t kTimeNormTbl = 0x8028A608u;
constexpr uint32_t kTimeExtraTbl = 0x8028A74Cu;

void ReadARankTarget(AuroraPauseInfo& out) {
    if (out.team_id < 0 || out.team_id >= 4)
        return;
    const uint32_t tid = uint32_t(out.team_id);
    if (out.mission == 0) {
        for (uint32_t i = 0; i < 15u; ++i) {
            const uint32_t e = kScoreNormTbl + i * 0x24u;
            if (int32_t(Read32(e)) == out.stage_id) {
                const int32_t val = int32_t(int16_t(Read16(e + 4u + tid * 8u + 6u))) * 100;
                if (val > 0) {
                    out.target_kind = 1;
                    out.target_score = val;
                }
                return;
            }
        }
        for (uint32_t i = 0; i < 9u; ++i) {
            const uint32_t e = kTimeNormTbl + i * 0x24u;
            if (int32_t(Read32(e)) == out.stage_id) {
                const uint32_t off = e + 4u + tid * 8u + 6u;
                const int32_t mm = int8_t(GuestPtr(off)[0]);
                const int32_t ss = int8_t(GuestPtr(off + 1u)[0]);
                if (mm > 0 || ss > 0) {
                    out.target_kind = 2;
                    out.target_time_min = mm;
                    out.target_time_sec = ss;
                }
                return;
            }
        }
    } else if (out.mission == 1) {
        if (out.team_id == 0 || out.team_id == 3) {
            const uint32_t slot = out.team_id == 0 ? 0u : 1u;
            for (uint32_t i = 0; i < 15u; ++i) {
                const uint32_t e = kScoreExtraTbl + i * 0x14u;
                if (int32_t(Read32(e)) == out.stage_id) {
                    const int32_t val = int32_t(int16_t(Read16(e + 4u + slot * 8u + 6u))) * 100;
                    if (val > 0) {
                        out.target_kind = 1;
                        out.target_score = val;
                    }
                    return;
                }
            }
        } else {
            const uint32_t slot = out.team_id == 1 ? 0u : 1u;
            for (uint32_t i = 0; i < 14u; ++i) {
                const uint32_t e = kTimeExtraTbl + i * 0x14u;
                if (int32_t(Read32(e)) == out.stage_id) {
                    const uint32_t off = e + 4u + slot * 8u + 6u;
                    const int32_t mm = int8_t(GuestPtr(off)[0]);
                    const int32_t ss = int8_t(GuestPtr(off + 1u)[0]);
                    if (mm > 0 || ss > 0) {
                        out.target_kind = 2;
                        out.target_time_min = mm;
                        out.target_time_sec = ss;
                    }
                    return;
                }
            }
        }
    }
}

void ReadSaveProgress(AuroraPauseInfo& out) {
    const uint32_t s = kSave + 0x3Cu;

    // 7 Chaos Emeralds (sub_80116AE4 on kSave + 0x624u).
    uint8_t em_mask = 0;
    for (uint32_t i = 0; i < 7u; ++i) {
        if (Read32(kSave + 0x678u + i * 0xCu) != 0u)
            em_mask |= uint8_t(1u << i);
    }
    out.emeralds_mask = em_mask;

    // Emblems (0..120) & A-Ranks (0..141) matching sub_80117148 / sub_80117274.
    int32_t emblems = 0;
    int32_t a_ranks = 0;
    static constexpr uint32_t kStageRankOffs[8] = {0x1Bu, 0x27u, 0x33u, 0x37u, 0x43u, 0x47u, 0x53u, 0x5Fu};
    for (uint32_t i = 0; i < 14u; ++i) {
        const uint32_t base_s = s + i * 0x50u;
        for (uint32_t off : kStageRankOffs) {
            const int8_t r = int8_t(GuestPtr(base_s + off)[0]);
            if (r != 0)
                ++emblems;
            if (r == 5)
                ++a_ranks;
        }
    }
    static constexpr uint32_t kBossRankOffs[4] = {0x473u, 0x477u, 0x47Bu, 0x47Fu};
    for (uint32_t b = 0; b < 7u; ++b) {
        const uint32_t base_b = s + b * 0x10u;
        bool any = false;
        for (uint32_t off : kBossRankOffs) {
            const int8_t r = int8_t(GuestPtr(base_b + off)[0]);
            if (r != 0)
                any = true;
            if (r == 5)
                ++a_ranks;
        }
        if (any)
            ++emblems;
    }
    const int8_t final_r = int8_t(GuestPtr(s + 0x4E3u)[0]);
    if (final_r != 0)
        ++emblems;
    if (final_r == 5)
        ++a_ranks;
    out.emblems = emblems;
    out.a_ranks = a_ranks;

    // Current stage saved best rank (sub_801173AC).
    out.best_rank = -1;
    if (out.team_id < 0 || out.team_id >= 4)
        return;
    if (out.stage_id >= 2 && out.stage_id <= 15 && out.mission >= 0 && out.mission <= 1) {
        const uint32_t e = s + uint32_t(out.stage_id - 2) * 0x50u + 0x10u;
        uint32_t addr = 0;
        switch (out.team_id) {
        case 0: addr = e + uint32_t(out.mission) * 0xCu + 0xBu; break;
        case 1: addr = e + (out.mission == 0 ? 0x23u : 0x27u); break;
        case 2: addr = e + (out.mission == 0 ? 0x33u : 0x37u); break;
        case 3: addr = e + uint32_t(out.mission) * 0xCu + 0x43u; break;
        }
        out.best_rank = std::clamp<int32_t>(int8_t(GuestPtr(addr)[0]), 0, 5);
    } else if ((out.stage_id >= 16 && out.stage_id <= 22) || out.stage_id == 24) {
        const uint32_t idx = out.stage_id == 24 ? 7u : uint32_t(out.stage_id - 16);
        const uint32_t t = out.stage_id == 24 ? 0u : uint32_t(out.team_id);
        const uint32_t addr = s + 0x470u + idx * 0x10u + t * 4u + 3u;
        out.best_rank = std::clamp<int32_t>(int8_t(GuestPtr(addr)[0]), 0, 5);
    }
}

bool s_was_visible = false;

}  // namespace

void PauseInfoFrame() {
    const uint32_t ms = Read32(kModeSwitchPtr);
    const bool is_2p = IsGuestRam(ms, 0x29u) && int8_t(GuestPtr(ms + 0x1Eu)[0]) != 0;
    const bool show = g_settings.pause_info_panel && !g_cheat_hide_ui &&
                      PauseMenuActive() && !aurora_pcmenu_is_open() && !is_2p;
    if (!show) {
        if (s_was_visible) {
            s_was_visible = false;
            AuroraPauseInfo off{};
            off.visible = false;
            aurora_set_pause_info(&off);
        }
        return;
    }

    AuroraPauseInfo info{};
    info.visible = true;
    info.stage_id = int32_t(Read32(kManager + 0x2Cu));
    info.mission = IsGuestRam(ms, 0x29u) ? int32_t(int8_t(GuestPtr(ms + 0x28u)[0])) : 0;
    info.is_story = IsGuestRam(ms, 0x29u) && GuestPtr(ms + 0x27u)[0] != 0u;
    info.best_rank = -1;
    info.team_id = -1;

    const uint32_t team = Read32(kTeams);
    if (IsGuestRam(team, 0x38u))
        info.team_id = int32_t(Read32(team + 0x34u));

    info.score = int32_t(Read32(kScore) + Read32(kScore + 4u) + Read32(kScore + 8u));
    const uint8_t* t = GuestPtr(kGameTime, 2u);
    if (t != nullptr) {
        info.time_min = int32_t(t[0]);
        info.time_sec = int32_t(t[1]);
    }

    ReadARankTarget(info);
    ReadSaveProgress(info);

    s_was_visible = true;
    aurora_set_pause_info(&info);
}

}  // namespace sh
