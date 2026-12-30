// The original game's memory, by name.
//
// The game keeps its variables at fixed addresses and its objects as blocks of numbers: the disc has no names for
// them. Each one this project reads is named here, once, with what it means. One that a single file uses is named at
// the top of that file in the same way.
//
//   if (game::action().state() == game::ActionState::Playing) ...   // read
//   game::action().pause_allowed() = 0;                             // write
//   game::action().state().address                                  // where it is, for a call that wants a pointer
//
// Included by runtime.h, after Read32 and the rest.
#pragma once

#include <bit>
#include <type_traits>

namespace sh::game {

// One value in the game's memory (big endian there), used like a variable of type T.
template <class T>
struct Value {
    uint32_t address;

    operator T() const {
        if constexpr (sizeof(T) == 1)
            return T(ppc_ld8(g_base, address));
        else if constexpr (sizeof(T) == 2)
            return T(ppc_ld16(g_base, address));
        else if constexpr (std::is_floating_point_v<T>)
            return std::bit_cast<T>(ppc_ld32(g_base, address));
        else
            return T(ppc_ld32(g_base, address));
    }
    const Value& operator=(T value) const {
        if constexpr (sizeof(T) == 1)
            ppc_st8(g_base, address, uint8_t(value));
        else if constexpr (sizeof(T) == 2)
            ppc_st16(g_base, address, uint16_t(value));
        else if constexpr (std::is_floating_point_v<T>)
            ppc_st32(g_base, address, std::bit_cast<uint32_t>(value));
        else
            ppc_st32(g_base, address, uint32_t(value));
        return *this;
    }
    // a.x() = b.x() copies the value. Without this line C++ would copy the address and write nothing.
    const Value& operator=(const Value& other) const { return *this = T(other); }
};

// Three numbers in a row: a point or a direction. y is up.
struct Vec3 {
    uint32_t address;
    Vec3& operator=(const Vec3&) = delete;  // it would copy the address, not the three numbers

    Value<float> x() const { return {address}; }
    Value<float> y() const { return {address + 4u}; }
    Value<float> z() const { return {address + 8u}; }
    Value<float> operator[](uint32_t axis) const { return {address + 4u * axis}; }  // 0 x, 1 y, 2 z
    Value<uint32_t> bits(uint32_t axis) const { return {address + 4u * axis}; }     // the same, not read as a float
};

// ---- The whole game ----

// The part of the game that is running (ModeSwitch::mode).
enum class Mode : uint32_t {
    Menu = 0,        // menus are 0, 1 and 4
    Menu1 = 1,
    Stage = 2,       // the game calls it Action
    DebugSelect = 3,
    Menu4 = 4,
    Movie = 5,
};
inline bool IsMenu(Mode mode) { return mode == Mode::Menu || mode == Mode::Menu1 || mode == Mode::Menu4; }

// The settings the game changes through its own function, SetModeSwitch(settings, which, value). The number is also
// where the byte is.
enum class Setting : uint32_t {
    TickTable = 0x11,  // 1 NTSC, 2 PAL: how many steps of the game each frame runs
    Language = 0x13,
    VoiceLanguage = 0x14,
    Demo = 0x18,
    TwoPlayers = 0x1E,
    SpecialStageKey = 0x26,
    Story = 0x27,
    Rules = 0x28,
};

// MODESWITCH: the game's global settings. Created soon after start-up: address 0 before that.
struct ModeSwitch {
    uint32_t address;

    Value<uint8_t> setting(Setting which) const { return {address + uint32_t(which)}; }
    Value<uint8_t> tick_table() const { return setting(Setting::TickTable); }
    // Of the texts: 0 Japanese, 1 English, 2 French, 3 Spanish, 4 German, 5 Italian, 6 Korean.
    Value<uint8_t> language() const { return setting(Setting::Language); }
    Value<uint8_t> voice_language() const { return setting(Setting::VoiceLanguage); }  // 0 Japanese, 1 English
    Value<uint8_t> demo() const { return setting(Setting::Demo); }               // not 0: the title's demo plays itself
    Value<uint8_t> two_players() const { return setting(Setting::TwoPlayers); }  // not 0: split screen
    Value<uint8_t> story() const { return setting(Setting::Story); }             // not 0: Story mode
    Value<Mode> mode() const { return {address + 0x38u}; }
};
inline ModeSwitch mode_switch() { return {Read32(0x8042C180u)}; }

// How many times the screen has been refreshed since the console was turned on.
constexpr Value<uint32_t> retrace_count() { return {0x8042CC7Cu}; }

// Part of the game's code comes in modules (.rel) read from the disc when needed: g_rel_sec[module][section] says
// where each of their sections is now, 0 if the module is not in memory.
enum Module : uint32_t {
    kMenuModule = 1,           // advertiseD: the title and the menus
    kSpecialStageModule = 16,  // stage40D
    kMovieModule = 17,         // movieD: videos and credits
};
enum Section : uint32_t {
    kCode = 2,
    kConstants = 5,  // .rodata
    kData = 6,       // .data
    kZeroed = 7,     // .bss: variables that start at 0
};

inline uint32_t menu_data() { return g_rel_sec[kMenuModule][kData]; }

// Instructions of the game that an option replaces: the lines of config/recomp.ini [patch], in order. On while
// g_ppc_patch_on[patch] is true.
enum Patch : uint32_t {
    kPatchLightDashForAll = 0,    // Light Speed Dash without looking at who the character is
    kPatchTriangleJumpForAmy = 1,
    kPatchHitKeepsKey = 2,        // a hit does not take the Special Stage key away
    kPatchDeathKeepsKey = 3,      // nor does a lost life
    kPatchNoBlastSong = 4,        // a Team Blast does not play its song, which mutes the music
    kPatchNoMusicReturn = 5,      // and does not bring the music back at its end
    kPatchVerticesStay = 6,       // the vertices of a skin are not moved by its bones
    kPatchMusicPosition = 7,      // music that has not moved on is not taken for a whole buffer played; always on
    kNumPatches = 8,
};

// ---- Music ----

enum class MusicState : uint8_t {
    Stopped = 0,
    Starting = 1,
    Playing = 2,
    FadingOut = 4,
    ComingBack = 5,  // a little louder each frame, up to its volume
    GoingSilent = 6,  // a little quieter each frame; then it stays silent, still playing
};
struct MusicChannel {
    uint32_t address;

    Value<MusicState> state() const { return {address + 0x29u}; }
};
// Channel 0 plays the stage's music. A song over it (invincibility, Team Blast) goes on channel 1.
constexpr Value<uint32_t> music_channel(uint32_t channel) { return {0x8042B624u + channel * 4u}; }
// 1 in Hang Castle: a track for each way up, one on each channel, and only the one of `music_track` is heard.
constexpr Value<uint8_t> music_has_two_tracks() { return {0x8042C470u}; }
constexpr Value<uint8_t> music_track() { return {0x8042C471u}; }

// ---- Controllers ----

// Bits of a GameCube controller's buttons.
namespace button {
constexpr uint16_t Z = 0x10u, R = 0x20u, L = 0x40u, A = 0x100u, B = 0x200u, X = 0x400u, Y = 0x800u, Start = 0x1000u;
}

// PADStatus: a controller as the console gives it, one per port.
struct PadStatus {
    static constexpr uint32_t kSize = 12u;
    uint32_t address;

    Value<uint16_t> buttons() const { return {address}; }
};
constexpr PadStatus pad_status(uint32_t port) { return {0x8029C1D4u + port * PadStatus::kSize}; }

// A controller as the game uses it, one per port.
struct Pad {
    uint32_t address;

    Value<uint32_t> held() const { return {address + 0x48u}; }  // also the start of the record of repeated presses
    Value<uint32_t> pressed() const { return {address + 0x50u}; }  // went down this frame
};
constexpr Pad pad(uint32_t port) { return {0x8029BBD0u + port * 0x4Cu}; }
constexpr Value<uint32_t> pad_port(uint32_t player) { return {0x802408F8u + player * 4u}; }  // which port a player uses

// ---- RenderWare, the game's graphics library ----
namespace rw {

// Everything with a place (a model, a camera) starts the same: its RwFrame here.
constexpr Value<uint32_t> object_frame(uint32_t object) { return {object + 4u}; }

// Position and rotation of something: three axes and a point.
struct Matrix {
    static constexpr uint32_t kTypeOrthonormal = 3u, kIsIdentity = 0x20000u;  // in flags
    uint32_t address;

    Vec3 right() const { return {address}; }
    Value<uint32_t> flags() const { return {address + 0xCu}; }
    Vec3 up() const { return {address + 0x10u}; }
    Vec3 at() const { return {address + 0x20u}; }  // forward
    Vec3 position() const { return {address + 0x30u}; }
    Vec3 row(uint32_t i) const { return {address + 0x10u * i}; }  // right, up, at, position
};

// RwFrame: where an object is, within its parent.
struct Frame {
    uint32_t address;

    Value<uint32_t> parent() const { return {address + 0x4u}; }
    Matrix local() const { return {address + 0x10u}; }
    Matrix world() const { return {address + 0x50u}; }
    Value<uint32_t> root() const { return {address + 0xA0u}; }
};

// RwRaster: the pixels of a texture or of a frame buffer.
struct Raster {
    static constexpr uint8_t kTypeMask = 7u, kTypeCameraTexture = 5u;  // of type
    static constexpr uint32_t kTypeTexture = 4u;     // to create one
    static constexpr uint32_t kLockToWriteRaw = 9u;  // to lock one: to write its texels as they are
    static constexpr uint32_t kHasPalette = 0x60u;                      // of type_and_format: of 256 or of 16 colours
    uint32_t address;

    Value<uint32_t> parent() const { return {address}; }  // it is a part of that one; 0 none
    Value<uint32_t> width() const { return {address + 0xCu}; }
    Value<uint32_t> height() const { return {address + 0x10u}; }
    Value<uint32_t> depth() const { return {address + 0x14u}; }   // bits a pixel
    Value<uint32_t> stride() const { return {address + 0x18u}; }  // bytes a row
    Value<uint8_t> type() const { return {address + 0x20u}; }
    Value<uint32_t> type_and_format() const { return {address + 0x20u}; }
    Value<uint32_t> texels() const { return {address + 0x4Cu}; }  // in the GameCube's own format
};

// RwTexture.
struct Texture {
    static constexpr uint32_t kNameSize = 32u;
    uint32_t address;

    Value<uint32_t> raster() const { return {address}; }
    uint32_t name() const { return address + 0x10u; }  // text
    Value<uint32_t> filtering() const { return {address + 0x50u}; }  // and what happens past its edges
    Value<uint32_t> references() const { return {address + 0x54u}; }
};

// RwTexDictionary: a list of textures, each linked to the next by its node. The last one links back to the list.
struct TextureDictionary {
    static constexpr uint32_t kNodeInTexture = 8u;
    uint32_t address;

    uint32_t list() const { return address + 8u; }
};
inline uint32_t next_node(uint32_t node) { return Read32(node); }
constexpr Texture texture_of_node(uint32_t node) { return {node - TextureDictionary::kNodeInTexture}; }

// RwCamera.
struct Camera {
    uint32_t address;

    Value<uint32_t> frame() const { return {address + 0x4u}; }
    Value<uint32_t> frame_buffer() const { return {address + 0x60u}; }  // Raster
    Value<float> view_width() const { return {address + 0x68u}; }       // half of it, at distance 1
    Value<float> view_height() const { return {address + 0x6Cu}; }
};

}  // namespace rw

// ---- A stage ----

enum class ActionState : uint32_t {
    Loading = 1,
    Playing = 5,
    Paused = 6,
    Frozen = 7,
    Leaving = 8,
    Goal = 12,        // the goal sequence, then the results: up to 17
    ResultsEnd = 17,  // the stage is drawn, nothing moves
};

// Special and bonus stages: the ones with a clock that counts down.
constexpr bool IsSpecialStage(int32_t stage) { return (stage >= 40 && stage <= 49) || (stage >= 80 && stage <= 89); }

// ACTION: the stage being played.
struct Action {
    uint32_t address;

    Value<ActionState> state() const { return {address + 0x0Cu}; }
    Value<uint32_t> pause_allowed() const { return {address + 0x20u}; }  // 0 during events
    Value<uint32_t> pausing_player() const { return {address + 0x24u}; }  // 1 or 2: whose pause menu it is
    Value<uint32_t> stage() const { return {address + 0x2Cu}; }
    Value<uint32_t> stage_entry() const { return {address + 0x34u}; }  // the stage's row in the game's table; 0 none
    // Of player 0 or 1: 0 Sonic, 1 Dark, 2 Rose, 3 Chaotix; ~0 none.
    Value<uint32_t> team(uint32_t player) const { return {address + 0x23Cu + player * 4u}; }
    Value<uint32_t> pause_cursor() const { return {address + 0x24Cu}; }  // 0 Continue, 1 Restart, 2 Quit
    Value<uint32_t> ticks_per_frame() const { return {address + 0x264u}; }  // steps of the game each frame runs
    Value<uint32_t> ticks_left() const { return {address + 0x268u}; }       // of this frame's
    Value<uint32_t> goal_frames() const { return {address + 0x27Cu}; }      // since the goal: at 300, the results
};
constexpr Action action() { return {0x8029C310u}; }
inline Value<uint32_t> stage_entry_id(uint32_t entry) { return {entry + 4u}; }
inline bool InSpecialStage() {
    const uint32_t entry = action().stage_entry();
    return IsGuestRam(entry) && IsSpecialStage(int32_t(stage_entry_id(entry)));
}

// The stage's clock: minutes, seconds and frames, a byte each.
constexpr uint32_t kStageClock = 0x8042C2FBu;

// DispMessageTask: the stage's (or menu's) hint texts and the hint on screen. Address 0: none here.
struct HintTask {
    uint32_t address;

    Value<uint32_t> busy() const { return {address + 0x2Cu}; }
    Value<uint32_t> hint() const { return {address + 0x58u}; }  // -1 none
    bool exists() const { return IsGuestRam(address, 0x84u); }
    bool showing() const { return busy() != 0u || hint() != 0xFFFFFFFFu; }
};
inline HintTask hint_task() { return {Read32(0x8042C610u)}; }

// The textures of the stage's HUD and pause menu (game_disp).
inline rw::TextureDictionary hud_textures() { return {Read32(0x8042C3F0u)}; }

// A text the HUD draws in this frame.
struct HudText {
    uint32_t address;

    Value<float> x() const { return {address}; }  // in screens
    uint32_t colour() const { return address + 0x8u; }  // red, green, blue, alpha
    uint32_t alpha() const { return address + 0xBu; }
};

// TEnemyScoreMan: the enemies destroyed one after another, with less than 4 seconds between them.
constexpr Value<int32_t> chain_enemies(uint32_t score_man) { return {score_man + 0x2Cu}; }

// ---- A team ----

enum class TeamState : uint32_t {
    TeamBlast = 9,  // its animation
    None = 0xFFFFFFFFu,
};

// TObjTeam: a team of three in a stage. Its members are kept by formation slot; leader_slot is who leads now.
struct Team {
    uint32_t address;

    Value<uint8_t> player() const { return {address + 0x38u}; }  // 0 is player 1
    Value<int8_t> leader_role() const { return {address + 0x3Au}; }  // index of members()
    Value<int8_t> leader_slot() const { return {address + 0x3Bu}; }  // index of member_type()
    Value<int8_t> member_type(uint32_t slot) const { return {address + 0x110u + slot}; }  // CharacterType
    Value<uint32_t> member(uint32_t role) const { return {address + 0x114u + role * 4u}; }  // Character
    Value<TeamState> next_state() const { return {address + 0x150u}; }  // entered this frame; None: stays as it is
    Value<TeamState> state() const { return {address + 0x154u}; }
    uint32_t levels() const { return address + 0x208u; }  // a byte per member, 0 to 3
};
constexpr uint32_t kMaxTeams = 4;
inline Team team(uint32_t slot) { return {Read32(0x80303DC8u + slot * 4u)}; }  // address 0: no team there

// A team's score pop-ups, oldest first. Each one is paid when it goes.
struct ScorePopups {
    static constexpr uint32_t kMax = 8u;
    static constexpr uint32_t k2000 = 5u;  // the type of 5 enemies or more
    uint32_t team;

    // The game's tables: what each type pays and shows.
    static constexpr Value<int16_t> points(uint32_t type) { return {0x8024EF18u + type * 2u}; }
    static constexpr Value<uint32_t> text(uint32_t type) { return {0x8024EF00u + type * 4u}; }

    // 0 none; 1 to 5: 200 400 800 1000 2000.
    Value<uint8_t> type(uint32_t i) const { return {team + 0x24Cu + i}; }
    Value<uint8_t> frames_shown(uint32_t i) const { return {team + 0x254u + i}; }  // up to 127
    Value<uint8_t> member(uint32_t i) const { return {team + 0x25Cu + i}; }
};

// What each player has, by Team::player.
constexpr Value<uint32_t> rings(uint32_t player) { return {0x80303D28u + player * 4u}; }
constexpr Value<uint32_t> lives_of_player_1() { return {0x80303D44u}; }
enum class BlastPhase : uint32_t {
    None = 0,
    Starting = 2,
    Running = 3,  // the part with a time bar
};
constexpr Value<BlastPhase> team_blast_phase(uint32_t player) { return {0x80303D84u + player * 4u}; }
// The Team Blast gauge, a float from 0 to 100, as bits: it is only compared and filled.
constexpr Value<uint32_t> team_blast_gauge(uint32_t player) { return {0x80303D94u + player * 4u}; }
constexpr uint32_t kFullGauge = std::bit_cast<uint32_t>(100.0f);

// The colour of the ribbon a character trails behind, RGBA, by CharacterId: half as bright as its ball.
constexpr Value<uint32_t> ribbon_colour(uint32_t character) { return {0x8025AA48u + character * 4u}; }

// ---- A character ----

enum class CharacterId : uint8_t {
    Sonic, Knuckles, Tails, Shadow, Omega, Rouge, Amy, Big, Cream, Espio, Vector, Charmy
};
enum class CharacterType : uint32_t { Speed = 0, Fly = 1, Power = 2 };

// What a character is doing (Character::move). Some numbers mean something else for each type.
enum class Move : uint16_t {
    Ball = 0x01,  // on the ground
    Jump = 0x02,  // and what comes after some attacks, in the air
    Running = 0x0E,
    HomingAttack = 0x0F,
    TriangleDive = 0x43,
    // Speed.
    LightDash = 0x3D,
    Tornado = 0x42,        // Sonic and Shadow
    LeafSwirl = 0x47,      // Espio's
    TornadoHammer = 0x48,  // Amy's
    OnTheWall = 0x44,
    AmyFloating = 0x4D,  // with the hammer
    // Power. The first hit of Big and Vector is ComboStart.
    FirstHit = 0x38,
    SecondHit = 0x39,
    ThirdHit = 0x3A,
    ComboStart = 0x46,
    ThirdHitRunning = 0x56,
    BellyFlop = 0x4E,
    BellyFlopLanding = 0x4F,
    HoldingTeammates = 0x3F,  // in the air, before it shoots them (Fire Dunk)
    AfterFireDunk = 0x40,
    // Fly.
    ThunderShoot = 0x3C,
    CreamAttack = 0x49,
    CreamAttackEnd = 0x4A,
    TailsAttack = 0x4B,  // and Rouge's
    CharmyAttack = 0x50,
    TakingOff = 0x29,
    Flying = 0x34,
    TiredOfFlying = 0x35,
    RocketAccel = 0x36,  // launched by the teammates
    WallJump = 0x45,
    // A quick press of the action button, on the ground:
    AmyHammer = 0x4C,
    EspioShuriken = 0x52,
    Kick = 0x54,  // Sonic and Shadow
};

// The surface a character touches: which way it faces and what it is.
struct Contact {
    Vec3 normal;
    Value<uint32_t> attributes;  // 0: touches nothing
};

// A playable character in a stage.
struct Character {
    uint32_t address;

    // Animations of a Speed character: the tricks in the air after a Homing Attack destroys an enemy.
    static constexpr uint16_t kFirstTrick = 0x5D, kNumTricks = 3;
    bool in_trick() const { return animation() >= kFirstTrick && animation() < kFirstTrick + kNumTricks; }

    Value<Move> move() const { return {address + 0x6F0u}; }
    Vec3 position() const { return {address + 0x708u}; }
    Value<uint8_t> slot() const { return {address + 0x760u}; }  // index of the game's table of characters
    Value<uint8_t> id() const { return {address + 0x761u}; }    // CharacterId
    Vec3 speed() const { return {address + 0x7C0u}; }           // exactly 0 upwards on the ground
    Contact contact() const { return {{address + 0x7CCu}, {address + 0x7F8u}}; }
    Contact second_contact() const { return {{address + 0x7E4u}, {address + 0x800u}}; }
    uint32_t animation_player() const { return address + 0x8ACu; }
    Value<uint16_t> animation() const { return {address + 0x8AEu}; }  // asked for, by its place in the character's list
    uint32_t second_animation_player() const { return address + 0x91Cu; }
    Value<CharacterType> type() const { return {address + 0x9B4u}; }
    Value<uint32_t> team() const { return {address + 0x9B8u}; }
    bool on_the_ground() const { return (Read16(address + 0x6F6u) & 3u) != 0u; }
    Value<float> forward_speed() const { return {address + 0x7C0u}; }  // units a frame
    Value<float> upward_speed() const { return {address + 0x7C4u}; }
    Value<uint8_t> invisible() const { return {address + 0x6A0u}; }         // Espio
    Value<uint8_t> third_hit_level() const { return {address + 0xA48u}; }  // Power: that of the team when it started
    Value<uint32_t> ball_colour() const { return {address + 0xA2Cu}; }  // RGBA: the glow around it when it is a ball
    Value<uint16_t> move_time() const { return {address + 0xA4Au}; }  // frames in this move
    // Of flying: grows with the distance, 180 is the most.
    Value<float> tiredness() const { return {address + 0xA5Cu}; }
};
// The game's characters, by Character::slot. Address 0: none there.
constexpr uint32_t kMaxCharacters = 8;
inline Character character(uint32_t slot) { return {Read32(0x802AD070u + slot * 4u)}; }
// The first of the game's characters: player 1's Speed one, whatever the formation. Address 0 outside the stages.
inline Character first_character() { return character(0u); }

// ---- The camera ----

constexpr uint32_t kNumCameras = 4;
constexpr Value<uint32_t> camera_index() { return {0x8042C1FCu}; }  // the player's whose view is being prepared
// The stage's camera task; address 0 outside the stages.
struct CameraTask {
    uint32_t address;

    Value<uint32_t> camera() const { return {address + 0x28u}; }  // rw::Camera
};
inline CameraTask camera_task() { return {Read32(0x8042C1F8u)}; }

// ---- Sound ----

// The sound manager, for the music that plays.
struct MusicManager {
    uint32_t address;

    Value<uint8_t> playing() const { return {address + 0x29u}; }
    Value<uint32_t> fade_in() const { return {address + 0x3Cu}; }  // left of it
    uint32_t file_name() const { return address + 0x50u; }  // text: the song's .adx
};
inline MusicManager music_manager() { return {Read32(0x8042B624u)}; }

// ---- The menus ----

// A menu is a movie of the game's own format (.ANM). Its frames have labels, and the code only moves the playhead
// from one label to another: docs/re/menus/README.md.
struct MenuMovie {
    uint32_t address;

    static constexpr uint32_t kLabelSize = 8u;  // each one: address of its name, frame (float)
    Value<uint32_t> kind() const { return {address}; }  // 3 once the menus' module is ready
    Value<uint32_t> label_count() const { return {address + 0x4u}; }
    Value<uint32_t> labels() const { return {address + 0x8u}; }
    Value<uint32_t> file_room() const { return {address + 0x24u}; }  // bytes there are for the .ANM once unpacked
};
constexpr uint32_t kMenuMovieKind = 3u;
// Whether an unpacked file is an .ANM (they all start the same).
inline bool IsMenuMovieFile(const uint8_t* file) {
    return file[0] == 0xB1 && file[1] == 0x01 && file[2] == 0 && file[3] == 0;
}
inline Value<uint32_t> label_name(uint32_t labels, uint32_t i) { return {labels + i * MenuMovie::kLabelSize}; }
inline Value<uint32_t> label_frame(uint32_t labels, uint32_t i) { return {labels + i * MenuMovie::kLabelSize + 4u}; }

// EasySelect: one screen of the menus (the title, the main menu, Options...). What it does depends on its mode; the
// first ones mean the same in all of them, the others are each screen's own.
struct MenuScreen {
    static constexpr uint32_t kSize = 0x400u;  // enough of it for every field used here
    static constexpr uint32_t kModePlaySegment = 1, kModeLeave = 2;
    uint32_t address;

    Value<uint32_t> mode() const { return {address + 0x28u}; }
    Value<uint32_t> next_mode() const { return {address + 0x2Cu}; }  // different from mode: it changes this frame
    Value<uint32_t> playhead() const { return {address + 0x34u}; }  // frame of the movie (float)
    Value<uint32_t> movie() const { return {address + 0x38u}; }  // MenuMovie
    Value<uint32_t> previous_screen() const { return {address + 0x44u}; }  // the one after this if goes_forward is 0
    Value<uint32_t> goes_forward() const { return {address + 0x48u}; }
    // kModePlaySegment plays the movie from one label to another, then changes to another mode.
    Value<uint32_t> mode_after_segment() const { return {address + 0x60u}; }
    Value<uint32_t> segment_start() const { return {address + 0x64u}; }
    Value<uint32_t> segment_end() const { return {address + 0x68u}; }
    Value<uint32_t> segment_ends_early() const { return {address + 0x6Cu}; }  // 1: one frame before
    // Labels the movie goes round while it waits for the player.
    Value<uint32_t> loop_start() const { return {address + 0x70u}; }
    Value<uint32_t> loop_end() const { return {address + 0x74u}; }
};

// The list of choices a cursor moves over.
struct MenuCursor {
    static constexpr uint32_t kSize = 0x8Cu;
    uint32_t address;

    Value<uint32_t> choice(uint32_t i) const { return {address + i * 4u}; }
    Value<uint32_t> count() const { return {address + 0x80u}; }
    Value<uint32_t> index() const { return {address + 0x84u}; }
};

// ADV_TITLE.
struct TitleScreen : MenuScreen {
    static constexpr uint32_t kModeLogos = 5, kModePressStart = 6;
    Value<uint32_t> start_pressed() const { return {address + 0x80u}; }
};

// ADV_MAINMENU: the main menu, and 1 Player and Extra, which are modes of it.
struct MainMenuScreen : MenuScreen {
    static constexpr uint32_t kModeMain = 5, kModeOnePlayer = 6, kModeExtra = 8, kModeEnterSubmenu = 10;
    static constexpr uint32_t kCardTwoPlayers = 1, kCardOptions = 3;  // 0 is 1 Player and 2 is Extra
    Value<uint32_t> one_player_item() const { return {address + 0x80u}; }
    Value<uint32_t> extra_item() const { return {address + 0x88u}; }
    Value<uint32_t> card() const { return {address + 0x90u}; }
    // The cursor and the other moving pieces each play their own part of the movie, a slot: three labels.
    Value<uint32_t> slot_start(uint32_t slot) const { return {address + 0x350u + slot * 0xCu}; }
    Value<uint32_t> slot_loop(uint32_t slot) const { return {address + 0x354u + slot * 0xCu}; }
    Value<uint32_t> slot_end(uint32_t slot) const { return {address + 0x358u + slot * 0xCu}; }
    MenuCursor extra_cursor() const { return {address + 0x1ACu}; }
};

// ADV_STORY.
struct StoryScreen : MenuScreen {
    Value<uint32_t> page() const { return {address + 0x10Cu}; }  // Sonic, Dark, Rose, Chaotix, Last Story
};

// The menus' host: it creates a screen, runs it and changes to the next one.
enum class MenuScreenId : uint32_t {
    Title = 1,
    MainMenu = 4,
    Story = 5,
    Challenge = 6,
    Options = 7,
    AudioRoom = 9,
    CgTheater = 10,
    TwoPlayers = 11,
};
struct MenuHost {
    static constexpr uint32_t kStateRunning = 4, kStateToGame = 5;  // ToGame: the menus end and the stage starts
    uint32_t address;

    Value<uint32_t> state() const { return {address + 0x4u}; }
    Value<MenuScreenId> screen_id() const { return {address + 0xCu}; }
    Value<uint32_t> container() const { return {address + 0x28u}; }  // parent of the screen on show
    Value<uint32_t> texts_language() const { return {address + 0x5Cu}; }
};
constexpr MenuHost menu_host() { return {0x80303EC8u}; }

// ---- The console's operating system ----

// OSContext: the processor's registers, saved while something else runs.
struct OsContext {
    static constexpr uint16_t kFloatsSaved = 1u, kSavedByException = 2u;  // in state
    uint32_t address;

    Value<uint32_t> r(uint32_t i) const { return {address + 4u * i}; }
    Value<uint32_t> cr() const { return {address + 0x80u}; }
    Value<uint32_t> lr() const { return {address + 0x84u}; }
    Value<uint32_t> ctr() const { return {address + 0x88u}; }
    Value<uint32_t> xer() const { return {address + 0x8Cu}; }
    uint32_t f(uint32_t i) const { return address + 0x90u + 8u * i; }  // 8 bytes each, as ps1
    Value<uint32_t> fpscr() const { return {address + 0x194u}; }
    Value<uint32_t> srr0() const { return {address + 0x198u}; }  // where it goes on
    Value<uint32_t> srr1() const { return {address + 0x19Cu}; }  // its msr
    Value<uint16_t> state() const { return {address + 0x1A2u}; }
    Value<uint32_t> gqr(uint32_t i) const { return {address + 0x1A4u + 4u * i}; }
    uint32_t ps1(uint32_t i) const { return address + 0x1C8u + 8u * i; }  // second halves of the float registers
};

constexpr uint32_t kExternalInterrupt = 4u, kDecrementer = 8u;  // exceptions: a device asks, and the timer runs out
constexpr Value<uint32_t> exception_handler(uint32_t exception) { return {0x80003000u + exception * 4u}; }
constexpr uint32_t kMsrInterruptsOn = 0x8000u;  // bit of the processor's msr
constexpr Value<uint32_t> current_context() { return {0x800000C0u}; }  // OsContext, its physical address

// OSThread. It starts with its OsContext.
struct OsThread {
    uint32_t address;

    OsContext context() const { return {address}; }
    Value<uint16_t> state() const { return {address + 0x2C8u}; }  // 1 ready, 2 running, 4 waiting, 8 ending
    Value<uint32_t> suspended() const { return {address + 0x2CCu}; }  // times
    Value<uint32_t> priority() const { return {address + 0x2D0u}; }   // 0 is the most
    Value<uint32_t> queue() const { return {address + 0x2DCu}; }      // what it waits for
    Value<uint32_t> next() const { return {address + 0x2FCu}; }       // in the list of all the threads
};
constexpr Value<uint32_t> first_thread() { return {0x800000DCu}; }
constexpr Value<uint32_t> current_thread() { return {0x800000E4u}; }

// A function's frame on the stack: from each one to its caller's.
struct StackFrame {
    uint32_t address;

    Value<uint32_t> caller() const { return {address}; }
    Value<uint32_t> return_address() const { return {address + 0x4u}; }  // of the function this one called
};

// The memory card in slot A, in the game's card library (its CARDControl block): how its last operation ended, or that
// one is under way.
constexpr int32_t kCardBusy = -1;
constexpr Value<int32_t> card_result() { return {0x8040E024u}; }

// The game's memory allocator: blocks in address order, the free ones also in a list. Each starts with this header.
struct HeapBlock {
    static constexpr uint32_t kHeaderSize = 0x20u;
    uint32_t address;

    Value<uint32_t> previous_free() const { return {address}; }
    Value<uint32_t> next_free() const { return {address + 0x4u}; }
    Value<uint32_t> above() const { return {address + 0x8u}; }  // the next one in memory
    Value<uint32_t> below() const { return {address + 0xCu}; }
    Value<uint32_t> size() const { return {address + 0x10u}; }  // with the header
};
constexpr Value<uint32_t> first_free_block() { return {0x8042C0ACu}; }
constexpr Value<uint32_t> last_free_block() { return {0x8042C0A8u}; }

// ---- Files of the disc ----

// The header of main.dol, the game's program: where each section is in the file and in memory, and its size.
struct DolHeader {
    static constexpr uint32_t kSize = 0x100u, kNumSections = 18u;
    static constexpr uint32_t kFirstDataSection = 7u;  // before it, code
    const uint8_t* data;

    uint32_t offset(uint32_t i) const { return Number( i * 4); }
    uint32_t address(uint32_t i) const { return Number( 0x48 + i * 4); }
    uint32_t size(uint32_t i) const { return Number( 0x90 + i * 4); }
    uint32_t bss() const { return Number( 0xD8); }  // variables that start at 0
    uint32_t bss_size() const { return Number( 0xDC); }

private:
    uint32_t Number(uint32_t at) const {
        return uint32_t(data[at]) << 24 | uint32_t(data[at + 1]) << 16 | uint32_t(data[at + 2]) << 8 | data[at + 3];
    }
};

}  // namespace sh::game
