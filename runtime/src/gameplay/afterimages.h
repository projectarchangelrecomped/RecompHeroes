// What the files of the after-images share: afterimages.cpp, afterimage_moves.cpp and afterimage_viewer.cpp, and in
// debugHeroes afterimages_by_character.cpp.
#pragma once
#include <array>
#include <optional>
#include <utility>
#include <vector>

#include <aurora/recomp_bridge.h>

#include "ppc_recomp_shared.h"
#include "runtime.h"

PPC_EXTERN_FUNC(sub_80197384);  // RwResourcesFreeResEntry(room)

namespace sh::afterimages {
constexpr uint32_t kCharacters = 12;  // game::CharacterId
constexpr uint32_t kModels = 2;  // of a character: the body, and what moves by itself (tails, wings), which few have

// The bones of a model in the game's memory (RpHAnimHierarchy): a matrix for each, where it is in the world.
struct Skeleton {
    static constexpr uint32_t kMatrixSize = 64u, kMostBones = 128u;
    uint32_t address;

    uint32_t count() const { return Read32(address + 4u); }
    uint32_t size() const { return count() * kMatrixSize; }
    uint8_t* matrices() const { return g_base + Read32(address + 8u); }
    game::rw::Matrix matrix(uint32_t bone) const { return {Read32(address + 8u) + bone * kMatrixSize}; }
    game::Vec3 root() const { return matrix(0).position(); }
    bool valid() const {
        return IsGuestRam(address) && count() - 1u < kMostBones && IsGuestRam(Read32(address + 8u), size());
    }

    game::Value<uint32_t> hangs_from() const { return {address + 0x14u}; }  // RwFrame
    // How each bone hangs from the ones before it (RpHAnimNodeInfo), and the piece of the model it moves; 0: none.
    static constexpr uint32_t kLast = 1u, kHasSibling = 2u;
    game::Value<uint32_t> links(uint32_t bone) const { return {Read32(address + 0x10u) + bone * 16u + 8u}; }
    game::Value<uint32_t> frame(uint32_t bone) const { return {Read32(address + 0x10u) + bone * 16u + 12u}; }
};
Skeleton SkeletonOf(game::Character who, uint32_t model);  // the ones that move the character

// The bones of a character in one frame, and how its after-image was wanted then.
struct Pose {
    uint64_t frame = 0;  // g_frames_played: in a pause the trail stands still too
    bool stays = false;
    AfterImageLook look;
    std::array<std::vector<uint8_t>, kModels> bones;
};

// An after-image to draw in this frame.
struct Copy {
    uint32_t number;  // from 1: the same one from one frame to the next
    float old;        // 0 the newest, 1 the oldest
};
AfterImageLook WithinLimits(AfterImageLook look);
uint32_t FramesKept(const AfterImageLook& look, bool stays);
std::optional<Copy> CopyOf(const Pose& pose, uint32_t age);  // whether the pose of `age` frames ago is one of them

// How things are drawn, changed while this exists (RwRenderState).
class DrawingState {
public:
    enum State : uint32_t { kTexture = 1, kDepthTest = 6, kDepthWrite = 8, kSource = 10, kBehind = 11, kSeeThrough = 12, kFog = 14, kSides = 20 };
    static constexpr uint32_t kOne = 2, kAlpha = 5, kOneMinusAlpha = 6;  // RwBlendFunction
    static constexpr uint32_t kBoth = 1, kFront = 2;                     // RwCullMode: what is left
    using States = std::vector<std::pair<State, uint32_t>>;

    DrawingState(const PPCContext& ctx, uint8_t* base, States wanted);
    ~DrawingState();
    DrawingState(const DrawingState&) = delete;

private:
    States before_;
    const PPCContext& ctx_;
    uint8_t* base_;
};

// Calls a function of the game with those arguments, without touching the registers of whoever calls.
void Call(const PPCContext& ctx, uint8_t* base, void (*function)(PPCContext&, uint8_t*), uint32_t a, uint32_t b = 0,
          uint32_t c = 0);

// The vertices of a piece as the bones leave them, in the game's memory for models. The game keeps one set for each
// piece, and to draw it twice in a frame it asks for room for another, which it does not give back until there is none
// left: 1 MB, that a model drawn twice in every frame fills in half a second. So whoever draws one again keeps its own.
class MovedVertices {
public:
    // Takes the ones the game has now for this piece, of the pose of that frame. A piece that a single bone moves
    // (Espio's horn) has the model's own there: those stay.
    void Take(uint32_t geometry, uint64_t pose = 0) {
        pose_ = pose;
        const uint32_t place = PlaceInGame(geometry);
        address_ = place == 0u ? 0u : Read32(place);
        normals_ = HasNormals(geometry) ? Read32(place + kToNormals) : 0u;
        if (address_ == 0u || !in_a_room()) {
            address_ = 0u;
            return;
        }
        Write32(place, 0u);
        owner() = own_note();
        static uint16_t s_last_label = 0;
        if (++s_last_label == 0u)  // what the game leaves in a room that it takes back
            ++s_last_label;
        label() = label_ = s_last_label;
    }
    // Puts them back, if the game has not used their room (of `size` bytes; 0, not known) for something else.
    bool Give(uint32_t geometry, uint32_t size) const {
        const uint32_t place = PlaceInGame(geometry);
        if (place == 0u || Read32(place) != 0u || !kept() || (size != 0u && this->size() != size))
            return false;
        owner() = place;
        Write32(place, address_);
        if (normals_ != 0u)
            Write32(place + kToNormals, normals_);
        return true;
    }
    // Leaves the room to the game.
    void Free(const PPCContext& ctx, uint8_t* base) {
        if (kept())
            Call(ctx, base, sub_80197384, room());
        address_ = 0u;
    }
    bool kept() const { return address_ != 0u && in_a_room() && owner() == own_note() && label() == label_; }
    uint32_t size() const { return address_ == 0u ? 0u : Read32(room() + 8u); }
    uint32_t address() const { return address_; }
    uint64_t pose() const { return pose_; }

private:
    static constexpr uint32_t kToNormals = 8u;  // the game keeps where they are after where the vertices are: same room
    uint32_t address_ = 0, normals_ = 0;
    uint64_t pose_ = 0;
    uint16_t label_ = 0;  // another every time they are taken

    // Right before them, what the game notes of that room (RwResEntry). When it takes it back, it writes a 0 where the
    // owner says: there, over the label.
    uint32_t room() const { return Read32(address_ - 4u); }
    bool in_a_room() const { return room() == address_ - 0x20u; }
    game::Value<uint32_t> owner() const { return {room() + 0x10u}; }
    uint32_t own_note() const { return room() + 0x18u; }  // the mark of its last use, and 2 spare bytes
    game::Value<uint16_t> label() const { return {room() + 0x1Au}; }

    static bool HasNormals(uint32_t geometry) {
        constexpr uint32_t kNormals = 0x10u;  // RpGeometryFlag
        return PlaceInGame(geometry) != 0u && (Read32(geometry + 8u) & kNormals) != 0u;
    }
    static uint32_t PlaceInGame(uint32_t geometry) {
        const uint32_t instance = Read32(geometry + 0x58u);
        return instance == 0u ? 0u : instance + 0x24u;
    }
};

std::vector<uint32_t> PiecesOf(uint32_t model);  // what a model (RpClump) is made of (RpAtomic)
// They can be used again once the graphics card has passed the mark that comes after them, and the game only puts one
// when it is about to wait for it.
void MarkVertices(const PPCContext& ctx, uint8_t* base);

// Each copy keeps its vertices between frames: the view of the menu has its own.
constexpr uint32_t kViewer = game::kMaxCharacters;  // instead of a Character::slot
void Draw(PPCContext& ctx, uint8_t* base, game::Character who, const std::vector<std::pair<const Pose*, Copy>>& copies,
          uint32_t vertices);
void FreeVertices(const PPCContext& ctx, uint8_t* base, uint32_t vertices);  // when they are not going to be drawn again

// How the view of the menu acts a move out (afterimage_moves.cpp).
bool DoesATrick(game::Character who);   // in the air: one of the three of the Speed characters
bool RunsAtLeast(game::Character who, int percent);  // of its top speed
bool AfterHoming(game::Character who);  // in the air since a Homing Attack that hit

struct Acting {
    uint16_t animation = 0;            // by its place in the list of the character
    float forward = 0.0f, up = 0.0f;  // units a frame
    bool falls = false;                // and comes down after going up
};
struct Act : Acting {
    bool leaves = true;  // after-images
    bool stays = false;
    AfterImageLook look;
};
Act Running(int type);  // with the after-images of a type: 0 follows, 1 stays
Act ActOf(int move);     // one of those of the four Speed characters at once, by its place in the menu

// ---- debugHeroes only ----
bool ByCharacter(game::Character who);  // leaves the after-images chosen for that character alone; false: none now
int MoveCountOf(int character);         // for the menu
AuroraAfterImageMove MenuMoveOf(int character, int nth);
Act ActOf(uint32_t character, int move);  // `move`: its place among the ones of that character
}  // namespace sh::afterimages
