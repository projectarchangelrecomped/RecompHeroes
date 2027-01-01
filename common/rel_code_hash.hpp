// Hash of the part of a REL module that HeroesRecomp turns into C++, shared by the recompiler (which
// writes it into ppc/) and the installers (which check the player's disc against it).
#pragma once

#include <cstddef>
#include <cstdint>
#include <vector>

namespace heroes {

// FNV-1a (64-bit) of the whole file with the bytes of its data sections read as zero. The headers, the
// section table, the executable sections and the relocations all count. The game loads the data sections
// from the disc at run time (the subtitles are there), so a translation that only edits them in place
// gives the same hash. Returns 0 for a file that is not a well-formed REL.
inline uint64_t RelCodeHash(const std::vector<uint8_t>& rel) {
    const auto be32 = [&](size_t o) {
        return (uint32_t)rel[o] << 24 | (uint32_t)rel[o + 1] << 16 | (uint32_t)rel[o + 2] << 8 | rel[o + 3];
    };
    if (rel.size() < 0x40)
        return 0;
    const uint64_t sections = be32(0x0C), table = be32(0x10);
    if (sections == 0 || sections > 32 || table < 0x40 || table + sections * 8 > rel.size())
        return 0;
    std::vector<bool> data(rel.size());
    const uint64_t table_end = table + sections * 8;
    for (uint64_t i = 0; i < sections; i++) {
        const uint32_t offset = be32(table + i * 8), size = be32(table + i * 8 + 4);
        if (offset == 0 || size == 0)
            continue;  // unused or .bss
        const uint64_t begin = offset & ~1u, end = begin + size;
        if (begin < table_end || end > rel.size())
            return 0;
        if (offset & 1)
            continue;  // executable
        for (uint64_t b = begin; b < end; b++)
            data[b] = true;
    }
    // A data section must not hide code, the import table or the relocations.
    const auto overlaps_data = [&](uint64_t begin, uint64_t size) {
        if (begin + size > rel.size())
            return true;
        for (uint64_t b = begin; b < begin + size; b++)
            if (data[b])
                return true;
        return false;
    };
    for (uint64_t i = 0; i < sections; i++) {
        const uint32_t offset = be32(table + i * 8);
        if ((offset & 1) && overlaps_data(offset & ~1u, be32(table + i * 8 + 4)))
            return 0;
    }
    const uint64_t imports = be32(0x28), imports_size = be32(0x2C);
    if (overlaps_data(imports, imports_size))
        return 0;
    for (uint64_t e = imports; e + 8 <= imports + imports_size; e += 8)
        for (uint64_t r = be32(e + 4);; r += 8) {
            if (overlaps_data(r, 8))
                return 0;
            if (rel[r + 2] == 203)  // R_DOLPHIN_END
                break;
        }
    uint64_t hash = 0xCBF29CE484222325ull;
    for (size_t b = 0; b < rel.size(); b++)
        hash = (hash ^ (data[b] ? 0 : rel[b])) * 0x100000001B3ull;
    return hash ? hash : 1;
}

}  // namespace heroes
