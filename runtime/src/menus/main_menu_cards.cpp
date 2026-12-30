// Our native cards in the main menu's movie (MAIN.ANM): EXIT (main_menu_exit.cpp) and
// Achievements in EXTRA (extra_achievements.cpp). After each Expand2 one pass adds every
// card that is on (AddCard) and extends the menu's label table once. How-to: docs/re/menus/botones.md.
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

#include "native_menu.h"
#include "ppc_recomp_shared.h"
#include "runtime.h"

namespace {
using namespace sh::menu;
namespace game = sh::game;

constexpr uint32_t kOrigLabels = 61;
// g_guest_scratch layout
constexpr uint32_t kScKeys = 0x000;    // up to 96 x {char*, f32}
constexpr uint32_t kScLabels = 0x300;  // 5 per card x 16 B
constexpr uint32_t kScName = 0x3A0;    // 16 B
static_assert(kScLabels + sh::kNumMainCards * 5u * 16u <= kScName, "label strings overlap");

// MAIN.ANM's movie and its labels, in the data of the menus' module.
constexpr uint32_t kMainMovie = 0xDF4u, kMainLabels = 0xC0Cu;
constexpr uint32_t kLabelOpt = 17u;  // the one called "opt"
uint32_t OrigLabelKeys() { return game::menu_data() + kMainLabels; }
game::MenuMovie MainMovie() {  // address 0: not loaded
    const uint32_t data = game::menu_data();
    const game::MenuMovie movie{data + kMainMovie};
    return {data != 0 && movie.kind() == game::kMenuMovieKind ? movie.address : 0u};
}
bool Extended(game::MenuMovie movie) {  // it has our labels
    return movie.labels() == sh::g_guest_scratch + kScKeys && movie.label_count() > kOrigLabels;
}

uint32_t g_first[sh::kNumMainCards] = {};  // each card's first label in the extended table (0: none)
uint32_t g_count = 0;                      // label count of the extended table

bool GetArt(sh::MainCard card, sh::MainCardArt& art) {
    switch (card) {
    case sh::kMainCardExit: return sh::MainExitCard(art);
    case sh::kMainCardAch: return sh::AchievementsCard(art);
    default: return false;
    }
}
const char* const kName[sh::kNumMainCards] = {"SALIR", "Logros"};
}  // namespace

namespace sh {
void PrepareMainMenuCards() {
    for (int c = 0; c < kNumMainCards; ++c) {
        MainCardArt art;
        GetArt(MainCard(c), art);
    }
}

uint32_t MainMenuAfterExpand(PPCContext& ctx, uint8_t* base, uint32_t dst, uint32_t size) {
    if (g_guest_scratch == 0 || size < 0x100u || size > 0x200000u)
        return size;
    const uint8_t* p = GuestPtr(dst, size);
    if (p == nullptr || !game::IsMenuMovieFile(p))
        return size;
    static constexpr char kTag[] = "optented";  // only MAIN.ANM has it
    if (std::search(p, p + size, kTag, kTag + sizeof kTag) == p + size)
        return size;
    const game::MenuMovie movie = MainMovie();
    if (movie.address == 0)
        return size;
    if (Extended(movie))  // menu reloaded with advertiseD still resident
        RestoreLabels(movie.address, OrigLabelKeys(), kOrigLabels);
    std::fill(std::begin(g_first), std::end(g_first), 0u);
    g_count = 0;
    const uint32_t cap = movie.file_room();
    const uint32_t opt = game::label_name(OrigLabelKeys(), kLabelOpt);
    if (movie.label_count() != kOrigLabels || movie.labels() != OrigLabelKeys() || cap < size || !IsRam(opt) ||
        std::strcmp(reinterpret_cast<const char*>(GuestPtr(opt, 4)), "opt") != 0)
        return size;

    const auto t0 = std::chrono::steady_clock::now();
    MainCardArt art[kNumMainCards];
    bool any = false;
    for (int c = 0; c < kNumMainCards; ++c)
        any |= GetArt(MainCard(c), art[c]);
    if (!any)
        return size;
    GuestFrame frame(ctx);
    const uint32_t name = g_guest_scratch + kScName;
    const uint32_t dict = CurrentTexDict(ctx, base);
    const uint32_t model = IsRam(dict) ? FindTexture(ctx, base, dict, "main_007", name) : 0u;
    if (!IsRam(model)) {
        Log("menu principal: sin diccionario del menú al cargar MAIN.ANM");
        return size;
    }
    size_t n = size;
    std::vector<const char*> labels;
    for (int c = 0; c < kNumMainCards; ++c) {
        const MainCardArt& a = art[c];
        if (a.spec == nullptr)
            continue;
        const char* tex[2] = {a.spec->plain_tex, a.spec->lit_tex};
        bool ok = true;
        for (int k = 0; k < 2 && ok; ++k)
            ok = IsRam(FindTexture(ctx, base, dict, tex[k], name)) ||
                 AddTexture(ctx, base, dict, model, tex[k], a.rgba[k], a.w[k], a.h[k], name);
        if (!ok) {
            Log("menu principal: sin texturas de la tarjeta %s", kName[c]);
            continue;
        }
        std::string err;
        const size_t m = AddCard(GuestPtr(dst, cap), n, cap, *a.spec, &err);
        if (m == 0) {
            Log("menu principal: MAIN.ANM sin tarjeta %s (%s)", kName[c], err.c_str());
            continue;
        }
        n = m;
        g_first[c] = kOrigLabels + uint32_t(labels.size());
        labels.insert(labels.end(), a.spec->new_labels.begin(), a.spec->new_labels.end());
    }
    if (labels.empty())
        return size;
    ExtendLabels(movie.address, g_guest_scratch + kScKeys, g_guest_scratch + kScLabels, labels.data(),
                 uint32_t(labels.size()));
    g_count = kOrigLabels + uint32_t(labels.size());
    Log("menu principal: tarjetas nativas en MAIN.ANM (%u → %zu B, %.1f ms)", size, n,
        std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - t0).count());
    return uint32_t(n);
}

uint32_t MainMenuCardLabels(uint32_t obj, MainCard card) {
    if (g_guest_scratch == 0 || card < 0 || card >= kNumMainCards || g_first[card] == 0)
        return 0;
    const game::MenuMovie movie{game::MenuScreen{obj}.movie()};
    if (!IsRam(movie.address) || !Extended(movie) || movie.label_count() != g_count)
        return 0;
    return g_first[card];
}
}  // namespace sh
