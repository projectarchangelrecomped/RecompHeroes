// The player's save on the disk: saves/MemoryCardA.raw, the whole memory card in one file.
//
// - It is always replaced in one step: a power cut leaves the old one or the new one, never none.
// - What another program (or another copy of the game) left there is kept as MemoryCardA.raw.kept1, .kept2...
// - A single thread writes it, so a disk that does not answer never stops the game.
#pragma once

#include <cstdint>
#include <filesystem>
#include <vector>

namespace sh::card_file {

constexpr uint32_t kCardSize = 0x80000u;

// Before anything else.
void SetPath(const std::filesystem::path& path);
const std::filesystem::path& Path();

enum class Found { Card, Nothing, Unreadable, WriterBusy };
Found Read(std::vector<uint8_t>* card);

// What the writer has been asked to do. It does the last request only: a newer card has all that the older ones had.
using Request = uint64_t;
// Writes the card. `version` grows with every change of it.
Request Save(std::vector<uint8_t> card, uint64_t version);
// Writes again what the file already has: the only way to know that the next save will get there. Before a format, a copy
// of it is kept.
Request Rehearse(bool before_format);

enum class Answer { Waiting, Written, Failed };
Answer Result(Request request);
Answer WaitFor(Request request, unsigned ms);
Request LastRequest();

uint64_t SavedVersion();      // the last one on the disk; 0: the one that was read
// The file has this same card, whatever its version. False also while the writer is at it.
bool FileHas(const std::vector<uint8_t>& card);
uint32_t FailuresInARow();

// Writes a whole file in one step and makes sure that it is on the disk. False: the one that was there has not changed.
bool ReplaceWholeFile(const std::filesystem::path& path, const std::vector<uint8_t>& contents);

}  // namespace sh::card_file
