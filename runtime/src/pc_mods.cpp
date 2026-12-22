// Mods made for the PC release (Reloaded-II: ModConfig.json, dvdroot\\...): which of their files this game reads, and
// whether their voices are Japanese.
// Notas: docs/notas_codigo.md#pc_mods
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <functional>
#include <iterator>
#include <string>
#include <vector>

#include "bytes.h"
#include "runtime.h"

namespace sh {
namespace {
std::string LowerName(const std::filesystem::path& p) {
    const std::u8string u = p.u8string();
    std::string s(u.begin(), u.end());
    for (char& c : s)
        if (c >= 'A' && c <= 'Z')
            c = char(c + 32);
    return s;
}

std::vector<uint8_t> ReadWhole(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return {std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()};
}

// Clip lengths in seconds, longest first, of the disc's bank (.mlt with one bank: "gcaxMPBW" samples at 0x50, then
// "gcaxMPBP" tables, one 0x50-byte record per clip up to the offset in their second word). It plays at 22050 Hz.
std::vector<float> DiscClips(const std::filesystem::path& file) {
    const std::vector<uint8_t> b = ReadWhole(file);
    std::vector<float> clips;
    if (b.size() < 0x60 || std::memcmp(&b[0x50], "gcaxMPBW", 8) != 0)
        return clips;
    const size_t tables = 0x60 + size_t(Be32(&b[0x5C])) + 0x10;
    if (tables + 0x20 > b.size())
        return clips;
    const size_t first = Be32(&b[tables]) & 0xFFFFFFu, last = Be32(&b[tables + 4]) & 0xFFFFFFu;
    for (size_t o = first; o + 0x50 <= last && tables + o + 4 <= b.size(); o += 0x50)
        clips.push_back(float(Be32(&b[tables + o])) / 22050.f);
    std::sort(clips.begin(), clips.end(), std::greater<>());
    return clips;
}

// The same of a PC bank (.pac): count, table offset, data size; 16 bytes per clip {id, data offset}, then a WAVEFORMAT.
std::vector<float> PcClips(const std::filesystem::path& file) {
    const std::vector<uint8_t> b = ReadWhole(file);
    std::vector<float> clips;
    if (b.size() < 0x20)
        return clips;
    const size_t count = Le32(&b[0]), table = Le32(&b[4]);
    const uint32_t size = Le32(&b[8]);
    if (count == 0 || count > 4096 || table > b.size() || (count + 1) * 16 > b.size() - table)
        return clips;
    const uint32_t per_second = Le32(&b[table + count * 16 + 8]);
    if (per_second == 0)
        return clips;
    for (size_t i = 0; i < count; ++i) {
        const uint32_t at = Le32(&b[table + i * 16 + 4]);
        const uint32_t end = i + 1 < count ? Le32(&b[table + (i + 1) * 16 + 4]) : size;
        if (end < at)
            return {};
        clips.push_back(float(end - at) / float(per_second));
    }
    std::sort(clips.begin(), clips.end(), std::greater<>());
    return clips;
}

float Distance(const std::vector<float>& a, const std::vector<float>& b) {
    float d = 0.f;
    for (size_t i = 0; i < std::min(a.size(), b.size()); ++i)
        d += std::fabs(a[i] - b[i]);
    return d;
}
}  // namespace

bool IsPcMod(const std::filesystem::path& mod) {
    std::error_code ec;
    if (std::filesystem::exists(mod / "ModConfig.json", ec))
        return true;
    for (auto it = std::filesystem::recursive_directory_iterator(
             mod, std::filesystem::directory_options::skip_permission_denied, ec);
         !ec && it != std::filesystem::recursive_directory_iterator(); it.increment(ec)) {
        const std::string name = LowerName(it->path().filename());
        if ((it->is_directory(ec) && name == "dvdroot") || name == "modconfig.json")
            return true;
        if (it.depth() >= 3)
            it.disable_recursion_pending();
    }
    return false;
}

// CRI's own formats are the same on every console; the rest of a PC mod (models, textures, collisions, texts) is laid
// out for the PC and would crash this game.
bool PcModFileWorks(const std::filesystem::path& file) {
    const std::string ext = LowerName(file.extension());
    return ext == ".adx" || ext == ".afs" || ext == ".sfd";
}

bool IsJapaneseBank(const std::filesystem::path& pac, const std::filesystem::path& game_dir) {
    if (LowerName(pac.filename()) != "bank3e.pac")
        return false;
    const std::vector<float> clips = PcClips(pac);
    const std::vector<float> jp = DiscClips(game_dir / "files" / "SE_VOICE_J.mlt");
    const std::vector<float> en = DiscClips(game_dir / "files" / "SE_VOICE_E.mlt");
    return clips.size() >= 100 && jp.size() >= 100 && en.size() >= 100 && Distance(clips, jp) < Distance(clips, en) * 0.8f;
}
}  // namespace sh
