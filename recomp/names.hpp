// HeroesRecomp - the names known for the game's functions and data, for the comments of the generated C++.
//
// The disc only has machine code, without names. Nothing but comments depends on these:
//   docs/re/funcs.txt, docs/re/rels/<module>.txt   names and source files known from the game's decompilation project
//   config/names.txt                               names given by this project
#pragma once

#include <cstdint>
#include <filesystem>
#include <map>
#include <string>

namespace hr {

class Names {
public:
    // The lists are optional: a missing file only means fewer comments. `base` is added to their addresses.
    void LoadKnown(const std::filesystem::path& list, uint32_t base);
    void LoadOwn(const std::filesystem::path& list);

    std::string Function(uint32_t address) const;      // "TObjTeam::Exec", or empty
    std::string Description(uint32_t address) const;   // what config/names.txt says it does, or empty
    std::string SourceFile(uint32_t address) const;    // "player/path.cpp", or empty
    std::string Data(uint32_t address) const;          // "Action + 0xC", or empty

private:
    struct Range {
        uint32_t end = 0;
        std::string text;
    };
    std::map<uint32_t, std::string> functions_, descriptions_;
    std::map<uint32_t, Range> files_, data_;
};

}  // namespace hr
