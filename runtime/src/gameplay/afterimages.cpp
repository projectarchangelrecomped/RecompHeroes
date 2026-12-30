// After-images: the last poses of a character, drawn again behind it in one flat, see-through colour. Whoever wants them
// calls AfterImages in every game frame; when it stops, they go out by themselves. Which moves leave them:
// afterimage_moves.cpp.
// Cheap on purpose: the model is the one the game keeps to cast the character's shadow (K_SONIC_LOCATOR.DFF and the
// like: ~320 triangles instead of ~2400, no textures). It is already loaded and has the same bones as the character,
// so a copy is that model drawn with the bones the character had some frames ago.
#include "afterimages.h"

#include <algorithm>
#include <cmath>
#include <cstring>

#include "ppc_recomp_shared.h"

namespace sh {
uint32_t g_afterimage = 0;  // the copy being drawn, from 1; 0: none

namespace {
constexpr uint32_t kMostFollowing = 15, kMostStaying = 32;  // of a character, at once
constexpr uint32_t kMostCopies = kMostFollowing + kMostStaying;
constexpr uint32_t kMostApart = 30, kLongestFade = 180;  // frames
constexpr int kFramesPerSecond = 60;

using namespace afterimages;

// The light model (RpClump) that casts the shadow, in EffShadow, which is part of every character. 0: it has no second.
constexpr uint32_t kShadow = 0x9ECu;
uint32_t ShadowModel(game::Character who, uint32_t model) { return Read32(who.address + kShadow + 0x30u + model * 4u); }

// The same bones as the character's, but as if it stood at the origin.
Skeleton SkeletonOfPiece(uint32_t piece) {
    constexpr uint32_t kPlaceInPiece = 0x8029BB34u;  // where the skin plugin keeps it
    return {Read32(piece + Read32(kPlaceInPiece))};
}
// Not valid: it is made of loose parts, each one on a bone (Omega's).
Skeleton SkeletonOfSkin(uint32_t model) {
    for (const uint32_t piece : PiecesOf(model))
        if (const Skeleton bones = SkeletonOfPiece(piece); bones.valid())
            return bones;
    return {0u};
}

struct Trail {
    uint64_t last_frame = 0;  // of the last call
    std::vector<Pose> poses;  // the last ones, each in the place of its frame

    // The pose of `age` frames ago, or null: not kept.
    const Pose* Ago(uint32_t age) const {
        const uint64_t frame = g_frames_played - age;
        const Pose& pose = poses[frame % poses.size()];
        return pose.frame == frame ? &pose : nullptr;
    }
};
Trail g_trails[game::kMaxCharacters];  // by Character::slot

uint32_t FadeFrames(const AfterImageLook& look) {
    return uint32_t(std::clamp(look.fade_ms * kFramesPerSecond / 1000, 1, int(kLongestFade)));
}
}  // namespace

namespace afterimages {
std::vector<uint32_t> PiecesOf(uint32_t model) {
    constexpr uint32_t kLinkInPiece = 0x40u;
    std::vector<uint32_t> pieces;
    for (uint32_t link = Read32(model + 8u); link != model + 8u; link = Read32(link))
        pieces.push_back(link - kLinkInPiece);
    return pieces;
}

Skeleton SkeletonOf(game::Character who, uint32_t model) {
    return {Read32((model == 0u ? who.animation_player() : who.second_animation_player()) + 0x38u)};
}

AfterImageLook WithinLimits(AfterImageLook look) {
    look.copies = std::clamp(look.copies, 1, int(kMostFollowing));
    look.frames_apart = std::clamp(look.frames_apart, 1, int(kMostApart));
    look.fade_ms = std::clamp(look.fade_ms, 0, int(kLongestFade) * 1000 / kFramesPerSecond);
    return look;
}

uint32_t FramesKept(const AfterImageLook& look, bool stays) {
    return stays ? FadeFrames(look) : uint32_t(look.copies * look.frames_apart);
}

std::optional<Copy> CopyOf(const Pose& pose, uint32_t age) {
    const uint32_t apart = uint32_t(pose.look.frames_apart);
    if (pose.stays) {  // one in every `apart` frames, more if they would be too many at once
        const uint32_t fade = FadeFrames(pose.look), gap = std::max(apart, fade / (kMostStaying - 1u) + 1u);
        if (age > fade || pose.frame % gap != 0u)
            return std::nullopt;
        const uint32_t at_once = fade / gap + 1u;  // and one more, so that none takes the vertices of one still seen
        return Copy{uint32_t(kMostFollowing + 1u + pose.frame / gap % (at_once + 1u)), float(age) / float(fade)};
    }
    const uint32_t copies = uint32_t(pose.look.copies), number = age / apart;
    if (age % apart != 0u || number > copies)
        return std::nullopt;
    return Copy{number, copies < 2u ? 0.0f : float(number - 1u) / float(copies - 1u)};
}
}  // namespace afterimages

void AfterImages(game::Character who, const AfterImageLook& wanted, bool stays) {
    const AfterImageLook look = WithinLimits(wanted);
    Trail& trail = g_trails[who.slot() % game::kMaxCharacters];
    if (const size_t kept = FramesKept(look, stays) + 1u; kept > trail.poses.size()) {
        std::vector<Pose> poses(kept);
        for (Pose& pose : trail.poses)
            if (pose.frame + trail.poses.size() > g_frames_played)
                poses[pose.frame % kept] = std::move(pose);
        trail.poses = std::move(poses);
    }
    Pose& pose = trail.poses[g_frames_played % trail.poses.size()];
    pose.frame = trail.last_frame = g_frames_played;
    pose.stays = stays;
    pose.look = look;
    for (uint32_t model = 0; model < kModels; ++model) {
        const Skeleton bones = SkeletonOf(who, model);
        pose.bones[model].clear();
        if (bones.valid())
            pose.bones[model].assign(bones.matrices(), bones.matrices() + bones.size());
    }
}
}  // namespace sh

PPC_EXTERN_FUNC(sub_801F370C);  // GXSetDrawSync(mark)
PPC_EXTERN_FUNC(sub_8019E8EC);  // RwFrameGetLTM(frame): its place in the world
PPC_EXTERN_FUNC(sub_8014FF2C);  // RpClumpRender(model)
PPC_EXTERN_FUNC(sub_80194294);  // RwRenderStateGet(state, address)
PPC_EXTERN_FUNC(sub_80194234);  // RwRenderStateSet(state, value)

namespace sh::afterimages {
void Call(const PPCContext& ctx, uint8_t* base, void (*function)(PPCContext&, uint8_t*), uint32_t a, uint32_t b, uint32_t c) {
    PPCContext own = ctx;
    own.r[3] = a;
    own.r[4] = b;
    own.r[5] = c;
    function(own, base);
}

DrawingState::DrawingState(const PPCContext& ctx, uint8_t* base, States wanted)
    : before_(std::move(wanted)), ctx_(ctx), base_(base) {
    PPCContext own = ctx;
    own.r[1] -= 0x40u;  // room for what RwRenderStateGet writes
    const uint32_t room = uint32_t(own.r[1]) + 0x10u;
    for (auto& [state, value] : before_) {
        Call(own, base, sub_80194294, state, room);
        const uint32_t before = Read32(room);
        Call(own, base, sub_80194234, state, value);
        value = before;
    }
}
DrawingState::~DrawingState() {
    for (const auto& [state, value] : before_)
        Call(ctx_, base_, sub_80194234, state, value);
}
}  // namespace sh::afterimages

namespace {
// Of an after-image: depth tested but not written, no texture. Glowing: as the game draws the ball of a character
// (RenderEffBall), its light added to what is behind, both sides, without fog. Else: mixed with what is behind.
sh::afterimages::DrawingState::States StatesFor(bool glows) {
    using State = sh::afterimages::DrawingState;
    State::States states = {{State::kTexture, 0}, {State::kDepthTest, 1}, {State::kDepthWrite, 0}, {State::kSource, State::kAlpha},
                            {State::kSeeThrough, 1}};
    if (glows)
        states.insert(states.end(), {{State::kBehind, State::kOne}, {State::kFog, 0}, {State::kSides, State::kBoth}});
    else
        states.insert(states.end(), {{State::kBehind, State::kOneMinusAlpha}, {State::kSides, State::kFront}});
    return states;
}

std::vector<sh::afterimages::MovedVertices> g_vertices[sh::afterimages::kViewer + 1u][sh::afterimages::kModels];
// Of the copy being drawn, the ones that need no moving: they were already of that pose the last time.
std::vector<uint32_t> g_already_moved;

// How much of the game's memory for models the silhouettes have.
uint32_t RoomTaken() {
    uint32_t bytes = 0;
    for (const auto& of_character : g_vertices)
        for (const auto& of_model : of_character)
            for (const sh::afterimages::MovedVertices& piece : of_model)
                bytes += piece.kept() ? piece.size() : 0u;
    return bytes;
}

// A light model in one flat colour, and wherever it is put, while this exists. Then it is as it was: the game casts the
// shadow with it.
class LightModel {
public:
    // `bones`: what moves it, a skin or loose parts. `vertices`: of the game and of each copy, kept between frames.
    LightModel(const PPCContext& ctx, uint8_t* base, uint32_t model, sh::afterimages::Skeleton bones, bool is_skin,
               std::vector<sh::afterimages::MovedVertices>& vertices)
        : ctx_(ctx), base_(base), model_(model), vertices_(vertices) {
        using sh::Read32;
        constexpr uint32_t kUnlit = 0x8042F3E4u;  // what the game multiplies the colour of a thing without light by: black
        Change(kUnlit, 0xFFFFFFFFu);
        for (const uint32_t piece : sh::PiecesOf(model)) {
            const bool skin = sh::SkeletonOfPiece(piece).valid();
            if (!skin && is_skin) {  // the loose triangles that some models have
                Change(piece, Read32(piece) & ~kDrawn);
                continue;
            }
            const uint32_t geometry = Read32(piece + 0x18u);
            Change(geometry + 8u, (Read32(geometry + 8u) & ~kLit) | kInMaterialColour);
            for (uint32_t i = 0; i < Read32(geometry + 0x24u); ++i) {
                colours_.push_back(Read32(Read32(geometry + 0x20u) + i * 4u) + 4u);
                Change(colours_.back(), 0u);
            }
            const sh::game::rw::Matrix place{Call(sub_8019E8EC, sh::game::rw::object_frame(piece))};
            if (!skin)
                continue;
            geometries_.push_back(geometry);
            places_.push_back({place, bones.matrix(0)});
        }
        for (uint32_t i = 0; !is_skin && i < bones.count(); ++i)
            if (const uint32_t frame = bones.frame(i); frame != 0u)
                places_.push_back({sh::game::rw::Frame{frame}.world(), bones.matrix(i)});
        for (const auto& [place, bone] : places_)
            for (uint32_t word = 0; word < bones.kMatrixSize; word += 4u)
                Change(place.address + word, Read32(place.address + word));
        vertices_.resize(geometries_.size() * (sh::kMostCopies + 1u));
        for (uint32_t piece = 0; piece < geometries_.size(); ++piece) {
            Of(0, piece).Take(geometries_[piece]);
            sizes_.push_back(Of(0, piece).size());
        }
    }
    ~LightModel() {
        for (uint32_t piece = 0; piece < geometries_.size(); ++piece)
            Of(0, piece).Give(geometries_[piece], sizes_[piece]);
        for (auto it = before_.rbegin(); it != before_.rend(); ++it)
            sh::Write32(it->first, it->second);
    }
    LightModel(const LightModel&) = delete;

    // With the bones where that pose has them. A skin goes where its first bone is: the game keeps the vertices as small
    // whole numbers from the model's place, and so those of a pose are the same wherever the character is now.
    void Draw(uint32_t copy, uint32_t rgba, uint64_t pose) {
        if (!geometries_.empty() && !Of(copy, 0).kept() && RoomTaken() > kMostRoom)
            return;
        for (const uint32_t colour : colours_)
            sh::Write32(colour, rgba);
        for (const auto& [place, bone] : places_) {
            std::memcpy(base_ + place.address, base_ + bone.address, sh::afterimages::Skeleton::kMatrixSize);
            place.flags() = bone.flags() & ~sh::game::rw::Matrix::kIsIdentity;
        }
        for (uint32_t piece = 0; piece < geometries_.size(); ++piece)
            if (Of(copy, piece).Give(geometries_[piece], sizes_[piece]) && Of(copy, piece).pose() == pose)
                g_already_moved.push_back(Of(copy, piece).address());
        sh::g_afterimage = copy;
        Call(sub_8014FF2C, model_);
        sh::g_afterimage = 0;
        g_already_moved.clear();
        for (uint32_t piece = 0; piece < geometries_.size(); ++piece)
            Of(copy, piece).Take(geometries_[piece], pose);
    }

private:
    static constexpr uint32_t kLit = 0x20u, kInMaterialColour = 0x40u;  // RpGeometryFlag
    static constexpr uint32_t kDrawn = 0x0400u;                         // rpATOMICRENDER, in the first word of a piece
    static constexpr uint32_t kMostRoom = 0x40000u;                     // a quarter of that memory: some 85 silhouettes
    PPCContext ctx_;
    uint8_t* base_;
    uint32_t model_;
    std::vector<sh::afterimages::MovedVertices>& vertices_;
    std::vector<std::pair<uint32_t, uint32_t>> before_;
    std::vector<uint32_t> geometries_, colours_, sizes_;
    std::vector<std::pair<sh::game::rw::Matrix, sh::game::rw::Matrix>> places_;  // of each piece, and the bone it goes with

    void Change(uint32_t address, uint32_t value) {
        before_.push_back({address, sh::Read32(address)});
        sh::Write32(address, value);
    }
    uint32_t Call(void (*function)(PPCContext&, uint8_t*), uint32_t a) {
        PPCContext c = ctx_;
        c.r[3] = a;
        function(c, base_);
        return uint32_t(c.r[3]);
    }
    sh::afterimages::MovedVertices& Of(uint32_t copy, uint32_t piece) { return vertices_[copy * geometries_.size() + piece]; }
};

// 0 to 1: a copy that is almost where the character is would hide it, and where the camera is would fill the picture.
// `whole_at`: from how far it is seen whole.
float Apart(sh::game::Vec3 copy, sh::game::Vec3 other, float whole_at) {
    const float hidden = whole_at / 3.0f;
    const float distance = std::hypot(copy[0] - other[0], copy[1] - other[1], copy[2] - other[2]);
    return whole_at <= 0.0f ? 1.0f : std::clamp((distance - hidden) / (whole_at - hidden), 0.0f, 1.0f);
}

// 0 to 255.
uint32_t Opacity(const sh::afterimages::Pose& pose, float old, float apart) {
    const float newest = float(pose.look.newest), oldest = pose.stays ? 0.0f : float(pose.look.oldest);
    const float sides = pose.look.glows ? 2.0f : 1.0f;  // when they glow, the light of both sides is added
    return uint32_t(std::clamp((newest + (oldest - newest) * old) / 100.0f * apart / sides, 0.0f, 1.0f) * 255.0f);
}

// The colour to draw with. What glows is added to what is behind, its front over its back: it looks twice as bright. That
// is how the ball of each character looks, and so it does without glow. The game leaves the colour of the ball white
// until the character becomes one for the first time.
uint32_t ColourOf(sh::game::Character who, const sh::AfterImageLook& look) {
    constexpr uint32_t kNotYet = 0xFFFFFFFFu;
    const uint32_t ball = who.ball_colour(), ribbon = sh::game::ribbon_colour(who.id());
    uint32_t channels[3];
    for (uint32_t i = 0; i < 3u; ++i) {
        const uint32_t shift = 24u - 8u * i;
        channels[i] = ball != kNotYet ? ball >> shift & 0xFFu : std::min((ribbon >> shift & 0xFFu) * 2u, 0xFFu);
    }
    for (uint32_t i = 0; i < 3u; ++i)
        if (look.own_colour != 0)
            channels[i] = uint32_t(look.rgb[i]) / (look.glows ? 2u : 1u);
        else if (!look.glows)
            channels[i] = std::min(channels[i] * 2u, 0xFFu);
    return channels[0] << 24 | channels[1] << 16 | channels[2] << 8;
}

}  // namespace

void sh::afterimages::MarkVertices(const PPCContext& ctx, uint8_t* base) {
    constexpr uint32_t kMarks = 0xE000u;  // then from 0 again
    const game::Value<uint16_t> next{0x8042BE88u};
    Call(ctx, base, sub_801F370C, uint16_t(next));
    Write16(next.address, uint16_t((uint16_t(next) + 1u) % kMarks));
}

void sh::afterimages::FreeVertices(const PPCContext& ctx, uint8_t* base, uint32_t vertices) {
    for (std::vector<MovedVertices>& of_model : g_vertices[vertices]) {
        for (MovedVertices& piece : of_model)
            piece.Free(ctx, base);
        of_model.clear();
    }
}

void sh::afterimages::Draw(PPCContext& ctx, uint8_t* base, game::Character who,
                           const std::vector<std::pair<const Pose*, Copy>>& copies, uint32_t vertices) {
    constexpr float kWholeFromCamera = 45.0f;
    const game::rw::Camera in_use{Read32(Read32(0x8042C9A4u))};  // RwEngineInstance: the first is the camera that draws
    const game::Vec3 camera = game::rw::Frame{in_use.frame()}.world().position();
    for (uint32_t i = 0; i < kModels; ++i) {
        const uint32_t model = ShadowModel(who, i);
        if (!IsGuestRam(model))
            continue;
        const Skeleton skin = SkeletonOfSkin(model), parts{skin.valid() || i != 0u ? 0u : Read32(who.address + kShadow + 0x38u)};
        const Skeleton bones = skin.valid() ? skin : parts;
        if (!bones.valid())
            continue;
        const std::vector<uint8_t> now(bones.matrices(), bones.matrices() + bones.size());
        const game::Vec3 character = SkeletonOf(who, i).root();
        {
            LightModel light(ctx, base, model, bones, skin.valid(), g_vertices[vertices][i]);
            for (const bool glows : {false, true}) {  // those that glow last
                if (std::none_of(copies.begin(), copies.end(), [&](const auto& c) { return c.first->look.glows == glows; }))
                    continue;
                const DrawingState state(ctx, base, StatesFor(glows));
                for (const auto& [pose, copy] : copies) {
                    if (pose->look.glows != glows || pose->bones[i].size() != now.size())
                        continue;
                    std::memcpy(bones.matrices(), pose->bones[i].data(), now.size());
                    const float apart = std::min(Apart(bones.root(), character, float(pose->look.whole_at)),
                                                 Apart(bones.root(), camera, kWholeFromCamera));
                    if (const uint32_t opacity = Opacity(*pose, copy.old, apart); opacity != 0u)
                        light.Draw(copy.number, ColourOf(who, pose->look) | opacity, pose->frame);
                }
            }
        }
        std::memcpy(bones.matrices(), now.data(), now.size());
    }
    MarkVertices(ctx, base);
}

namespace {
void DrawAfterImages(PPCContext& ctx, uint8_t* base, sh::game::Character who) {
    using namespace sh;
    const uint32_t slot = who.slot() % game::kMaxCharacters;
    const Trail& trail = g_trails[slot];
    if (g_frames_played - trail.last_frame >= trail.poses.size()) {
        FreeVertices(ctx, base, slot);
        return;
    }
    std::vector<std::pair<const Pose*, Copy>> copies;  // from the oldest to the newest
    for (uint32_t age = uint32_t(trail.poses.size()) - 1u; age != 0u; --age)
        if (const Pose* pose = trail.Ago(age))
            if (const auto copy = CopyOf(*pose, age))
                copies.push_back({pose, *copy});
    if (!copies.empty())
        Draw(ctx, base, who, copies, slot);
}

// What of a character can be seen through is drawn after the stage; its after-images too.
template <void (*Original)(PPCContext&, uint8_t*)>
void DrawSeeThrough(PPCContext& ctx, uint8_t* base) {
    const sh::game::Character who{uint32_t(ctx.r[3])};
    Original(ctx, base);
    DrawAfterImages(ctx, base, who);
}
}  // namespace

// The game has found room for the vertices of a skin, and is going to move them there with the bones. (r5: of its piece)
PPC_EXTERN_FUNC(sub_802267A4_orig);
void wrap_fn_802267A4(PPCContext& ctx, uint8_t* base) {
    const uint32_t vertices = uint32_t(ctx.r[5]) + 0xCu;
    sub_802267A4_orig(ctx, base);
    g_ppc_patch_on[sh::game::kPatchVerticesStay] =
        std::find(g_already_moved.begin(), g_already_moved.end(), sh::Read32(vertices)) != g_already_moved.end();
}

PPC_EXTERN_FUNC(sub_8006ABAC_orig);
PPC_EXTERN_FUNC(sub_80075CB4_orig);
PPC_EXTERN_FUNC(sub_8007FF78_orig);
void wrap_fn_8006ABAC(PPCContext& ctx, uint8_t* base) { DrawSeeThrough<sub_8006ABAC_orig>(ctx, base); }  // Power
void wrap_fn_80075CB4(PPCContext& ctx, uint8_t* base) { DrawSeeThrough<sub_80075CB4_orig>(ctx, base); }  // Fly
void wrap_fn_8007FF78(PPCContext& ctx, uint8_t* base) { DrawSeeThrough<sub_8007FF78_orig>(ctx, base); }  // Speed
