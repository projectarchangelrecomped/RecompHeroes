// Shared RenderWare compressed keyframe utilities and Amy's wall pose.
#pragma once
#include "runtime.h"

namespace sh::anim {
float KfDec(uint16_t c);
uint16_t KfEnc(float f);
void PutBe32(uint8_t* p, uint32_t v);
void PutBe16(uint8_t* p, uint16_t v);

struct OutKey {
    float t;
    uint32_t order;
    uint8_t raw[0x18];
};
using Tracks = std::vector<std::vector<OutKey>>;
bool Pack(const Tracks& tracks, uint32_t stride, uint32_t address, uint32_t limit, uint32_t& count, bool closeLoop);
void PrepareWall();
void WallRequested(uint32_t player);
void AmyLoaded(PPCContext& ctx, uint32_t player);
void AmyRelease(PPCContext& ctx, uint32_t player);

// ---- The animations of the characters in the game's memory ----

// The game's animations, by id: what is loaded of each one.
struct AnimationEntry {
    static constexpr uint32_t kUsedByAmy = 1u << 6;  // in users: a bit per character
    uint32_t address;

    game::Value<uint32_t> id() const { return {address}; }
    game::Value<uint32_t> users() const { return {address + 4u}; }
    game::Value<uint32_t> header() const { return {address + 8u}; }  // AnimationHeader
    game::Value<uint32_t> keys() const { return {address + 12u}; }   // where they are in the sound chip's memory
};
constexpr AnimationEntry animation_entry(uint32_t id) { return {0x802AD280u + 16u * id}; }
constexpr game::Value<uint32_t> animation_name(uint32_t id) { return {0x80258E84u + 4u * id}; }  // its file's name

struct AnimationHeader {
    static constexpr uint32_t kSize = 24u, kSizeWithScales = 48u;
    uint32_t address;

    game::Value<uint32_t> interpolator() const { return {address}; }  // Interpolator
    game::Value<uint32_t> key_count() const { return {address + 4u}; }
    game::Value<uint32_t> flags() const { return {address + 8u}; }
    game::Value<float> duration() const { return {address + 12u}; }  // seconds
    game::Value<uint32_t> loaded_keys() const { return {address + 16u}; }  // in the RAM; 0 while not there
    game::Value<uint32_t> position_scale() const { return {address + 20u}; }  // address of the two below
    game::Vec3 offset() const { return {address + 24u}; }  // position = key * scale + offset
    game::Vec3 scale() const { return {address + 36u}; }
};

// How the keys of an animation are read (RtAnimInterpolator).
struct Interpolator {
    static constexpr uint32_t kSize = 48u, kKeySize = 24u;
    uint32_t address;

    game::Value<uint32_t> stride() const { return {address + 4u}; }  // bytes a key takes once loaded
    game::Value<uint32_t> key_size() const { return {address + 8u}; }
    game::Value<uint32_t> key_size_again() const { return {address + 0x2Cu}; }  // the same in the ones supported
};

// The clips of a character, by what they are for: which animation each one plays.
struct ClipDefinition {
    static constexpr uint32_t kSize = 24u;
    uint32_t address;

    game::Value<uint16_t> animation() const { return {address}; }
    game::Value<uint16_t> number() const { return {address + 4u}; }  // its own place in the list
    game::Value<float> first_frame() const { return {address + 8u}; }  // 60 a second
    game::Value<float> last_frame() const { return {address + 12u}; }  // negative: until its end
    game::Value<float> speed() const { return {address + 20u}; }
};

// What plays the clips of a character. It keeps the last ones it used.
struct ClipPlayer {
    static constexpr uint32_t kKept = 14u;
    uint32_t address;

    game::Value<uint16_t> playing() const { return {address + 4u}; }  // its place in the list of definitions
    game::Value<uint32_t> definitions() const { return {address + 0x30u}; }
    game::Value<uint32_t> model() const { return {address + 0x34u}; }  // RpClump
    game::Value<uint16_t> kept(uint32_t i) const { return {address + 0x44u + 2u * i}; }
};
}  // namespace sh::anim
