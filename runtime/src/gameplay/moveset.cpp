// Others > Modifiers: two options of the Speed characters. Off = the original game.
// Adventure 2 Jump Tricks (jump_tricks): JumpTricksFrame, below.
// Amy's and Espio's full moveset (full_speed_moveset; issue #25, the Action Replay code "Amy and Espio's Restricted
// Moveset Unlocked"):
// - config/recomp.ini [patch] 0 and 1: two instructions switched at run time (g_ppc_patch_on). The
//   indices follow [patch] order. See game::Patch for all six entries.
// - Amy's and Espio's entries of the game's table of moves point to Shadow's: Rocket Accel.
#include <cstdint>

#include "ppc_recomp_shared.h"
#include "runtime.h"

bool g_ppc_patch_on[sh::game::kNumPatches] = {};

namespace sh {
    namespace {
        // The game's table of moves: for each of its twelve characters, in the order of CharacterId, the address inside
        // fn_800974C0 where that character's moves start.
        constexpr uint32_t kMoveTable = 0x8024F7F4u;
        constexpr uint32_t kMovesOfAmyAndEspio = 0x80097998u;
        constexpr uint32_t kMovesOfShadow = 0x80097984u;
        constexpr uint32_t MoveTableEntry(game::CharacterId who) { return kMoveTable + uint32_t(who) * 4u; }
    
        // The tricks: animations of a Speed character, by their place in its list. It is the same list for the four of them.
        constexpr uint16_t kBall = 0x0A, kLaunched = 0x1A;  // the action button on the ground, held: rolls, then the team launches
        constexpr uint16_t kJump = 0x36;
        constexpr uint16_t kFirstTrick = 0x5D, kNumTricks = 3;  // those after a Homing Attack destroys an enemy
    
        // The action button on the ground: the quick attack, the ball or the launch.
        bool InGroundAction(const game::Character& who) {
            switch (who.move()) {
                case game::Move::Kick:
                case game::Move::AmyHammer:
                case game::Move::EspioShuriken:
                case game::Move::RocketAccel: return true;
                default: return who.animation() == kBall || who.animation() == kLaunched;
            }
        }
    
        bool g_in_trick[game::kMaxCharacters] = {};
    
        // A jump out of the action shows a trick. Nothing else of the jump changes.
        void JumpTricksFrame() {
            static bool s_in_action[game::kMaxCharacters] = {};  // in the frame before
            for (uint32_t slot = 0; slot < game::kMaxCharacters; ++slot) {
                const game::Character who = game::character(slot);
                const bool speed = who.address != 0u && who.type() == game::CharacterType::Speed;
                if (speed && g_settings.jump_tricks && who.animation() == kJump && s_in_action[slot]) {
                    who.animation() = uint16_t(kFirstTrick + game::retrace_count() % kNumTricks);
                    g_in_trick[slot] = true;
                } else if (!speed || who.animation() < kFirstTrick || who.animation() >= kFirstTrick + kNumTricks) {
                    g_in_trick[slot] = false;
                }
                s_in_action[slot] = speed && InGroundAction(who);
            }
        }
    }  // namespace
    
    bool InJumpTrick(game::Character who) { return g_in_trick[who.slot() % game::kMaxCharacters]; }
    bool MovesetEnabled() { return g_ppc_patch_on[game::kPatchLightDashForAll]; }
    
    // Once per game frame (hle.cpp): follows the options. While the moveset is on, the table is checked every frame (a
    // mod or a reload may restore it).
    void MovesetFrame() {
        JumpTricksFrame();
        const bool on = g_settings.full_speed_moveset;
        if (!on && !MovesetEnabled()) return;
        g_ppc_patch_on[game::kPatchLightDashForAll] = g_ppc_patch_on[game::kPatchTriangleJumpForAmy] = on;
        const uint32_t before = on ? kMovesOfAmyAndEspio : kMovesOfShadow;
        const uint32_t after = on ? kMovesOfShadow : kMovesOfAmyAndEspio;
        for (const auto who : {game::CharacterId::Amy, game::CharacterId::Espio})
            if (const uint32_t entry = MoveTableEntry(who); Read32(entry) == before)
                Write32(entry, after);
    }
}  // namespace sh
