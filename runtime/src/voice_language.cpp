// Sonido > Voice language: the characters' short voices (jumps, hits, attacks) in English or Japanese.
// Notas: docs/notas_codigo.md#voice_language
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iterator>
#include <vector>

#include "bytes.h"
#include "runtime.h"

namespace sh {
namespace {
constexpr uint32_t kSoundLibrary = 0x80432D60u - 0x5DF4u;  // pointer to the library's state
constexpr uint32_t kSlots = 0x52F8u;    // per bank: {ARAM address, room}
constexpr uint32_t kTables = 0x5378u;   // per bank: {tables, size}
constexpr uint32_t kVoiceBank = 3u;
constexpr uint32_t kFirstSample = 0x20u;  // in the tables: its length and its coefficients

struct Bank {
    const uint8_t* samples = nullptr;
    uint32_t samples_size = 0;
    const uint8_t* tables = nullptr;
    uint32_t tables_size = 0;
};

// .mlt with a single bank: "gcaxMPB " at 0x40, then its samples and its tables, each {name, size, data}.
bool ParseBank(const std::vector<uint8_t>& file, Bank* bank) {
    constexpr size_t kHeader = 0x10, kSamples = 0x50;
    if (file.size() < kSamples + kHeader || std::memcmp(&file[kSamples], "gcaxMPBW", 8) != 0)
        return false;
    bank->samples_size = Be32(&file[kSamples + 12]);
    const size_t tables = kSamples + kHeader + size_t(bank->samples_size);
    if (tables + kHeader > file.size() || std::memcmp(&file[tables], "gcaxMPBP", 8) != 0)
        return false;
    bank->tables_size = Be32(&file[tables + 12]);
    if (tables + kHeader + bank->tables_size > file.size() || bank->tables_size < kFirstSample + 0x50u)
        return false;
    bank->samples = &file[kSamples + kHeader];
    bank->tables = &file[tables + kHeader];
    return true;
}

bool PutVoices(bool japanese, uint32_t aram, uint32_t room, uint32_t tables, uint32_t tables_size) {
    const char* const name = japanese ? "SE_VOICE_J.mlt" : "SE_VOICE_E.mlt";
    std::ifstream in(DvdHostPath(name), std::ios::binary);
    const std::vector<uint8_t> file{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
    Bank bank;
    if (!ParseBank(file, &bank)) {
        Log("voces: %s no esta o no es un banco de sonido", name);
        return false;
    }
    uint8_t* const to = AramPtr(aram, bank.samples_size);
    if (!to || bank.samples_size > room || bank.tables_size > tables_size || !IsGuestRam(tables, tables_size)) {
        Log("voces: %s no cabe (%u de %u, tablas %u de %u)", name, bank.samples_size, room, bank.tables_size, tables_size);
        return false;
    }
    std::memcpy(to, bank.samples, bank.samples_size);
    std::memcpy(g_base + tables, bank.tables, bank.tables_size);
    Log("voces: %s (%u KB)", name, bank.samples_size >> 10);
    return true;
}
}  // namespace

void SyncVoiceLanguage() {
    static bool s_japanese = false;    // the bank now in place; the game loads the English one at boot
    static uint8_t s_mark[0x50] = {};  // first sample of the bank put here
    static int s_failed = -1;          // language that could not be loaded: not tried again
    const bool want = g_settings.voice_language == 1;
    if ((!want && !s_japanese) || s_failed == int(want))
        return;
    s_failed = -1;
    const uint32_t lib = Read32(kSoundLibrary);
    if (!IsGuestRam(lib, 0x10000u))
        return;
    const uint32_t aram = Read32(lib + kSlots + kVoiceBank * 8u), room = Read32(lib + kSlots + kVoiceBank * 8u + 4u);
    const uint32_t tables = Read32(lib + kTables + kVoiceBank * 8u), size = Read32(lib + kTables + kVoiceBank * 8u + 4u);
    if (!IsGuestRam(tables, kFirstSample + sizeof s_mark))
        return;  // not loaded yet
    const uint8_t* const sample = g_base + tables + kFirstSample;
    if (s_japanese && std::memcmp(sample, s_mark, sizeof s_mark) != 0)
        s_japanese = false;  // the game loaded its own again
    if (want == s_japanese || AxPlaying(aram, room))
        return;  // a voice still sounding reads the old samples: next frame
    if (!PutVoices(want, aram, room, tables, size)) {
        s_failed = int(want);
        return;
    }
    s_japanese = want;
    std::memcpy(s_mark, sample, sizeof s_mark);
}

}  // namespace sh
