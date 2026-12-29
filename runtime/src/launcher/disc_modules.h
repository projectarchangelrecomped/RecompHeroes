#pragma once

namespace sh {
// The SHA-1 of every executable module of the retail G9SE8P disc: the recompiled code was generated from exactly these.
struct ExpectedFile {
    const char* path;
    const char* sha1;
};
constexpr ExpectedFile kExpected[] = {
    {"sys/main.dol", "9214426b8a3fb1d6fe3dcff09bcc1a959e1e04a8"},
    {"files/advertiseD.rel", "0b28051533603c5f330b1af7e1959be8e73856ea"},
    {"files/autosaveD.rel", "120e89d6ca861f63ecf9c8f2d282bab5b500ab17"},
    {"files/movieD.rel", "6e2773a99ec5b05d5634d09521246e3e28bd6de9"},
    {"files/stage00D.rel", "3ef757fe69b177792cf6c3ee9fd54fb275df01ba"},
    {"files/stage01D.rel", "7c61a97a347c714cd72bdf6cab204b0749e946f2"},
    {"files/stage03D.rel", "9e1c377aa780e2bee876a14325263a6b2b541934"},
    {"files/stage05D.rel", "76a08d21162462b8c75b124aee8bb213db292bee"},
    {"files/stage07D.rel", "89b6ee655fa9bb07ca8ef9d30dc00befcc9295f2"},
    {"files/stage09D.rel", "836d0accf611530095e01d5f87c43d35bc87bc3c"},
    {"files/stage11D.rel", "79a86badbc61416b3efc14802c536eeaef6cf0aa"},
    {"files/stage13D.rel", "c86851d0e26cfb3b9c639c33babfc7768868fab4"},
    {"files/stage26D.rel", "e5585aec40ebb843bbd5c9a2d947abeda4acc048"},
    {"files/stage27D.rel", "06e4b2926228a64dd7ae81007c75fd9194c402c2"},
    {"files/stage28D.rel", "93b0dd05156fa2dee32a64930d354c9e985d7e4a"},
    {"files/stage31D.rel", "4c052149e2df1c88c29038dd20e7a53c863c1d09"},
    {"files/stage32D.rel", "27d8092da77c4fdb3b53381849966e91d9672e68"},
    {"files/stage33D.rel", "8456fb201666c6ea3bf200fcf2fe8dfd2e05ca50"},
    {"files/stage40D.rel", "efc22e14f102354f27547b3d68c1df6b5e63fce6"},
};
}  // namespace sh
