// Others > Modifiers > After-image: which moves of the Speed characters leave after-images, the four characters at once.
// How they are drawn is in afterimages.cpp, and the live view of the menu in afterimage_viewer.cpp. debugHeroes adds the
// moves of each character (afterimages_by_character.cpp).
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
    bool (*now)(Character who);
    const char *name, *about;  // in the menu
    afterimages::Acting acting;
};
constexpr SpeedMove kMoves[] = {
    {InJumpTrick, "Truco desde el suelo", "Los trucos de la opción Trucos desde el suelo.",
     {0x5D, 4, 1.66f, true}},
    {[](Character who) { return who.move() == Move::LightDash; }, "Light Speed Dash", "La carrera que sigue una fila de anillos.",
     {0x5A, 10, 0}},
    {[](Character who) { return who.move() == Move::HomingAttack; }, "Homing Attack", "Mientras va hacia el enemigo.",
     {0x09, 9, 0}},
    {[](Character who) { return afterimages::AfterHoming(who) && afterimages::DoesATrick(who); }, "Después del Homing Attack",
     "Los trucos que hace en el aire al darle a un enemigo.", {0x5F, 2, 1.66f, true}},
    {[](Character who) {
         return who.move() == Move::Running && afterimages::RunsAtLeast(who, g_settings.after_image.running_speed);
     },
     "Correr", "Al correr, desde la velocidad mínima de abajo.", {0x08, 6, 0}},
};
constexpr int kMoveCount = int(std::size(kMoves)), kRunning = kMoveCount - 1;
static_assert(std::size(kMoves) == std::size(AfterImageSettings{}.moves));
}  // namespace

bool afterimages::DoesATrick(Character who) {
    return who.move() == Move::Jump && who.in_trick();
}
bool afterimages::RunsAtLeast(Character who, int percent) {
    constexpr float kTopSpeed = 10.0f;  // units a frame: a little over that of the Speed ones on the flat
    return float(who.forward_speed()) * 100.0f >= kTopSpeed * float(percent);
}
bool afterimages::AfterHoming(Character who) { return g_after_homing[who.slot() % game::kMaxCharacters]; }

afterimages::Act afterimages::Running(int type) {
    return {kMoves[kRunning].acting, true, type != 0, g_settings.after_image.looks[type != 0].chosen()};
}
afterimages::Act afterimages::ActOf(int move) {
    const AfterImageSettings& chosen = g_settings.after_image;
    const bool stays = chosen.stays(chosen.moves[move].type);
    return {kMoves[move].acting, chosen.moves[move].on != 0, stays, chosen.looks[stays].chosen()};
}

void AfterImageMovesFrame() {
    for (uint32_t slot = 0; slot < game::kMaxCharacters; ++slot) {
        const Character who = game::character(slot);
        if (who.address == 0u || who.id() >= afterimages::kCharacters)
            continue;
        RememberHoming(who);
        const AfterImageSettings& chosen = g_settings.after_image;
        if (!chosen.on)
            continue;
#ifdef SH_DEBUG_TOOLS
        if (afterimages::ByCharacter(who))
            continue;
#endif
        for (int i = 0; who.type() == game::CharacterType::Speed && i < kMoveCount; ++i)
            if (const auto& move = chosen.moves[i]; move.on != 0 && kMoves[i].now(who)) {
                const bool stays = chosen.stays(move.type);
                AfterImages(who, chosen.looks[stays].chosen(), stays);
                break;
            }
    }
}

const AuroraAfterImages* AfterImagesMenu() {
    static AfterImageSettings& s = g_settings.after_image;
    const auto look = [](AfterImageSettings::Look& l) {
        return AuroraAfterImageLook{&l.glow,  &l.copies, &l.frames_apart, &l.whole_at, &l.fade_ms,
                                    l.newest, l.oldest,  &l.own_colour,   l.rgb};
    };
    static const AuroraAfterImages s_menu = {
        .on = &s.on,
        .type = &s.type,
        .looks = {look(s.looks[0]), look(s.looks[1])},
        .move_count = kMoveCount,
        .move = [](int i) {
            return AuroraAfterImageMove{kMoves[i].name, kMoves[i].about, &s.moves[i].on, &s.moves[i].type, nullptr,
                                        i == kRunning ? &s.running_speed : nullptr};
        },
#ifdef SH_DEBUG_TOOLS
        .count_of = afterimages::MoveCountOf,
        .move_of = afterimages::MenuMoveOf,
#endif
        .view = AfterImageView,
    };
    return &s_menu;
}
}  // namespace sh
