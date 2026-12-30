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
};
constexpr SpeedMove kMoves[] = {
    {InJumpTrick, "Truco desde el suelo", "Los trucos de la opción Trucos desde el suelo."},
    {[](Character who) { return who.move() == Move::LightDash; }, "Light Speed Dash", "La carrera que sigue una fila de anillos."},
    {[](Character who) { return who.move() == Move::HomingAttack; }, "Homing Attack", "Mientras va hacia el enemigo."},
    {[](Character who) { return afterimages::AfterHoming(who) && afterimages::DoesATrick(who); }, "Después del Homing Attack",
     "Los trucos que hace en el aire al darle a un enemigo."},
    {[](Character who) {
         return who.move() == Move::Running && afterimages::RunsAtLeast(who, g_settings.after_image.running_speed);
     },
     "Correr", "Al correr, desde la velocidad mínima de abajo."},
};
constexpr int kMoveCount = int(std::size(kMoves)), kRunning = kMoveCount - 1;
static_assert(std::size(kMoves) == std::size(AfterImageSettings{}.moves));
}  // namespace

bool afterimages::DoesATrick(Character who) {
    constexpr uint16_t kFirstTrick = 0x5D, kLastTrick = 0x5F;  // animations
    return who.move() == Move::Jump && who.animation() >= kFirstTrick && who.animation() <= kLastTrick;
}
bool afterimages::RunsAtLeast(Character who, int percent) {
    constexpr float kTopSpeed = 10.0f;  // units a frame: a little over that of the Speed ones on the flat
    return float(who.forward_speed()) * 100.0f >= kTopSpeed * float(percent);
}
bool afterimages::AfterHoming(Character who) { return g_after_homing[who.slot() % game::kMaxCharacters]; }

afterimages::Act afterimages::Running() {
    const AfterImageSettings& chosen = g_settings.after_image;
    return {.animation = 0x08, .forward = 6.0f, .stays = chosen.type != 0, .look = chosen.look(chosen.glow != 0)};
}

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
        const AfterImageSettings& chosen = g_settings.after_image;
        for (int i = 0; who.type() == game::CharacterType::Speed && i < kMoveCount; ++i)
            if (const auto& move = chosen.moves[i]; move.on != 0 && kMoves[i].now(who)) {
                AfterImages(who, chosen.look(chosen.glow != 0), (move.type == 0 ? chosen.type : move.type - 1) != 0);
                break;
            }
    }
}

const AuroraAfterImages* AfterImagesMenu() {
    static AfterImageSettings& s = g_settings.after_image;
    static const AuroraAfterImages s_menu = {
        .type = &s.type,
        .glow = &s.glow,
        .copies = &s.copies,
        .frames_apart = &s.frames_apart,
        .whole_at = &s.whole_at,
        .fade_ms = &s.fade_ms,
        .newest = s.newest,
        .oldest = s.oldest,
        .own_colour = &s.own_colour,
        .rgb = s.rgb,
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
