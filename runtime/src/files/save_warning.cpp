// The player closes the game and the last save is not on the disk: the disk is full, was unplugged, or another program
// holds the file.
#include "card_file.h"
#include "platform.h"
#include "runtime.h"

#include <SDL3/SDL_messagebox.h>

#include <algorithm>
#include <cstdlib>
#include <string>

namespace sh {
namespace {

struct Words {
    const char *title, *before_path, *after_path, *again, *leave;
};
const Words kWords[5] = {
    {"Your last save is not on the disk", "The game could not write this file:",
     "Free some space, plug the drive back in or close the program that is using it, and try again.", "Try again",
     "Close without saving"},
    {"Dein letzter Spielstand ist nicht gespeichert", "Diese Datei konnte nicht geschrieben werden:",
     "Schaffe Speicherplatz, schlie\xc3\x9f" "e das Laufwerk wieder an oder beende das Programm, das sie benutzt, und versuche es "
     "erneut.", "Erneut versuchen", "Ohne Speichern beenden"},
    {"Ta derni\xc3\xa8re sauvegarde n'est pas sur le disque", "Le jeu n'a pas pu \xc3\xa9" "crire ce fichier :",
     "Lib\xc3\xa8re de l'espace, rebranche le disque ou ferme le programme qui l'utilise, puis r\xc3\xa9" "essaie.",
     "R\xc3\xa9" "essayer", "Fermer sans sauvegarder"},
    {"Tu \xc3\xbaltima partida no est\xc3\xa1 guardada", "El juego no ha podido escribir este archivo:",
     "Libera espacio, vuelve a conectar el disco o cierra el programa que lo est\xc3\xa9 usando, y reint\xc3\xa9ntalo.",
     "Reintentar", "Cerrar sin guardar"},
    {"L'ultimo salvataggio non \xc3\xa8 sul disco", "Il gioco non ha potuto scrivere questo file:",
     "Libera spazio, ricollega il disco o chiudi il programma che lo sta usando, poi riprova.", "Riprova",
     "Chiudi senza salvare"},
};

}  // namespace

bool AskToSaveAgain() {
    const std::string path = plat::Utf8(card_file::Path());
    Log("tarjeta: se cierra el juego y la ultima partida no esta en %s: se pregunta al jugador", path.c_str());
    if (std::getenv("SH_NO_ERRORBOX") != nullptr) {  // tests: no box; it is tried again twice
        static int s_times = 0;
        return ++s_times <= 2;
    }
    const Words& words = kWords[std::clamp(GameLanguageOr(g_settings.language), 0, 4)];
    const std::string text = std::string(words.before_path) + "\n" + path + "\n\n" + words.after_path;
    const SDL_MessageBoxButtonData buttons[] = {
        {SDL_MESSAGEBOX_BUTTON_ESCAPEKEY_DEFAULT, 0, words.leave},
        {SDL_MESSAGEBOX_BUTTON_RETURNKEY_DEFAULT, 1, words.again},
    };
    SDL_MessageBoxData box{};
    box.flags = SDL_MESSAGEBOX_WARNING;
    box.title = words.title;
    box.message = text.c_str();
    box.numbuttons = 2;
    box.buttons = buttons;
    int pressed = 0;
    return SDL_ShowMessageBox(&box, &pressed) && pressed == 1;
}

}  // namespace sh
