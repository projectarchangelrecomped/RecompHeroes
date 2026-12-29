// Team Blast capsules as Homing Attack targets ("Otros", off = the original game). From PR #14 (Ravelcut).
// Wraps (config/recomp.ini): Init__7C_COLLIFP8CCL_INFOiUc, fn_8003BF04.
#include <algorithm>
#include <bit>
#include <cstdint>
#include <mutex>
#include <vector>

#include "ppc_recomp_shared.h"
#include "runtime.h"

// Team Blast capsules, one of the items of the stages, come in two shapes, each with a collider the others do not have:
// - Balloons (TObjItembaloon / TObjScrollItembaloon): a sphere, made without the flag of a Homing Attack target.
// - Boxes on the ground (TObjItembox): they are targets, unless the stage's placement data says HOMING : OFF.
//   ItemboxPlayer still takes the flag away when the box is inside a cage or a wall.
// nitpick_team_blast_homing sets the flag on both (and clears HOMING : OFF); turning it off restores them.
namespace {
namespace game = sh::game;
constexpr uint8_t kTeamBlastItem = 7u;  // index in the game's item_table

// The numbers are compared as bits: exactly these and no others.
constexpr uint32_t Bits(float number) { return std::bit_cast<uint32_t>(number); }

// CCL_INFO: the shape of a collider and what it does. What each `damage` and `attributes` value means is not known:
// they are here to tell these colliders from others.
struct ColliderInfo {
    static constexpr uint32_t kSize = 0x30u;
    uint32_t address;

    game::Value<uint8_t> kind() const { return {address}; }
    game::Value<uint8_t> form() const { return {address + 1u}; }  // 0 sphere
    game::Value<uint8_t> push() const { return {address + 2u}; }
    game::Value<uint8_t> damage() const { return {address + 3u}; }
    game::Value<uint32_t> attributes() const { return {address + 4u}; }
    game::Vec3 centre() const { return {address + 8u}; }
    game::Value<uint32_t> radius() const { return {address + 0x14u}; }  // float, as bits

    bool Is(uint8_t a_kind, uint32_t an_attributes) const {
        return kind() == a_kind && form() == 0u && push() == 0xFFu && damage() == 0xE0u && attributes() == an_attributes;
    }
    bool IsBalloon() const { return Is(0u, 0x00008000u); }
    bool IsBalloonSphere() const {
        return centre().bits(0) == 0u && centre().bits(1) == 0u && centre().bits(2) == 0u && radius() == Bits(12.0f);
    }
    bool IsBox() const {
        return Is(21u, 0u) && centre().bits(0) == 0u && centre().bits(1) == Bits(9.0f) && centre().bits(2) == 0u &&
               radius() == Bits(8.0f);
    }
};

// The two bytes a stage's placement data (SETDATA) has for an item.
struct ItemParam {
    static constexpr uint32_t kSize = 2u;
    uint32_t address;

    game::Value<uint8_t> item() const { return {address}; }
    game::Value<uint8_t> homing_off() const { return {address + 1u}; }  // not 0: HOMING : OFF
};

// C_COLLI: the collider of an object, and what is next to it in the item objects.
struct Collider {
    static constexpr uint32_t kSize = 0x89u;
    static constexpr uint32_t kBalloonList = 4u, kBoxList = 5u;
    static constexpr uint16_t kHomingTarget = 0x40u;
    static constexpr uint32_t kInBox = 0x30u, kBoxSize = 0xF0u;  // where it is in a TObjItembox, and the box's size
    static constexpr uint32_t kSetDataSize = 0x30u;
    uint32_t address;

    game::Value<uint16_t> list() const { return {address}; }
    game::Value<uint16_t> flags() const { return {address + 0x8u}; }
    game::Value<uint16_t> count() const { return {address + 0xAu}; }
    game::Value<uint32_t> info() const { return {address + 0x10u}; }
    game::Value<uint8_t> item() const { return {address + 0x88u}; }
    // In boxes only:
    game::Value<uint32_t> homing_off() const { return {address + 0xBCu}; }  // copy of ItemParam's
    game::Value<uint32_t> setdata() const { return {address - 0x8u}; }
};
game::Value<uint32_t> setdata_param(uint32_t setdata) { return {setdata + 0x2Cu}; }

struct TeamBlastItembox {
    uint32_t colli;
    uint32_t param_ea;
    uint8_t homing_off;  // the box's own ItemParam::homing_off (non-zero, else it is not tracked)
};

std::mutex g_tb_mutex;
std::vector<uint32_t> g_tb_balloon_collis;
std::vector<TeamBlastItembox> g_tb_itemboxes;

bool IsValidGuestPtr(uint32_t ea, uint32_t size) {
    return sh::IsGuestRam(ea) && sh::GuestPtr(ea, size) != nullptr;
}

bool IsTeamBlastBalloonInit(Collider collider, ColliderInfo info, uint32_t count, uint32_t list) {
    return list == Collider::kBalloonList && count == 1u && IsValidGuestPtr(collider.address, Collider::kSize) &&
           IsValidGuestPtr(info.address, ColliderInfo::kSize) && info.IsBalloon() && info.IsBalloonSphere() &&
           collider.item() == kTeamBlastItem;
}

// Whether the collider kept is still one: its object may be gone, and something else in its place.
bool IsLiveTeamBlastBalloon(Collider collider) {
    if (!IsValidGuestPtr(collider.address, Collider::kSize))
        return false;
    if (collider.list() != Collider::kBalloonList || collider.count() != 1u)
        return false;
    const ColliderInfo info{collider.info()};
    if (!IsValidGuestPtr(info.address, ColliderInfo::kSize) || !info.IsBalloon())
        return false;
    return collider.item() == kTeamBlastItem;
}

bool IsInsideBox(Collider collider) {
    return collider.address >= sh::kGuestRamStart + Collider::kInBox &&
           IsValidGuestPtr(collider.address - Collider::kInBox, Collider::kBoxSize);
}

bool IsLiveTeamBlastItembox(Collider collider, uint32_t param_ea) {
    if (!IsInsideBox(collider))
        return false;
    if (collider.list() != Collider::kBoxList || collider.count() != 1u)
        return false;
    const ColliderInfo info{collider.info()};
    if (!IsValidGuestPtr(info.address, ColliderInfo::kSize) || !info.IsBox())
        return false;
    if (collider.item() != kTeamBlastItem)
        return false;
    const uint32_t setdata = collider.setdata();
    return IsValidGuestPtr(setdata, Collider::kSetDataSize) && setdata_param(setdata) == param_ea;
}

// The placement data of a box that is being made with this collider; address 0 if it is not a Team Blast box.
ItemParam TeamBlastBoxParam(Collider collider, ColliderInfo info, uint32_t count, uint32_t list) {
    if (list != Collider::kBoxList || count != 1u || !IsInsideBox(collider) ||
        !IsValidGuestPtr(info.address, ColliderInfo::kSize) || !info.IsBox() || collider.item() != kTeamBlastItem)
        return {0u};
    const uint32_t setdata = collider.setdata();
    if (!IsValidGuestPtr(setdata, Collider::kSetDataSize))
        return {0u};
    const ItemParam param{setdata_param(setdata)};
    return {IsValidGuestPtr(param.address, ItemParam::kSize) && param.item() == kTeamBlastItem ? param.address : 0u};
}

// The game keeps a signed byte in 4.
uint32_t AsGameCopy(uint8_t homing_off) { return uint32_t(int32_t(int8_t(homing_off))); }

constexpr uint32_t kInitFailed = 0xFFFFFFFFu;
}  // namespace

// Makes an object's collider: a balloon with a Team Blast becomes a Homing Attack target.
PPC_EXTERN_FUNC(sub_8003C200_orig);
void wrap_Init__7C_COLLIFP8CCL_INFOiUc(PPCContext& ctx, uint8_t* base) {
    const Collider collider{uint32_t(ctx.r[3])};
    const ColliderInfo info{uint32_t(ctx.r[4])};
    const uint32_t count = ctx.r[5], list = ctx.r[6];
    const bool is_tb = IsTeamBlastBalloonInit(collider, info, count, list);
    sub_8003C200_orig(ctx, base);
    if (is_tb && ctx.r[3] != kInitFailed) {
        {
            std::lock_guard<std::mutex> lock(g_tb_mutex);
            if (std::find(g_tb_balloon_collis.begin(), g_tb_balloon_collis.end(), collider.address) ==
                g_tb_balloon_collis.end())
                g_tb_balloon_collis.push_back(collider.address);
        }
        if (sh::g_settings.nitpick_team_blast_homing)
            collider.flags() = uint16_t(collider.flags() | Collider::kHomingTarget);
    }
}

// Another way to make a collider, the one the item boxes use: HOMING : OFF cleared in a Team Blast box.
PPC_EXTERN_FUNC(sub_8003BF04_orig);
void wrap_fn_8003BF04(PPCContext& ctx, uint8_t* base) {
    const Collider collider{uint32_t(ctx.r[3])};
    const ColliderInfo info{uint32_t(ctx.r[4])};
    const uint32_t count = ctx.r[5], list = ctx.r[6];
    const ItemParam param = TeamBlastBoxParam(collider, info, count, list);
    const bool is_tb_box = param.address != 0u;
    sub_8003BF04_orig(ctx, base);
    if (is_tb_box && ctx.r[3] != kInitFailed) {
        uint8_t homing_off = 0u;
        {
            std::lock_guard<std::mutex> lock(g_tb_mutex);
            auto it = std::find_if(g_tb_itemboxes.begin(), g_tb_itemboxes.end(),
                                   [param](const TeamBlastItembox& e) { return e.param_ea == param.address; });
            if (it != g_tb_itemboxes.end()) {
                it->colli = collider.address;
                homing_off = it->homing_off;
            } else {
                homing_off = param.homing_off();
                if (homing_off != 0u)
                    g_tb_itemboxes.push_back({collider.address, param.address, homing_off});
            }
        }
        if (homing_off != 0u) {
            if (sh::g_settings.nitpick_team_blast_homing) {
                param.homing_off() = 0u;
                collider.homing_off() = 0u;
            } else {
                param.homing_off() = homing_off;
                collider.homing_off() = AsGameCopy(homing_off);
            }
        }
    }
}

namespace {
// No stage linked: the tracked colliders are gone with it.
void ForgetAll() {
    std::lock_guard<std::mutex> lock(g_tb_mutex);
    g_tb_balloon_collis.clear();
    g_tb_itemboxes.clear();
}
}  // namespace

void sh::ApplyTeamBlastHoming() {
    if (!sh::StageLoaded()) {
        ForgetAll();
        return;
    }
    const bool on = sh::g_settings.nitpick_team_blast_homing;
    std::lock_guard<std::mutex> lock(g_tb_mutex);
    for (size_t i = 0; i < g_tb_balloon_collis.size();) {
        const Collider collider{g_tb_balloon_collis[i]};
        if (!IsLiveTeamBlastBalloon(collider)) {
            g_tb_balloon_collis[i] = g_tb_balloon_collis.back();
            g_tb_balloon_collis.pop_back();
            continue;
        }
        const uint16_t flags = collider.flags();
        collider.flags() = uint16_t(on ? (flags | Collider::kHomingTarget) : (flags & ~Collider::kHomingTarget));
        ++i;
    }
    for (size_t i = 0; i < g_tb_itemboxes.size();) {
        TeamBlastItembox& entry = g_tb_itemboxes[i];
        const ItemParam param{entry.param_ea};
        if (!IsValidGuestPtr(param.address, ItemParam::kSize) || param.item() != kTeamBlastItem) {
            g_tb_itemboxes[i] = g_tb_itemboxes.back();
            g_tb_itemboxes.pop_back();
            continue;
        }
        param.homing_off() = on ? 0u : entry.homing_off;
        const Collider collider{entry.colli};
        if (entry.colli != 0u && IsLiveTeamBlastItembox(collider, entry.param_ea)) {
            collider.homing_off() = on ? 0u : AsGameCopy(entry.homing_off);
            if (!on)
                collider.flags() = uint16_t(collider.flags() & ~Collider::kHomingTarget);
        } else {
            entry.colli = 0u;
        }
        ++i;
    }
}

void sh::TeamBlastHomingUnlinked() {
    if (!sh::StageLoaded())
        ForgetAll();
}

// Formation gates during a Team Blast ("Otros", off = the original game). In the original game a
// Team Blast performed next to a formation gate makes the gate change the team's formation during
// the blast's animation, and the blast never ends: black background, no control, the music does
// not return. TObjFormGateSub::Exec (every stage REL) asks the team for the new formation through
// fn_80091830(team, formation). With the option on the request is ignored during the blast's
// animation and for kGateGraceFrames after it; not in the timed part afterwards (the bar at the top
// draining, the team back to normal): gates work there.
namespace {
constexpr uint32_t kTeamSize = 0x160u;  // enough of it for the fields used here
constexpr uint32_t kGateGraceFrames = 45;  // 0.75 s of game frames
uint32_t g_gate_frame = 0;
uint32_t g_blast_anim_frame[game::kMaxTeams] = {};  // last game frame each team's blast animation ran (0 never)

bool BlastAnimating(game::Team team, uint32_t player) {
    return game::team_blast_phase(player) == game::BlastPhase::Starting || team.state() == game::TeamState::TeamBlast;
}
}  // namespace

namespace sh {
// Once per game frame (hle.cpp): notes the frames where a team's Team Blast animation runs.
void TeamBlastGateFrame() {
    ++g_gate_frame;
    if (!g_settings.nitpick_team_blast_gate)
        return;
    for (uint32_t slot = 0; slot < game::kMaxTeams; ++slot) {
        const game::Team team = game::team(slot);
        if (!IsValidGuestPtr(team.address, kTeamSize))
            continue;
        const uint32_t player = team.player();
        if (player < game::kMaxTeams && BlastAnimating(team, player))
            g_blast_anim_frame[player] = g_gate_frame;
    }
}
}  // namespace sh

// RequestFormation(team, formation).
PPC_EXTERN_FUNC(sub_80091830_orig);
void wrap_fn_80091830(PPCContext& ctx, uint8_t* base) {
    if (sh::g_settings.nitpick_team_blast_gate) {
        const game::Team team{uint32_t(ctx.r[3])};
        if (IsValidGuestPtr(team.address, kTeamSize)) {
            const uint32_t player = team.player();
            if (player < game::kMaxTeams &&
                (BlastAnimating(team, player) || (g_blast_anim_frame[player] != 0 &&
                                                  g_gate_frame - g_blast_anim_frame[player] <= kGateGraceFrames)))
                return;
        }
    }
    sub_80091830_orig(ctx, base);
}
