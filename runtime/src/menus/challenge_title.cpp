// The title of the Challenge screen in Spanish (Otros > Arreglos, spanish_challenge_title). The game draws the
// pictures of a movie in the order they come in its file. In TITLE.ANM (advertise/S/adv_challenge.one) the word
// DESAFÍO comes before the red bar, which covers it; in every other language the bar comes first.
#include <algorithm>
#include <cstdint>

#include "native_menu.h"
#include "runtime.h"

namespace sh {
void ChallengeTitleAfterExpand(uint32_t file, uint32_t size) {
    static constexpr char kWord[] = "title_003", kBar[] = "title_004";
    uint8_t* movie = g_settings.spanish_challenge_title && size >= 4u ? GuestPtr(file, size) : nullptr;
    if (movie == nullptr || !game::IsMenuMovieFile(movie) ||
        std::search(movie, movie + size, kWord, kWord + sizeof kWord) == movie + size)
        return;
    if (menu::DrawInFront(movie, size, kWord, kBar))
        Log("desafio: titulo en espanol delante de su barra");
}
}  // namespace sh
