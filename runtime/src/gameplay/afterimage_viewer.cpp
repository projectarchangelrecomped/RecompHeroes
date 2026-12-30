// The live view of the After-image pages: the character's own model doing the move of the row, with its trail as it is
// set, in a window of the menu. The game keeps drawing the stage behind the menu while it is paused: once a frame is
// finished, the character is drawn again in a corner of it, with another pose and another camera, and the menu leaves
// that corner uncovered. Nothing of the game changes: what is touched is put back before going on.
#include <algorithm>
#include <array>
#include <bit>
#include <cfloat>
#include <cmath>
#include <cstring>
#include <map>
#include <mutex>
#include <tuple>

#include "afterimages.h"
#include "anim_retarget.h"
#include "bytes.h"
#include "ppc_recomp_shared.h"

PPC_EXTERN_FUNC(sub_8019CC28);  // RwCameraBeginUpdate(camera)
PPC_EXTERN_FUNC(sub_8019CC00);  // RwCameraEndUpdate(camera)
PPC_EXTERN_FUNC(sub_8014FF2C);  // RpClumpRender(model)
PPC_EXTERN_FUNC(sub_8019E8EC);  // RwFrameGetLTM(frame): its place in the world
PPC_EXTERN_FUNC(sub_80052BE0);  // the lights of the stage for the characters

namespace sh {
namespace {
using namespace afterimages;
using Vector = std::array<float, 3>;
using Quaternion = std::array<float, 4>;

// ---- Places ----

struct Placement {
    std::array<Vector, 3> axes{{{1, 0, 0}, {0, 1, 0}, {0, 0, 1}}};
    Vector at{};
};
Vector Turned(const Vector& v, const Placement& p) {
    Vector out{};
    for (int axis = 0; axis < 3; ++axis)
        for (int i = 0; i < 3; ++i)
            out[i] += v[axis] * p.axes[axis][i];
    return out;
}
// Where something is, when `child` is where it is within `parent`.
Placement Within(const Placement& child, const Placement& parent) {
    Placement out;
    for (int axis = 0; axis < 3; ++axis)
        out.axes[axis] = Turned(child.axes[axis], parent);
    out.at = Turned(child.at, parent);
    for (int i = 0; i < 3; ++i)
        out.at[i] += parent.at[i];
    return out;
}
Placement Inverse(const Placement& p) {  // of one that only turns and moves
    Placement out;
    for (int axis = 0; axis < 3; ++axis)
        for (int i = 0; i < 3; ++i)
            out.axes[axis][i] = p.axes[i][axis];
    out.at = Turned({-p.at[0], -p.at[1], -p.at[2]}, out);
    return out;
}

Placement Read(game::rw::Matrix matrix) {
    Placement p;
    for (uint32_t axis = 0; axis < 3; ++axis)
        for (uint32_t i = 0; i < 3; ++i)
            p.axes[axis][i] = matrix.row(axis)[i];
    for (uint32_t i = 0; i < 3; ++i)
        p.at[i] = matrix.position()[i];
    return p;
}
void Write(game::rw::Matrix matrix, const Placement& p) {
    for (uint32_t axis = 0; axis < 3; ++axis)
        for (uint32_t i = 0; i < 3; ++i)
            matrix.row(axis)[i] = p.axes[axis][i];
    for (uint32_t i = 0; i < 3; ++i)
        matrix.position()[i] = p.at[i];
    matrix.flags() = matrix.flags() & ~game::rw::Matrix::kIsIdentity;
}

// ---- Animations ----

struct Key {
    float time;  // seconds
    Quaternion turn;
    Vector at;
};
struct Clip {
    float first = 0.0f, length = 0.0f;  // seconds; the part of it that the move plays
    float speed = 1.0f;
    float low = 0.0f, high = 0.0f, wide = 0.0f;  // how far from the first bone the others get, and to the sides
    std::vector<std::vector<Key>> bones;
};

// Read from the keys that the game keeps in the memory of the sound chip, packed. Empty: not this one.
Clip Load(anim::ClipPlayer player, uint16_t number, uint32_t bones) {
    const anim::ClipDefinition definition{player.definitions() + number * anim::ClipDefinition::kSize};
    const anim::AnimationEntry entry = anim::animation_entry(definition.animation());
    const anim::AnimationHeader header{entry.header()};
    if (!IsGuestRam(header.address, anim::AnimationHeader::kSizeWithScales))
        return {};
    constexpr uint32_t kKeySize = anim::Interpolator::kKeySize, kMostKeys = 20000u;
    const uint32_t count = header.key_count();
    const uint8_t* keys = count < kMostKeys ? AramPtr(entry.keys(), count * kKeySize) : nullptr;
    if (keys == nullptr || count < bones * 2u)
        return {};
    Clip clip;
    clip.bones.resize(bones);
    std::vector<uint32_t> bone_of(count);
    for (uint32_t i = 0; i < count; ++i) {
        const uint8_t* key = keys + i * kKeySize;
        const int32_t back = int32_t(Be32(key)) / int32_t(kKeySize);  // to the one before of the same bone
        if (i >= bones && (back >= 0 || uint32_t(-back) > i))
            return {};
        bone_of[i] = i < bones ? i : bone_of[i - uint32_t(-back)];
        const auto packed = [key](uint32_t n) { return anim::KfDec(uint16_t(key[8 + n * 2] << 8 | key[9 + n * 2])); };
        Key k{std::bit_cast<float>(Be32(key + 4)), {packed(0), packed(1), packed(2), packed(3)}, {}};
        for (uint32_t axis = 0; axis < 3; ++axis)
            k.at[axis] = packed(4 + axis) * float(header.scale()[axis]) + float(header.offset()[axis]);
        clip.bones[bone_of[i]].push_back(k);
    }
    constexpr float kFrames = 60.0f;  // a second
    const float last = definition.last_frame();
    clip.first = float(definition.first_frame()) / kFrames;
    clip.length = std::max((last < 0.0f ? float(header.duration()) : last / kFrames) - clip.first, 1.0f / kFrames);
    clip.speed = definition.speed();
    return clip;
}

Placement At(const std::vector<Key>& keys, float time) {
    size_t next = 1;
    while (next + 1 < keys.size() && keys[next].time < time)
        ++next;
    const Key &a = keys[next - 1], &b = keys[next];
    const float part = std::clamp((time - a.time) / std::max(b.time - a.time, 1e-5f), 0.0f, 1.0f);
    Quaternion q;
    float dot = 0.0f, size = 0.0f;
    for (int i = 0; i < 4; ++i)
        dot += a.turn[i] * b.turn[i];
    for (int i = 0; i < 4; ++i) {
        q[i] = a.turn[i] * (1.0f - part) + b.turn[i] * (dot < 0.0f ? -part : part);
        size += q[i] * q[i];
    }
    const float s = 2.0f / std::max(size, 1e-6f);
    const auto [x, y, z, w] = q;
    Placement p;
    p.axes = {{{1 - s * (y * y + z * z), s * (x * y + w * z), s * (x * z - w * y)},
               {s * (x * y - w * z), 1 - s * (x * x + z * z), s * (y * z + w * x)},
               {s * (x * z + w * y), s * (y * z - w * x), 1 - s * (x * x + y * y)}}};
    for (int i = 0; i < 3; ++i)
        p.at[i] = a.at[i] + (b.at[i] - a.at[i]) * part;
    return p;
}

// Where every bone is in the world, with the character at `root`.
std::vector<Placement> PoseOf(const Clip& clip, float time, Skeleton skeleton, const Placement& root) {
    std::vector<Placement> bones(clip.bones.size()), waiting;
    Placement parent = root;
    for (uint32_t i = 0; i < bones.size(); ++i) {
        bones[i] = Within(At(clip.bones[i], time), parent);
        const uint32_t links = skeleton.links(i);
        if (links & Skeleton::kHasSibling)
            waiting.push_back(parent);
        if ((links & Skeleton::kLast) == 0u)
            parent = bones[i];
        else if (!waiting.empty()) {
            parent = waiting.back();
            waiting.pop_back();
        }
    }
    return bones;
}

// How much room it takes.
void Measure(Clip& clip, Skeleton skeleton) {
    constexpr int kMoments = 8;
    for (int i = 0; i < kMoments; ++i)
        for (const Placement& bone : PoseOf(clip, clip.first + clip.length * float(i) / kMoments, skeleton, Placement{})) {
            clip.low = std::min(clip.low, bone.at[1]);
            clip.high = std::max(clip.high, bone.at[1]);
            clip.wide = std::max(clip.wide, std::hypot(bone.at[0], bone.at[2]));
        }
}

// ---- What to show ----

constexpr int kNobody = -2, kAnyone = -1;  // instead of a character; anyone: the first Speed one of the stage
struct Request {
    int character = kNobody, move = 0, type = 0;
    std::array<float, 4> window{};  // left, top, right and bottom, as parts of the picture
    float shape = 1.0f;             // how many times as wide as high it is on screen
};
std::mutex g_lock;
Request g_request;  // of the menu
int g_shown = 0;  // the frames for which the character is still there, since the last one with it

// What is changed in the game's memory while this exists.
class Borrowed {
public:
    void Keep(uint32_t address, uint32_t size) {
        kept_.push_back({address, std::vector<uint8_t>(g_base + address, g_base + address + size)});
    }
    Borrowed() = default;
    ~Borrowed() {
        for (auto it = kept_.rbegin(); it != kept_.rend(); ++it)
            std::memcpy(g_base + it->first, it->second.data(), it->second.size());
    }
    Borrowed(const Borrowed&) = delete;

private:
    std::vector<std::pair<uint32_t, std::vector<uint8_t>>> kept_;
};

constexpr uint32_t kWorld = 0x802B75ECu;   // the stage (RpWorld)
constexpr uint32_t kLights = 0x802D5E80u;  // CLIGHT: first, its two lights

// Puts the lights of the stage back in its list: while the pause menu is open they are in another, or in none.
void BringLights(Borrowed& borrowed) {
    constexpr uint32_t kListInWorld = 0x3Cu, kLinkInLight = 0x34u, kLinkSize = 8u;  // the next one, and the one before
    const uint32_t list = Read32(kWorld) + kListInWorld;
    borrowed.Keep(list, kLinkSize);
    uint32_t last = list;
    for (const uint32_t place : {kLights, kLights + 4u})
        if (const uint32_t light = IsGuestRam(Read32(place)) ? Read32(Read32(place) + 8u) : 0u; light != 0u) {  // RpLight
            const uint32_t link = light + kLinkInLight;
            borrowed.Keep(link, kLinkSize);
            Write32(last, link);
            Write32(link + 4u, last);
            last = link;
        }
    Write32(last, list);
    Write32(list + 4u, last);
}

// A copy of the stage's camera, in the stack, that looks from another place and draws in a part of the picture.
class Camera {
public:
    static constexpr uint32_t kRoom = 0x700u;
    static constexpr float kView = 0.32f;                    // half of the height that it sees, at distance 1
    static constexpr uint32_t kWorldInCamera = 0x8042C918u;  // where a camera keeps its stage

    Camera(const PPCContext& ctx, uint8_t* base, uint32_t room, const Placement& place, const std::array<float, 4>& window, float shape)
        : ctx_(ctx), base_(base), address_(room) {
        constexpr uint32_t kSize = 0x400u, kFrameSize = 0x100u, kRasterSize = 0x80u;
        const uint32_t original = game::camera_task().camera(), frame = room + kSize, buffer = frame + kFrameSize,
                       depth = buffer + kRasterSize;
        Copy(address_, original, kSize);
        Copy(frame, game::rw::object_frame(original), kFrameSize);
        Copy(buffer, game::rw::Camera{original}.frame_buffer(), kRasterSize);
        Copy(depth, Read32(original + 0x64u), kRasterSize);
        game::rw::object_frame(address_) = frame;
        // The frame: on its own, and not waiting for the game to work out where it is.
        const game::rw::Frame own{frame};
        own.parent() = 0u;
        own.root() = frame;
        Write32(frame, Read32(frame) & ~0xFFu);
        sh::Write(own.local(), place);
        sh::Write(own.world(), place);
        // The part of the picture.
        const game::rw::Raster whole{game::rw::Camera{original}.frame_buffer()};
        const float width = float(uint32_t(whole.width())), height = float(uint32_t(whole.height()));
        const uint32_t left = uint32_t(window[0] * width), top = uint32_t(window[1] * height);
        for (const uint32_t raster : {buffer, depth}) {
            const game::rw::Raster part{raster};
            part.width() = uint32_t(window[2] * width) - left;
            part.height() = uint32_t(window[3] * height) - top;
            Write32(raster + 0x1Cu, left << 16 | top);  // its offset
        }
        game::rw::Camera{address_}.frame_buffer() = buffer;
        Write32(address_ + 0x64u, depth);
        const float view[2] = {kView * shape, kView};
        for (uint32_t i = 0; i < 2u; ++i) {
            WriteFloat(address_ + 0x68u + i * 4u, view[i]);
            WriteFloat(address_ + 0x70u + i * 4u, 1.0f / view[i]);
        }
        PPCContext sync = ctx_;
        sync.r[3] = address_;
        CallGuest(sync, Read32(address_ + 0x10u));  // what follows from its place: the matrix and the sides of the view
        // The stage is taken away from its camera once it is drawn, and its lights with it: see BringLights.
        Write32(address_ + Read32(kWorldInCamera) + 0xCu, Read32(kWorld));
        Call(ctx_, base_, sub_8019CC28, address_);
        GxTagRenderTexture(true);  // its place in the picture is exact: not one more piece of the screen to rearrange
        const float left_over = float(uint32_t(game::rw::Raster{buffer}.width())), below = float(uint32_t(game::rw::Raster{buffer}.height()));
        Backdrop(room + kSize + kFrameSize + kRasterSize * 2u, left_over, below);
    }
    ~Camera() { Call(ctx_, base_, sub_8019CC00, address_); }
    Camera(const Camera&) = delete;

private:
    PPCContext ctx_;
    uint8_t* base_;
    uint32_t address_;

    // Covers what the game had drawn there, and its depth: dark blue, lighter below.
    void Backdrop(uint32_t room, float right, float bottom) const {
        constexpr uint32_t kFan = 5u, kCorners = 4u, kCornerSize = 0x18u;  // RwIm2DVertex: x, y, depth, colour, texture
        constexpr uint32_t kAbove = 0x060A24FFu, kBelow = 0x1E3C82FFu;
        const uint32_t engine = Read32(0x8042C9A4u);  // RwEngineInstance: the depth of the farthest, and what draws in 2D
        const std::array<std::array<float, 2>, kCorners> corners = {{{0, 0}, {0, bottom}, {right, bottom}, {right, 0}}};
        for (uint32_t i = 0; i < kCorners; ++i) {
            const uint32_t corner = room + i * kCornerSize;
            WriteFloat(corner, corners[i][0]);
            WriteFloat(corner + 4u, corners[i][1]);
            Write32(corner + 8u, Read32(engine + 0x1Cu));
            Write32(corner + 12u, corners[i][1] == 0.0f ? kAbove : kBelow);
            WriteFloat(corner + 16u, 0.0f);
            WriteFloat(corner + 20u, 0.0f);
        }
        using State = DrawingState;
        const State state(ctx_, base_, {{State::kTexture, 0}, {State::kDepthTest, 0}, {State::kDepthWrite, 1}, {State::kSeeThrough, 0},
                                        {State::kFog, 0}, {State::kSides, State::kBoth}});
        PPCContext c = ctx_;
        c.r[3] = kFan;
        c.r[4] = room;
        c.r[5] = kCorners;
        CallGuest(c, Read32(engine + 0x30u));
    }

    static void Copy(uint32_t to, uint32_t from, uint32_t size) { std::memcpy(g_base + to, g_base + from, size); }
    static void WriteFloat(uint32_t address, float value) { Write32(address, std::bit_cast<uint32_t>(value)); }
};

// The camera sees the character coming, from its side and a little from above, and its trail going away behind. As far as
// needed for what is that `high` and `wide` around there to be in the picture.
Placement CameraFor(const Vector& character, float high, float wide, float shape) {
    constexpr float kBehind = 14.0f, kSide = 0.3f, kFront = 0.92f, kAbove = 0.34f, kNearest = 60.0f;
    constexpr float kRight = kBehind * kSide, kBelow = kBehind * kAbove;  // of the middle of the picture
    constexpr float kFilled = Camera::kView * 0.85f;  // the rest is margin
    const float distance = std::max({kNearest, (high + kBelow) / kFilled, (wide + kRight) / (kFilled * shape)});
    Placement p;
    const float size = std::sqrt(kSide * kSide + kFront * kFront + kAbove * kAbove);
    const Vector towards = {kSide / size, -kAbove / size, -kFront / size};  // where it looks
    p.axes[2] = towards;
    const float flat = std::hypot(towards[0], towards[2]);
    p.axes[0] = {towards[2] / flat, 0.0f, -towards[0] / flat};
    p.axes[1] = {towards[1] * p.axes[0][2] - towards[2] * p.axes[0][1], towards[2] * p.axes[0][0] - towards[0] * p.axes[0][2],
                 towards[0] * p.axes[0][1] - towards[1] * p.axes[0][0]};
    for (int i = 0; i < 3; ++i)
        p.at[i] = character[i] - towards[i] * distance;
    p.at[2] -= kBehind;
    return p;
}

// ---- The character ----

game::Character CharacterOfStage(int id) {
    for (uint32_t slot = 0; slot < game::kMaxCharacters; ++slot)
        if (const game::Character c = game::character(slot);
            c.address != 0u && (id == kAnyone ? c.type() == game::CharacterType::Speed : int(c.id()) == id))
            return c;
    return {0u};
}

// The body, or what moves by itself (tails, wings): that hangs from a bone of the body.
struct Part {
    Skeleton skeleton;
    uint32_t model;  // RpClump
    const Clip* clip;
    uint32_t holder;  // the bone
    Placement held;   // where it is from that bone
};
std::vector<Part> PartsOf(game::Character who, uint16_t animation) {
    // By character, model, the list they are in and their place there: another stage puts other lists there.
    static std::map<std::tuple<uint8_t, uint32_t, uint32_t, uint16_t>, Clip> s_clips;
    std::vector<Part> parts;
    for (uint32_t i = 0; i < kModels; ++i) {
        const anim::ClipPlayer player{i == 0u ? who.animation_player() : who.second_animation_player()};
        const Skeleton skeleton = SkeletonOf(who, i);
        if (!skeleton.valid())
            break;
        const uint16_t number = i == 0u ? animation : uint16_t(player.playing());
        const auto [clip, fresh] = s_clips.try_emplace({who.id(), i, player.definitions(), number});
        if (fresh) {
            clip->second = Load(player, number, skeleton.count());
            Measure(clip->second, skeleton);
        }
        if (clip->second.bones.empty())
            break;
        Part part{skeleton, player.model(), &clip->second, 0u, {}};
        if (i != 0u) {
            const Skeleton body = parts[0].skeleton;
            const Placement place = Read(game::rw::Frame{skeleton.hangs_from()}.world());
            float nearest = FLT_MAX;
            for (uint32_t bone = 0; bone < body.count(); ++bone) {
                const Placement at = Read(body.matrix(bone));
                const float distance = std::hypot(at.at[0] - place.at[0], at.at[1] - place.at[1], at.at[2] - place.at[2]);
                if (distance < nearest) {
                    nearest = distance;
                    part.holder = bone;
                    part.held = Within(place, Inverse(at));
                }
            }
        }
        parts.push_back(part);
    }
    return parts;
}

using Bones = std::array<std::vector<Placement>, kModels>;  // where each one is in the world

// The bones of every part, `frame` frames after some moment, with the character at `root`.
Bones PoseOf(const std::vector<Part>& parts, int64_t frame, const Placement& root) {
    constexpr float kFrames = 60.0f;  // a second
    Bones bones;
    for (uint32_t i = 0; i < parts.size(); ++i) {
        const Clip& clip = *parts[i].clip;
        const float time = clip.first + std::fmod(float(frame) / kFrames * clip.speed, clip.length);
        bones[i] = PoseOf(clip, time, parts[i].skeleton, i == 0u ? root : Within(parts[i].held, bones[0][parts[i].holder]));
    }
    return bones;
}

// Moves the bones of a part in the game's memory, and the pieces of the model that hang from them.
void Place(const Part& part, const std::vector<Placement>& bones) {
    for (uint32_t i = 0; i < bones.size(); ++i) {
        Write(part.skeleton.matrix(i), bones[i]);
        if (const uint32_t frame = part.skeleton.frame(i); frame != 0u)
            Write(game::rw::Frame{frame}.world(), bones[i]);
    }
}
void KeepPlace(Borrowed& borrowed, const Part& part) {
    borrowed.Keep(Read32(part.skeleton.address + 8u), part.skeleton.size());
    for (uint32_t i = 0; i < part.skeleton.count(); ++i)
        if (const uint32_t frame = part.skeleton.frame(i); frame != 0u)
            borrowed.Keep(game::rw::Frame{frame}.world().address, Skeleton::kMatrixSize);
}

// Where the character of the view is `frame` frames after some moment, from where it is now: forwards and upwards.
struct Travel {
    static constexpr float kGravity = 0.08f;
    const Act& act;

    // What goes up on its own (a jump) comes down and starts again.
    float height(int64_t frame) const {
        const float in_the_air = std::ceil(2.0f * act.up / kGravity), time = std::fmod(float(frame), in_the_air);
        return act.up * time - kGravity * 0.5f * time * time;
    }
    float highest() const { return act.falls ? act.up * act.up / (2.0f * kGravity) : 0.0f; }
    Placement At(Placement place, int64_t now, uint32_t age) const {
        place.at[2] -= act.forward * float(age);
        place.at[1] += act.falls ? height(now - age) : -act.up * float(age);
        return place;
    }
};

// The model is drawn once more in the frame: while this exists, with vertices for the view only.
class OwnVertices {
public:
    OwnVertices(uint32_t model, std::vector<MovedVertices>& own) : own_(own) {
        for (const uint32_t piece : PiecesOf(model))
            geometries_.push_back(Read32(piece + 0x18u));
        games_.resize(geometries_.size());
        own_.resize(geometries_.size());
        for (uint32_t i = 0; i < geometries_.size(); ++i) {
            games_[i].Take(geometries_[i]);
            own_[i].Give(geometries_[i], games_[i].size());
        }
    }
    ~OwnVertices() {
        for (uint32_t i = 0; i < geometries_.size(); ++i) {
            own_[i].Take(geometries_[i]);
            games_[i].Give(geometries_[i], games_[i].size());
        }
    }
    OwnVertices(const OwnVertices&) = delete;

private:
    std::vector<uint32_t> geometries_;
    std::vector<MovedVertices> games_, &own_;
};
std::vector<MovedVertices> g_vertices[kModels];
std::pair<int, uint16_t> g_vertices_of{kNobody, 0};  // the character, and its animation

void FreeAll(const PPCContext& ctx, uint8_t* base) {
    FreeVertices(ctx, base, kViewer);
    for (std::vector<MovedVertices>& of_model : g_vertices) {
        for (MovedVertices& piece : of_model)
            piece.Free(ctx, base);
        of_model.clear();
    }
    g_vertices_of = {kNobody, 0};
}

bool Show(PPCContext& ctx, uint8_t* base, const Request& request) {
    const game::Character who = CharacterOfStage(request.character);
    if (who.address == 0u || !IsGuestRam(game::camera_task().address))
        return false;
    Act act = request.move < 0 ? Running(request.type) : ActOf(request.move);
#ifdef SH_DEBUG_TOOLS
    if (request.character != kAnyone)
        act = ActOf(who.id(), request.move);
#endif
    act.look = WithinLimits(act.look);
    const std::vector<Part> parts = PartsOf(who, act.animation);
    if (parts.empty())
        return false;
    const std::pair<int, uint16_t> shown{int(who.id()), act.animation};
    if (g_vertices_of != shown)
        FreeAll(ctx, base);
    g_vertices_of = shown;

    Borrowed borrowed;
    for (const Part& part : parts) {
        Call(ctx, base, sub_8019E8EC, part.skeleton.hangs_from());  // or the game would work it out again when it draws
        KeepPlace(borrowed, part);
    }
    Placement here;
    here.axes = {{{-1, 0, 0}, {0, 1, 0}, {0, 0, -1}}};  // the models look backwards
    here.at = Read(parts[0].skeleton.matrix(0)).at;
    const Travel travel{act};
    constexpr int64_t kLater = 1 << 20;  // so that no moment is negative
    const int64_t now = int64_t(g_frames_drawn % kLater) + kLater;

    // The trail: the poses it has just had, in the places it comes from. From the oldest to the newest.
    std::vector<Pose> poses;
    std::vector<std::pair<const Pose*, Copy>> copies;
    const uint32_t kept = act.leaves ? FramesKept(act.look, act.stays) : 0u;
    poses.reserve(kept);
    for (uint32_t age = kept; age != 0u; --age) {
        Pose pose{g_frames_drawn - age, act.stays, act.look, {}};
        const auto copy = CopyOf(pose, age);
        if (!copy)
            continue;
        const Bones bones = PoseOf(parts, now - age, travel.At(here, now, age));
        for (uint32_t i = 0; i < parts.size(); ++i) {
            Place(parts[i], bones[i]);
            const uint8_t* matrices = parts[i].skeleton.matrices();
            pose.bones[i].assign(matrices, matrices + parts[i].skeleton.size());
        }
        poses.push_back(std::move(pose));
        copies.push_back({&poses.back(), *copy});
    }
    const Bones bones = PoseOf(parts, now, travel.At(here, now, 0));
    for (uint32_t i = 0; i < parts.size(); ++i)
        Place(parts[i], bones[i]);

    PPCContext c = ctx;
    c.r[1] -= Camera::kRoom + 0x40u;
    const uint32_t room = (uint32_t(c.r[1]) + 0x3Fu) & ~0x1Fu;
    constexpr float kFlesh = 3.0f;  // what there is around the bones
    const Clip& body = *parts[0].clip;
    const float high = body.high + travel.highest();
    Vector middle = here.at;
    middle[1] += (body.low + high) * 0.5f;
    const Camera camera(c, base, room, CameraFor(middle, (high - body.low) * 0.5f + kFlesh, body.wide + kFlesh, request.shape),
                        request.window, request.shape);
    BringLights(borrowed);
    constexpr uint32_t kPlayers = 0x8042C204u;  // with two, a character far from the camera of a view is not drawn in it
    borrowed.Keep(kPlayers, 4u);
    Write32(kPlayers, 1u);
    Call(c, base, sub_80052BE0, kLights, game::Value<uint8_t>{who.address + 0x760u});
    {
        using State = DrawingState;
        const State state(c, base, {{State::kDepthTest, 1}, {State::kDepthWrite, 1}, {State::kSource, State::kAlpha},
                                    {State::kBehind, State::kOneMinusAlpha}, {State::kFog, 0}, {State::kSides, State::kFront}});
        GxTagPlayer(true);
        for (uint32_t i = 0; i < parts.size(); ++i) {
            const OwnVertices own(parts[i].model, g_vertices[i]);
            Call(c, base, sub_8014FF2C, parts[i].model);
        }
        GxTagPlayer(false);
    }
    if (!copies.empty())
        Draw(c, base, who, copies, kViewer);
    MarkVertices(c, base);
    return true;
}
}  // namespace

void AfterImageViewerFrame(PPCContext& ctx, uint8_t* base) {
    Request request;
    {
        std::lock_guard lock(g_lock);
        request = g_request;
        g_request.character = kNobody;  // the menu asks again in each of its frames
        g_shown = std::max(g_shown - 1, 0);
    }
    static int s_patience = 0;  // how many frames more without a request
    static Request s_last;
    if (request.character != kNobody) {
        s_last = request;
        s_patience = 5;
    } else if (s_patience == 0 || --s_patience == 0) {
        if (g_vertices_of.first != kNobody)
            FreeAll(ctx, base);
        return;
    }
    if (Show(ctx, base, s_last)) {
        std::lock_guard lock(g_lock);
        g_shown = 4;
    }
}

int AfterImageView(int character, int move, int type, float left, float top, float right, float bottom, float shape) {
    std::lock_guard lock(g_lock);
    g_request.character = character;
    g_request.move = move;
    g_request.type = type;
    g_request.window = {left, top, right, bottom};
    g_request.shape = shape;
    return g_shown != 0;
}
}  // namespace sh
