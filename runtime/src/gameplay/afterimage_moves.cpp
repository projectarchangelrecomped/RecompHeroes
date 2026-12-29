// Others > Modifiers > After-image: which moves of the Speed characters leave after-images, the four characters at once.
// How they are drawn is in afterimages.cpp. debugHeroes adds the moves of each character (afterimages_by_character.cpp)
// and a live view of them (afterimage_viewer.cpp).
#include <algorithm>
#include <iterator>

#include <aurora/recomp_bridge.h>

#include "ppc_recomp_shared.h"
#include "afterimages.h"

namespace sh {
using game::Character;
using game::Move;

namespace {
bool g_after_homing[game::kMaxCharacters];  // by Character::slot

void RememberHoming(Character who) {
    static Move s_before[game::kMaxCharacters];
    const uint32_t slot = who.slot() % game::kMaxCharacters;
    const Move move = who.move();
    g_after_homing[slot] = move == Move::Jump && (g_after_homing[slot] || s_before[slot] == Move::HomingAttack);
    s_before[slot] = move;
}

struct SpeedMove {
    int* on;
    bool (*now)(Character who);
    const char *name, *about;  // in the menu
};
constexpr SpeedMove kMoves[] = {
    {&g_settings.after_image_ground_trick, InJumpTrick, "Truco desde el suelo",
     "Sonic, Shadow, Amy y Espio dejan siluetas en los trucos de la opción Trucos desde el suelo."},
    {&g_settings.after_image_light_dash, [](Character who) { return who.move() == Move::LightDash; }, "Light Speed Dash",
     "Sonic, Shadow, Amy y Espio dejan siluetas en la carrera que sigue una fila de anillos."},
    {&g_settings.after_image_homing_attack, [](Character who) { return who.move() == Move::HomingAttack; }, "Homing Attack",
     "Sonic, Shadow, Amy y Espio dejan siluetas mientras van hacia el enemigo."},
    {&g_settings.after_image_after_homing,
     [](Character who) { return afterimages::AfterHoming(who) && afterimages::DoesATrick(who); }, "Después del Homing Attack",
     "Sonic, Shadow, Amy y Espio dejan siluetas en los trucos que hacen en el aire al darle a un enemigo."},
};
}  // namespace

bool afterimages::DoesATrick(Character who) {
    constexpr uint16_t kFirstTrick = 0x5D, kLastTrick = 0x5F;  // animations
    return who.move() == Move::Jump && who.animation() >= kFirstTrick && who.animation() <= kLastTrick;
}
bool afterimages::AfterHoming(Character who) { return g_after_homing[who.slot() % game::kMaxCharacters]; }

void AfterImageMovesFrame() {
    for (uint32_t slot = 0; slot < game::kMaxCharacters; ++slot) {
        const Character who = game::character(slot);
        if (who.address == 0u || who.id() >= afterimages::kCharacters)
            continue;
        RememberHoming(who);
#ifdef SH_DEBUG_TOOLS
        if (afterimages::ByCharacter(who))
            continue;
#endif
        if (who.type() == game::CharacterType::Speed &&
            std::any_of(std::begin(kMoves), std::end(kMoves), [&](const SpeedMove& m) { return *m.on != 0 && m.now(who); }))
            AfterImages(who, g_settings.after_image_looks[g_settings.after_image_glow != 0], g_settings.after_image_type != 0);
    }
}

const AuroraAfterImages* AfterImagesMenu() {
    static const auto look = [](AfterImageLook& l) {
        return AuroraAfterImageLook{&l.copies, &l.frames_apart, &l.newest, &l.oldest, &l.whole_at, &l.fade_ms, &l.own_colour, l.rgb};
    };
    static const AuroraAfterImages s_menu = {
        .type = &g_settings.after_image_type,
        .glow = &g_settings.after_image_glow,
        .looks = {look(g_settings.after_image_looks[0]), look(g_settings.after_image_looks[1])},
        .move_count = int(std::size(kMoves)),
        .move = [](int i) { return AuroraAfterImageMove{kMoves[i].name, kMoves[i].about, kMoves[i].on}; },
#ifdef SH_DEBUG_TOOLS
        .count_of = afterimages::MoveCountOf,
        .move_of = afterimages::MenuMoveOf,
        .view = AfterImageView,
#endif
    };
    return &s_menu;
}
}  // namespace sh
