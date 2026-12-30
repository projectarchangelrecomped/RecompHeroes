// A graphics driver can take every picture and show nothing: a black window with sound, and a game that goes on.
// Each start looks at the game's first pictures until one has something in it. If all of them are empty the game opens
// again with the next renderer, and the one that shows a picture stays in SonicHeroes.ini.
#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <string>
#include <utility>

#include "card_file.h"
#include "platform.h"
#include "runtime.h"

extern "C" {
#include <aurora/aurora.h>
}
extern "C" void aurora_capture_next_frame(void (*cb)(void* user, uint32_t w, uint32_t h, const uint8_t* rgba), void* user);
extern "C" unsigned long long dol_aurora_draws();  // since the start

namespace sh {
namespace {
constexpr const char* kTried = "SH_RENDERERS_TRIED";  // their numbers, one digit each

std::string Tried() {
    const char* tried = std::getenv(kTried);
    return tried != nullptr ? tried : "";
}

// In the order they are tried when the player has not chosen one. 0: none left.
int NextRenderer(const std::string& tried) {
#ifdef _WIN32
    constexpr int kOrder[] = {BACKEND_D3D12, BACKEND_VULKAN, BACKEND_D3D11};
#else
    constexpr int kOrder[] = {BACKEND_VULKAN};
#endif
    for (const int renderer : kOrder)
        if (tried.find(char('0' + renderer)) == std::string::npos)
            return renderer;
    return 0;
}

enum class Look { None, Empty, Seen };
std::atomic<Look> g_look{Look::None};

// Empty: the same colour everywhere.
void LookAtPicture(void*, uint32_t w, uint32_t h, const uint8_t* rgba) {
    constexpr int kSame = 8;
    bool seen = false;
    for (size_t i = 4, end = size_t(w) * h * 4; i < end && !seen; ++i)
        seen = std::abs(rgba[i] - rgba[i % 4]) > kSame;
    // Tests: SH_BLACK_TEST=<renderer numbers>, the ones that show nothing.
    if (const char* black = std::getenv("SH_BLACK_TEST"))
        seen = seen && std::string(black).find(char('0' + aurora_get_backend())) == std::string::npos;
    g_look = seen ? Look::Seen : Look::Empty;
}

void OpenWithNextRenderer() {
    // The one asked for too: when it cannot start, another takes its place.
    const std::string tried = Tried() + char('0' + RendererToStart()) + char('0' + aurora_get_backend());
    if (NextRenderer(tried) == 0) {
        Log("imagen: vacia con todos los modos graficos");
        if (!plat::HasEnv("SH_NO_ERRORBOX"))
            plat::ErrorBox("HeroesRecomp", "The graphics card does not show the picture of the game.\n"
                                           "Update its driver and start the game again.");
        return;
    }
    Log("imagen: vacia desde el principio: el juego se abre otra vez con otro modo grafico");
    MemoryCardWait();
    CloseLog();  // the new one keeps it as SonicHeroes.previous.log
    if (OpenAgain(kTried, tried.c_str()))
        plat::EndNow(0);
}
}  // namespace

int RendererToStart() {
    const std::string tried = Tried();
    return tried.empty() ? g_settings.renderer : NextRenderer(tried);
}

void WatchForBlackPicture() {
    constexpr unsigned long long kDrawing = 300;  // draws in half a second: more than a loading screen that is still black
    constexpr unsigned kEmptyLooks = 10;          // 5 s
    static bool s_done = false, s_drawing = false;
    static unsigned long long s_draws = 0;
    static unsigned s_empty = 0;
    if (s_done)
        return;
    const Look look = g_look.exchange(Look::None);
    if (look == Look::Seen) {
        s_done = true;
        if (!Tried().empty()) {
            g_settings.renderer = aurora_get_backend();
            SettingsSave();
            plat::ForgetEnv(kTried);
            Log("imagen: este modo grafico si la muestra, queda guardado");
        }
        return;
    }
    if (look == Look::Empty && s_drawing && ++s_empty >= kEmptyLooks) {
        s_done = true;
        OpenWithNextRenderer();
        return;
    }
    const unsigned long long draws = dol_aurora_draws();
    s_drawing = draws - std::exchange(s_draws, draws) >= kDrawing;
    aurora_capture_next_frame(LookAtPicture, nullptr);  // also while there is little to see: a logo is enough
}
}  // namespace sh
