// Cheese in the Challenge menu (Otros > Arreglos, challenge_cheese). The menus' old file (advertise/adv_player.one)
// has his model, but the menus load newer ones, one for each character, and none brings him. A menu character has room
// for a second model with its own animation (Charmy's wings, Tails's tails), empty in Cream: he goes there, from the
// file of the stages, and the game animates him, draws him and frees him as it does with those.
// The animations he had for this menu were taken out of the GameCube disc. What they did is done here: he
// flies over Cream's shoulder, and comes round in front of her when the team is chosen.
#include <algorithm>
#include <cmath>
#include <numbers>

#include "native_menu.h"
#include "ppc_recomp_shared.h"
#include "runtime.h"

PPC_EXTERN_FUNC(sub_90009318_orig);

namespace sh {
namespace {
constexpr uint32_t kCream = 8, kNumCharacters = 12;  // of the characters of the menus
constexpr uint32_t kCheeseArchive = 0x8025A30Cu;     // "playmodel/cheese.one", in the game's program

// What the menus have loaded of a character.
struct LoadedCharacter {
    uint32_t id;

    uint32_t variables() const { return g_rel_sec[game::kMenuModule][game::kZeroed]; }
    game::Value<uint32_t> textures() const { return {variables() + 0x200u + 4u * id}; }
    game::Value<uint32_t> second_model() const { return {variables() + 0x25Cu + 0x30u * id}; }
    game::Value<uint32_t> second_animation() const { return {variables() + 0x480u + 0x14u * id}; }
    // The same animation, in the list that says how each one is played: four for each character, then the second models.
    game::Value<uint32_t> second_animation_played() const {
        return {game::menu_data() + 0x11ACu + 0x24u * (4u * kNumCharacters + id)};
    }
};

// A character on the screen (ADV_PLAYER).
struct ShownCharacter {
    static constexpr uint32_t kChosen = kNumCharacters;  // animation() from here: the ones of the chosen team
    uint32_t address;

    game::Value<uint32_t> animation() const { return {address + 0x44u}; }
    game::Value<uint32_t> skeleton() const { return {address + 0x5Cu}; }
    game::Value<uint32_t> second_model() const { return {address + 0xECu}; }
    game::Vec3 place() const { return {address + 0x100u}; }
    game::Value<uint32_t> id() const { return {address + 0x190u}; }
    game::Value<uint32_t> frames() const { return {address + 0x194u}; }  // on the screen
    float animation_seconds() const {
        const uint32_t player = Read32(skeleton() + 0x20u);
        return game::Value<float>{player + 4u};
    }
};

void LoadCheese(PPCContext& ctx, uint8_t* base) {
    constexpr uint32_t kArchiveObject = 0x58u, kWorkSpace = 0xC800u;  // as the stages ask for
    const LoadedCharacter cream{kCream};
    if (cream.textures() == 0u || cream.second_model() != 0u)
        return;
    const uint32_t textures_before = menu::CurrentTexDict(ctx, base);
    menu::GuestFrame frame(ctx);
    const uint32_t name = ctx.r[1] + 8u;
    ctx.r[3] = kArchiveObject;
    sub_80057644(ctx, base);  // new
    const uint32_t archive = ctx.r[3];
    ctx.r[3] = kWorkSpace;
    sub_80012994(ctx, base);  // GameAlloc
    const uint32_t work = ctx.r[3];
    ctx.r[3] = archive, ctx.r[4] = kCheeseArchive, ctx.r[5] = 0;
    sub_800BCC84(ctx, base);  // ONEFILE::ONEFILE: reads it
    enum { kTextures, kModel, kAnimation, kNumFiles };
    static constexpr const char* kFiles[kNumFiles] = {"CHEESE.TXD", "CHAO_LOCATOR.DFF", "CH_IDLE.ANM"};
    int32_t place[kNumFiles];  // in the archive
    for (int i = 0; i < kNumFiles; ++i) {
        menu::PutString(name, kFiles[i]);
        ctx.r[3] = archive, ctx.r[4] = name;
        sub_800BC6CC(ctx, base);  // ONEFILE::CheckFileID
        place[i] = int32_t(ctx.r[3]);
    }
    const auto load = [&](void (*read)(PPCContext&, uint8_t*), int file) {
        ctx.r[3] = archive, ctx.r[4] = uint32_t(place[file]), ctx.r[5] = work;
        read(ctx, base);
        return uint32_t(ctx.r[3]);
    };
    if (std::ranges::none_of(place, [](int32_t p) { return p < 0; })) {  // a mod's file may not have them all
        // His textures join Cream's, which are freed with the menu.
        const game::rw::TextureDictionary textures{load(sub_800BC580, kTextures)};
        while (game::rw::next_node(textures.list()) != textures.list()) {
            ctx.r[3] = cream.textures();
            ctx.r[4] = game::rw::texture_of_node(game::rw::next_node(textures.list())).address;
            sub_801A4B3C(ctx, base);  // RwTexDictionaryAddTexture
        }
        ctx.r[3] = textures.address;
        sub_801A46D0(ctx, base);  // RwTexDictionaryDestroy
        ctx.r[3] = cream.textures();
        sub_801A4C84(ctx, base);  // RwTexDictionarySetCurrent: where the model looks for them
        const uint32_t model = load(sub_800BC46C, kModel);
        ctx.r[3] = textures_before;
        sub_801A4C84(ctx, base);

        // And the same steps as the menu's own.
        const uint32_t animation = load(sub_800BBF20, kAnimation);
        ctx.r[3] = animation;
        sub_8022CF5C(ctx, base);  // a smaller copy
        cream.second_animation() = cream.second_animation_played() = uint32_t(ctx.r[3]);
        ctx.r[3] = animation;
        sub_8020C2D8(ctx, base);  // RtAnimAnimationDestroy
        ctx.r[3] = model;
        sub_900055FC(ctx, base);
        cream.second_model() = model;
    }

    ctx.r[3] = work;
    sub_800126C8(ctx, base);  // GameFree
    ctx.r[3] = archive, ctx.r[4] = 1;
    sub_800BCBD4(ctx, base);  // delete
}
}  // namespace

// After each step of a character of the menus: where Cheese is, if it is Cream and he is with her.
void MoveChallengeCheese(PPCContext& ctx, uint8_t* base, uint32_t character) {
    const ShownCharacter cream{character};
    if (cream.id() != kCream || cream.second_model() == 0u)
        return;
    // The team stands around the middle of the screen: x to the left, y up, z away.
    constexpr float kShoulder[3] = {-10.25f, 15.1f, 1.6f}, kInFront[3] = {-5.3f, 11.5f, -8.0f};
    constexpr float kFlightSeconds = 0.75f, kFlightRise = 5.4f;
    constexpr float kHover = 0.45f, kHoverFrames = 119.0f;  // the time Cream's own animation takes
    constexpr float kPi = std::numbers::pi_v<float>;
    const float t = cream.animation() >= ShownCharacter::kChosen
                        ? std::clamp(cream.animation_seconds() / kFlightSeconds, 0.0f, 1.0f) : 0.0f;
    const float way = t * t * (3.0f - 2.0f * t);
    const float up = kFlightRise * std::sin(kPi * way) + kHover * std::cos(2.0f * kPi * float(cream.frames()) / kHoverFrames);

    menu::GuestFrame frame(ctx);
    const game::Vec3 place{ctx.r[1] + 8u};
    for (uint32_t i = 0; i < 3; ++i)
        place[i] = cream.place()[i] + kShoulder[i] + (kInFront[i] - kShoulder[i]) * way + (i == 1 ? up : 0.0f);
    ctx.r[3] = game::rw::object_frame(cream.second_model()), ctx.r[4] = place.address, ctx.r[5] = 0;
    sub_8019EB94(ctx, base);  // RwFrameTranslate, in place of what it had
}
}  // namespace sh

// Puts the chosen team's three characters on the Challenge screen (r3). Cheese is loaded the first time it is Team
// Rose: with everything else, as the screen opens, it would take longer to appear.
void wrap_fn_1_922C(PPCContext& ctx, uint8_t* base) {
    constexpr uint32_t kTeamRose = 2;
    const uint32_t screen = ctx.r[3], lr = ctx.lr;
    if (sh::g_settings.challenge_cheese && sh::Read32(screen + 0x228u) == kTeamRose)
        sh::LoadCheese(ctx, base);
    ctx.r[3] = screen, ctx.lr = lr;
    sub_90009318_orig(ctx, base);
}
