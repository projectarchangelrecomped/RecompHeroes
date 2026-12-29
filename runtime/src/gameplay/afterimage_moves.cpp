// Others > Modifiers > After-image: which moves of each character leave after-images, and how. The page of the menu, the
// ini and the game all go through kMoves; how they are drawn is in afterimages.cpp.
#include <algorithm>
#include <cstdio>
#include <initializer_list>
#include <iterator>
#include <sstream>
#include <string>
#include <vector>

#include <aurora/recomp_bridge.h>

#include "ppc_recomp_shared.h"
#include "afterimages.h"

namespace sh {
namespace {
using game::Character;
using game::CharacterId;
using game::Move;

constexpr uint32_t kCharacters = 12;  // CharacterId
constexpr const char* kNames[kCharacters] = {"sonic", "knuckles", "tails", "shadow", "omega",  "rouge",
                                             "amy",   "big",      "cream", "espio",  "vector", "charmy"};

constexpr uint16_t Bit(CharacterId who) { return uint16_t(1u << uint32_t(who)); }
constexpr uint16_t kSpeed = Bit(CharacterId::Sonic) | Bit(CharacterId::Shadow) | Bit(CharacterId::Amy) | Bit(CharacterId::Espio);
constexpr uint16_t kFly = Bit(CharacterId::Tails) | Bit(CharacterId::Rouge) | Bit(CharacterId::Cream) | Bit(CharacterId::Charmy);
constexpr uint16_t kPower = Bit(CharacterId::Knuckles) | Bit(CharacterId::Omega) | Bit(CharacterId::Big) | Bit(CharacterId::Vector);

constexpr uint16_t kSonicAndShadow = Bit(CharacterId::Sonic) | Bit(CharacterId::Shadow);
constexpr uint16_t kBigAndVector = Bit(CharacterId::Big) | Bit(CharacterId::Vector);

// What a character came from, for the moves that the game does not tell apart.
struct Memory {
    Move before = {};
    bool after_homing = false, after_wall = false;  // in the air since then
    bool carries = false;                           // the teammates in its hands, or shot from them, until it lands
};
Memory g_memory[game::kMaxCharacters];  // by Character::slot
Memory& MemoryOf(Character who) { return g_memory[who.slot() % game::kMaxCharacters]; }

bool Does(Character who, std::initializer_list<Move> moves) {
    return std::find(moves.begin(), moves.end(), Move(who.move())) != moves.end();
}
template <Move... kAny>
bool DoesAny(Character who) { return Does(who, {kAny...}); }

// Animations, by their place in the list of any character.
bool Jumps(Character who) {  // TakingOff: with the three of them one on top of another
    return Does(who, {Move::Jump, Move::TakingOff}) && who.animation() >= 0x36u && who.animation() <= 0x39u;
}
bool DoesATrick(Character who) { return who.move() == Move::Jump && who.animation() >= 0x5Du && who.animation() <= 0x5Fu; }

void Remember(Character who) {
    Memory& m = MemoryOf(who);
    const Move move = who.move();
    if (move != Move::Jump)
        m.after_homing = m.after_wall = false;
    else if (m.before == Move::HomingAttack)
        m.after_homing = true;
    else if (m.before == Move::OnTheWall || m.before == Move::WallJump)
        m.after_wall = true;
    if (who.type() == game::CharacterType::Power)
        m.carries = !who.on_the_ground() && (m.carries || Does(who, {Move::HoldingTeammates, Move::AfterFireDunk}));
    m.before = move;
}

template <uint32_t kLevel>
bool ThirdHit(Character who) {
    return Does(who, {Move::ThirdHit, Move::ThirdHitRunning}) && who.third_hit_level() == kLevel;
}

constexpr uint16_t kQuickAscent = 0x42;  // animation
bool FliesUp(Character who) {
    return who.move() == Move::Flying && who.animation() != kQuickAscent && who.upward_speed() > 0.0f;
}
bool FliesDown(Character who) { return Does(who, {Move::Flying, Move::TiredOfFlying}) && who.upward_speed() < 0.0f; }

bool InATeamBlast(Character who) {
    constexpr uint32_t kCharactersOfAPlayer = 3;
    const game::BlastPhase phase = game::team_blast_phase(who.slot() / kCharactersOfAPlayer);
    return phase == game::BlastPhase::Starting || phase == game::BlastPhase::Running;
}

struct MoveOfCharacter {
    const char* id;  // in the ini
    uint16_t characters;
    bool (*now)(Character who);
    const char* name;  // in the menu
    struct {
        uint16_t animation;
        float forward, up;  // units a frame
        bool falls = false;
    } act;              // in the view of the menu
    const char* about = nullptr;      // null: nothing of its own to say
    bool by_speed = false;            // it has a minimum speed
    bool on_at_first = false;
};

// In the order of the menu. When a character does several of those chosen, the first one counts.
constexpr MoveOfCharacter kMoves[] = {
    {"jump", kSpeed | kPower, Jumps, "Salto", {0x37, 4, 1.66f, true}},
    {"jump", kFly, [](Character who) { return Jumps(who) || who.move() == Move::ThunderShoot; }, "Salto y Thunder Shoot", {0x37, 4, 1.66f, true}},
    {"solo_attack", kFly, DoesAny<Move::TailsAttack, Move::CreamAttack, Move::CreamAttackEnd, Move::CharmyAttack>,
     "Ataque en solitario", {0x5A, 3, 0}, "El ataque de cada volador cuando no tiene a sus compañeros."},
    {"flying_up", kFly, FliesUp, "Volar hacia arriba", {0x41, 2, 2}},
    {"flying_down", kFly, FliesDown, "Volar hacia abajo", {0x40, 3, -2}},
    {"quick_ascent", kFly, [](Character who) { return who.move() == Move::Flying && who.animation() == kQuickAscent; }, "Quick Ascent", {0x42, 1, 5},
     "El impulso hacia arriba al pulsar saltar mientras vuela."},
    {"first_hit", kPower, DoesAny<Move::FirstHit, Move::ComboStart>, "Primer golpe", {0x5B, 2, 0}},
    {"second_hit", kPower, DoesAny<Move::SecondHit>, "Segundo golpe", {0x5C, 2, 0}},
    {"third_hit_1", kPower, ThirdHit<1>, "Tercer golpe (nivel 1)", {0x5D, 3, 0}},
    {"third_hit_2", kPower, ThirdHit<2>, "Tercer golpe (nivel 2)", {0x5E, 3, 0}},
    {"third_hit_3", kPower, ThirdHit<3>, "Tercer golpe (nivel 3)", {0x5F, 3, 0}},
    {"carrying", kPower, [](Character who) { return MemoryOf(who).carries; }, "Compañeros en las manos", {0x5A, 3, 1},
     "También cuando salta y los dispara: solo se apaga al tocar el suelo."},
    {"belly_flop", kBigAndVector, DoesAny<Move::BellyFlop, Move::BellyFlopLanding>, "Golpe de barriga", {0x64, 1, -6}},
    {"triangle_jump", kSpeed,
     [](Character who) { return Does(who, {Move::OnTheWall, Move::WallJump}) || (MemoryOf(who).after_wall && DoesATrick(who)); },
     "Triangle Jump", {0x5C, 7, 1}},
    {"triangle_dive", kSpeed | kFly | kPower, DoesAny<Move::TriangleDive>, "Triangle Dive", {0x3F, 6, -1}, "Los tres planean cogidos de las manos."},
    {"ground_trick", kSpeed, InJumpTrick, "Truco desde el suelo", {0x5D, 4, 1.66f, true},
     "Los trucos de la opción Trucos de salto de Adventure\u00a02.", false, true},
    {"rainbow_ring", kSpeed,
     [](Character who) {
         return DoesATrick(who) && !InJumpTrick(who) && !MemoryOf(who).after_homing && !MemoryOf(who).after_wall;
     },
     "Aro arcoíris", {0x5E, 5, 1.66f, true}},
    {"tornado", kSonicAndShadow, DoesAny<Move::Tornado>, "Tornado", {0x09, 0.5f, 0}},
    {"tornado", Bit(CharacterId::Amy), DoesAny<Move::TornadoHammer>, "Tornado Hammer", {0x64, 0.5f, 0}},
    {"tornado", Bit(CharacterId::Espio), DoesAny<Move::LeafSwirl>, "Leaf Swirl", {0x60, 0.5f, 0}},
    {"homing_attack", kSpeed, DoesAny<Move::HomingAttack>, "Homing Attack", {0x09, 9, 0}},
    {"after_homing", kSpeed, [](Character who) { return MemoryOf(who).after_homing && DoesATrick(who); }, "Después del Homing Attack", {0x5F, 2, 1.66f, true},
     "Los trucos que hace en el aire al darle a un enemigo."},
    {"light_dash", kSpeed, DoesAny<Move::LightDash>, "Light Speed Dash", {0x5A, 10, 0}, "La carrera que sigue una fila de anillos."},
    {"team_blast", kSpeed | kFly | kPower, InATeamBlast, "Duración del Team Blast", {0x08, 8, 0}, "Mientras se vacía la barra del Team Blast."},
    {"ground_ball", kSpeed, DoesAny<Move::Ball>, "Bola en el suelo", {0x0A, 7, 0}},
    {"kick", kSonicAndShadow, DoesAny<Move::Kick>, "Patada", {0x68, 3, 0}},
    {"hammer_float", Bit(CharacterId::Amy), DoesAny<Move::AmyFloating>, "Flotar con el martillo", {0x66, 3, -1}},
    {"hammer", Bit(CharacterId::Amy), DoesAny<Move::AmyHammer>, "Atacar con el martillo", {0x62, 3, 0}},
    {"shuriken", Bit(CharacterId::Espio), DoesAny<Move::EspioShuriken>, "Shuriken", {0x67, 1, 0}},
    {"invisible", Bit(CharacterId::Espio), [](Character who) { return who.invisible() != 0u; }, "Invisible", {0x08, 6, 0}},
    {"rocket_accel", kSpeed, DoesAny<Move::RocketAccel>, "Rocket Accel", {0x08, 10, 0}},
    {"running", kSpeed | kFly | kPower, DoesAny<Move::Running>, "Correr", {0x08, 6, 0}, nullptr, true},
};
constexpr uint32_t kMoveCount = uint32_t(std::size(kMoves));

struct Choice {
    int on = 0, type = 0, glow = 0;  // type and glow: 0 as at the top of the page, then its own options
};
struct Choices {
    Choice moves[kMoveCount];
    int min_speed = 50;  // of kMostSpeed, percent

    Choices() {
        for (uint32_t i = 0; i < kMoveCount; ++i)
            moves[i].on = kMoves[i].on_at_first;
    }
};
Choices g_choices[kCharacters];

constexpr float kMostSpeed = 10.0f;  // units a frame: a little over the top speed of the Speed ones on the flat

bool Has(uint32_t character, uint32_t move) { return (kMoves[move].characters >> character & 1u) != 0u; }

// The nth move that a character has.
uint32_t MoveOf(uint32_t character, int nth) {
    uint32_t move = 0;
    while (!Has(character, move) || nth-- != 0)
        ++move;
    return move;
}

bool Stays(const Choice& c) { return (c.type == 0 ? g_settings.after_image_type : c.type - 1) != 0; }
const AfterImageLook& LookOf(const Choice& c) {
    return g_settings.after_image_looks[(c.glow == 0 ? g_settings.after_image_glow : c.glow - 1) != 0];
}
}  // namespace

// The choices of a character as the ini has them: "jump:on:static:top running:off:top:yes:50", the moves that are as
// they come left out.
constexpr const char* kOn[] = {"off", "on"};
constexpr const char* kType[] = {"top", "follow", "static"};
constexpr const char* kGlow[] = {"top", "no", "yes"};

std::string AfterImageMovesText(uint32_t character) {
    std::string text;
    const Choices& chosen = g_choices[character];
    for (uint32_t i = 0; i < kMoveCount; ++i) {
        const Choice& c = chosen.moves[i];
        if (!Has(character, i))
            continue;
        text += (text.empty() ? "" : " ") + std::string(kMoves[i].id) + ":" + kOn[c.on] + ":" + kType[c.type] + ":" + kGlow[c.glow];
        if (kMoves[i].by_speed)
            text += ":" + std::to_string(chosen.min_speed);
    }
    return text;
}

void AfterImageMovesParse(uint32_t character, const std::string& text) {
    const auto index = [](const auto& names, const std::string& name) {
        const auto it = std::find(std::begin(names), std::end(names), name);
        return it == std::end(names) ? 0 : int(it - std::begin(names));
    };
    std::istringstream moves(text);
    for (std::string entry; moves >> entry;) {
        std::istringstream fields(entry);
        std::string id, on, type, glow, speed;
        std::getline(fields, id, ':') && std::getline(fields, on, ':') && std::getline(fields, type, ':') &&
            std::getline(fields, glow, ':') && std::getline(fields, speed, ':');
        for (uint32_t i = 0; i < kMoveCount; ++i)
            if (id == kMoves[i].id && Has(character, i))
                g_choices[character].moves[i] = {index(kOn, on), index(kType, type), index(kGlow, glow)};
        if (!speed.empty())
            g_choices[character].min_speed = std::clamp(std::atoi(speed.c_str()), 0, 100);
    }
}

const char* AfterImageCharacter(uint32_t character) { return character < kCharacters ? kNames[character] : nullptr; }

void AfterImageMovesFrame() {
    for (uint32_t slot = 0; slot < game::kMaxCharacters; ++slot) {
        const Character who = game::character(slot);
        if (who.address == 0u || who.id() >= kCharacters)
            continue;
        Remember(who);
        const uint32_t character = who.id();
        const Choices& chosen = g_choices[character];
        for (uint32_t i = 0; i < kMoveCount; ++i) {
            const Choice& c = chosen.moves[i];
            if (c.on == 0 || !Has(character, i) || !kMoves[i].now(who) ||
                (kMoves[i].by_speed && float(who.forward_speed()) * 100.0f < kMostSpeed * float(chosen.min_speed)))
                continue;
            AfterImages(who, LookOf(c), Stays(c));
            break;
        }
    }
}

afterimages::Act afterimages::ActOf(uint32_t character, int nth) {
    Act act;
    if (nth < 0) {
        const auto running = std::find_if(std::begin(kMoves), std::end(kMoves), [](const auto& m) { return m.by_speed; });
        act = {running->act.animation, running->act.forward, running->act.up, false, true, g_settings.after_image_type != 0,
               g_settings.after_image_looks[g_settings.after_image_glow]};
        return act;
    }
    const uint32_t i = MoveOf(character, nth);
    const Choice& c = g_choices[character].moves[i];
    return {kMoves[i].act.animation, kMoves[i].act.forward, kMoves[i].act.up, kMoves[i].act.falls, c.on != 0, Stays(c), LookOf(c)};
}

const AuroraAfterImages* AfterImagesMenu() {
    static const auto look = [](AfterImageLook& l) {
        return AuroraAfterImageLook{&l.copies, &l.frames_apart, &l.newest, &l.oldest, &l.whole_at, &l.fade_ms, &l.own_colour, l.rgb};
    };
    static const AuroraAfterImages s_menu = {
        .type = &g_settings.after_image_type,
        .glow = &g_settings.after_image_glow,
        .looks = {look(g_settings.after_image_looks[0]), look(g_settings.after_image_looks[1])},
        .move_count = [](int character) {
            int count = 0;
            for (uint32_t i = 0; i < kMoveCount; ++i)
                count += Has(uint32_t(character), i);
            return count;
        },
        .move = [](int character, int nth) {
            const uint32_t i = MoveOf(uint32_t(character), nth);
            Choices& chosen = g_choices[character];
            Choice& c = chosen.moves[i];
            return AuroraAfterImageMove{kMoves[i].name, kMoves[i].about != nullptr ? kMoves[i].about : "", &c.on, &c.type, &c.glow,
                                        kMoves[i].by_speed ? &chosen.min_speed : nullptr};
        },
        .view = AfterImageView,
    };
    return &s_menu;
}
}  // namespace sh
