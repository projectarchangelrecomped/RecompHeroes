// Others > Modifiers > Uncapped combo (uncapped_combo, off = the original game). Ravelcut's idea (PR #52).
// The game pays 2000 for a chain of 5 enemies or more. With the option each enemy past the fifth is worth 250 more. While the
// chain goes on, the total so far is seen through, and a 250 comes in from the right for each enemy. At the end it is solid.
// Numbers over 2000 are in rainbow colours. The enemies a Team Blast destroys do not count. With 2 players it does nothing.
// The total goes in the game's own table, where the 2000 was: the game shows it, pays it and forgets it as always. One place
// is enough: only the end of a chain uses it, its pop-up lasts 2 seconds and a chain does not end before 4.
// Wraps (config/recomp.ini): Exec__14TEnemyScoreManFv, fn_800920E4.
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <iterator>
#include <string>

#include "ppc_recomp_shared.h"
#include "runtime.h"

namespace {
namespace game = sh::game;
using Popups = game::ScorePopups;

constexpr int kEnemiesPaidByGame = 5;
constexpr int kPaidByGame = 2000;
constexpr int kPointsPerEnemy = 250;
constexpr int kMostPoints = INT16_MAX;  // the table's numbers are of 16 bits
constexpr int kBlastTail = 20;          // frames after a Team Blast in which the last enemies it hit are still going

constexpr int kSlideFrames = 16;         // a 250 on its way to the number
constexpr float kSlideFrom = 0.25f;      // where it starts, in screens: a wide screen's HUD centres the lines that pass 0.35
constexpr uint8_t kSeeThrough = 110u;    // the alpha of the number while the chain goes on
constexpr uint8_t kFramesToPlace = 16u;  // the game's own pop-ups come in from the right too

constexpr uint32_t kFramesPerColour = 5u;
constexpr uint8_t kRainbow[][3] = {
    {254, 66, 46},  {254, 95, 46}, {255, 141, 43}, {255, 182, 43}, {249, 218, 68}, {249, 237, 69}, {215, 231, 65}, {127, 231, 65},
    {65, 217, 231}, {2, 132, 246}, {23, 0, 246},   {104, 0, 246},  {150, 0, 246},  {177, 0, 246},  {242, 0, 246},  {246, 0, 168}};
constexpr uint32_t kDigit = 0x700u;  // in g_guest_scratch: a text of one digit

struct Chain {
    int enemies = 0;  // in the last frame
    int counted = 0;  // those that no Team Blast destroyed
    int added = 0;    // those past the fifth whose 250 has reached the number
    int slide = 0;    // frames the next 250 has been on its way

    int past_fifth() const {
        const bool on = sh::g_settings.uncapped_combo && game::mode_switch().two_players() == 0;
        return on ? std::max(0, counted - kEnemiesPaidByGame) : 0;
    }
} s_chain;
bool s_going_on = false;  // the total on screen is that of a chain that has not ended

int Total(int past_fifth) { return std::min(kPaidByGame + past_fifth * kPointsPerEnemy, kMostPoints); }
}  // namespace

// Each frame of the game. A chain ends 4 seconds after its last enemy, with a pop-up.
PPC_EXTERN_FUNC(sub_8011C264_orig);
void wrap_Exec__14TEnemyScoreManFv(PPCContext& ctx, uint8_t* base) {
    static int s_blast_tail = 0;  // frames left
    const auto enemies = game::chain_enemies(ctx.r[3]);
    const int before = enemies;
    for (uint32_t i = 0; i < game::kMaxTeams; ++i)
        if (const game::Team team = game::team(i); team.address != 0u && team.state() == game::TeamState::TeamBlast)
            s_blast_tail = kBlastTail;
    if (s_blast_tail > 0)
        --s_blast_tail;
    else
        s_chain.counted += before - s_chain.enemies;
    s_chain.slide += s_chain.past_fifth() - s_chain.added;  // the more of them waiting, the faster
    if (s_chain.slide >= kSlideFrames) {
        s_chain.slide = 0;
        ++s_chain.added;
    }

    sub_8011C264_orig(ctx, base);
    s_chain.enemies = enemies;
    if (s_chain.enemies != 0)
        return;
    if (before >= kEnemiesPaidByGame)
        Popups::points(Popups::k2000) = int16_t(Total(s_chain.past_fifth()));
    if (s_going_on) {  // the pop-up of the end takes the number's place at once
        const Popups popups{game::team(0).address};
        for (uint32_t i = 0; i < Popups::kMax; ++i)
            if (popups.type(i) == Popups::k2000)
                popups.frames_shown(i) = kFramesToPlace;
    }
    s_chain = {};
}

// Draws the score pop-ups of a team. A chain past the fifth enemy has one there only meanwhile: the game never pays it.
PPC_EXTERN_FUNC(sub_800920E4_orig);
void wrap_fn_800920E4(PPCContext& ctx, uint8_t* base) {
    const Popups popups{ctx.r[3]};
    if (popups.team != game::team(0).address)
        return sub_800920E4_orig(ctx, base);
    uint32_t place = Popups::kMax;
    s_going_on = s_chain.past_fifth() > 0;
    for (uint32_t i = Popups::kMax; i-- > 0u;) {
        if (popups.type(i) == 0u)
            place = i;
        else if (popups.type(i) == Popups::k2000)
            s_going_on = false;  // the last chain's total is still there
    }
    s_going_on = s_going_on && place != Popups::kMax;
    if (!s_going_on)
        return sub_800920E4_orig(ctx, base);
    popups.type(place) = uint8_t(Popups::k2000);
    popups.frames_shown(place) = kFramesToPlace;
    sub_800920E4_orig(ctx, base);
    popups.type(place) = uint8_t(0);
}

// The HUD's text routine (hle.cpp): font, text, HUD text, brush, size. The totals are drawn in the place of the game's
// "2000", a digit at a time, each in its colour: the routine leaves the HUD text's position where the next one goes.
PPC_EXTERN_FUNC(sub_8016E840_orig);
bool sh::DrawComboNumber(PPCContext& ctx, uint8_t* base) {
    if (ctx.r[4] != Popups::text(Popups::k2000))
        return false;
    const int total = s_going_on ? Total(s_chain.added) : int(Popups::points(Popups::k2000));
    if (!s_going_on && total == kPaidByGame)
        return false;
    const uint32_t font = ctx.r[3], brush = ctx.r[6], digit = g_guest_scratch + kDigit;
    const game::HudText hud_text{ctx.r[5]};
    const double size = ctx.f[1];
    uint32_t colour = game::retrace_count() / kFramesPerColour;
    const auto draw = [&](int number) {
        for (const char c : std::to_string(number)) {
            for (uint32_t i = 0; i < 3u && number != kPaidByGame; ++i)
                ppc_st8(base, hud_text.colour() + i, kRainbow[colour % std::size(kRainbow)][i]);
            ++colour;
            ctx.r[3] = brush;
            ctx.r[4] = ctx.r[5] = ctx.r[6] = ctx.r[7] = hud_text.colour();  // its four corners
            sub_8016A4C4(ctx, base);
            ppc_st8(base, digit, uint8_t(c));
            ctx.r[3] = font, ctx.r[4] = digit, ctx.r[5] = hud_text.address, ctx.r[6] = brush;
            ctx.ps1[1] = ctx.f[1] = size;
            sub_8016E840_orig(ctx, base);
        }
    };
    if (!s_going_on) {
        draw(total);
        return true;
    }
    ppc_st8(base, hud_text.alpha(), kSeeThrough);
    draw(total);
    if (s_chain.slide > 0) {
        const float way = float(s_chain.slide) / kSlideFrames;
        hud_text.x() = std::lerp(kSlideFrom, hud_text.x(), way);
        ppc_st8(base, hud_text.alpha(), uint8_t(255.0f * way));
        draw(kPointsPerEnemy);
    }
    return true;
}
