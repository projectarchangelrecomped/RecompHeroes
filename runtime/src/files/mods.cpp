// mods\ folder next to the executable: one subfolder per mod, as downloaded (GameBanana etc.).
//  - Texture packs made for Dolphin (tex1_WxH_hash[_tlut]_fmt.dds/.png, any folder layout such as
//    Load\Textures\G9SE8P\...) replace game textures by the same hash Dolphin uses.
//  - A folder whose name starts with '_' or '.' is disabled.
//  - Mods are applied in name order; a later mod wins over an earlier one.
// The button icons stay ours: a pack's Xbox / PlayStation button sets are skipped, and our button
// art (button_icons.cpp) takes priority over any pack texture.
#include "platform.h"
#include "ppc_recomp_shared.h"
#include "runtime.h"

#include <aurora/texture.hpp>

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <unordered_map>
#include <vector>

namespace sh {
namespace {

std::string Lower(std::string s) {
    for (char& c : s)
        c = (char)std::tolower((unsigned char)c);
    return s;
}

// Folder names of a pack that hold alternative button art for other controllers.
bool IsButtonSetFolder(const std::string& name) {
    static const char* const kWords[] = {"xbox", "ps4", "ps5", "ps2", "playstation", "dualshock", "dualsense"};
    for (const char* w : kWords)
        if (name.find(w) != std::string::npos)
            return true;
    return false;
}

// Dolphin keeps packs per game ID (G9SE8P, or the 3-letter G9S): skip other games' folders.
bool IsOtherGameFolder(const std::string& name) {
    if (name.size() != 6 && name.size() != 3)
        return false;
    for (char c : name)
        if (!std::isalnum((unsigned char)c))
            return false;
    if (!std::isupper((unsigned char)name[0]))
        return false;
    bool has_digit = false;
    for (char c : name)
        has_digit |= std::isdigit((unsigned char)c) != 0;
    if (!has_digit)
        return false;  // a plain word, not an ID
    return name != "G9SE8P" && name != "G9S";
}

bool SameName(const std::string& a, const std::string& b) { return Lower(a) == Lower(b); }  // Windows: any case

bool IsDisabledInIni(const std::string& name) {
    const std::string& list = g_settings.mods_disabled;
    size_t a = 0;
    while (a < list.size()) {
        size_t b = list.find('|', a);
        if (b == std::string::npos)
            b = list.size();
        if (b > a && SameName(list.substr(a, b - a), name))
            return true;
        a = b + 1;
    }
    return false;
}

void SetDisabledInIni(const std::string& name, bool disabled) {
    std::vector<std::string> names;
    const std::string& list = g_settings.mods_disabled;
    size_t a = 0;
    while (a < list.size()) {
        size_t b = list.find('|', a);
        if (b == std::string::npos)
            b = list.size();
        if (b > a && !SameName(list.substr(a, b - a), name))
            names.push_back(list.substr(a, b - a));
        a = b + 1;
    }
    if (disabled)
        names.push_back(name);
    std::string out;
    for (const auto& n : names)
        out += (out.empty() ? "" : "|") + n;
    g_settings.mods_disabled = out;
}

// Every folder of mods\ with what it holds. Texture packs load live: the options menu turns them
// on and off while playing; disc files and Gecko codes need the game started again.
struct ModEntry {
    std::filesystem::path dir;
    std::string name;         // folder name shown in the menu (without a leading '_')
    bool underscore = false;  // folder disabled by its '_' prefix
    int textures = 0, files = 0, codes = 0;  // tex1_ files, other files, Gecko inis
    bool boot_on = false;  // on when the game started
    bool on = false;
    bool tex_loaded = false;
    aurora::texture::ReplacementGroup group;
    bool pc = false;  // made for the PC release: only some of its files are used
    std::string desc;
};
std::filesystem::path g_mods_dir;
std::vector<ModEntry> g_mod_list;
bool g_mods_scanned = false;
bool g_boot_mods = true;  // global "mods" setting when the game started

// Inside a folder, links followed: this one leads back to a folder it is in.
bool LeadsBack(const std::filesystem::path& link, const std::filesystem::path& dir) {
    std::error_code ec;
    const std::filesystem::path to = std::filesystem::canonical(link, ec);
    const std::filesystem::path at = ec ? std::filesystem::path() : std::filesystem::canonical(dir, ec);
    return !ec && std::mismatch(to.begin(), to.end(), at.begin(), at.end()).first == to.end();
}

// Every file under dir, in name order on any disk. What cannot be read (a broken link, no permission) is left out and the
// rest goes on.
void ListFiles(const std::filesystem::path& dir, int depth, ModContents& m) {
    std::error_code ec, bad;
    std::vector<std::pair<std::string, std::filesystem::directory_entry>> entries;
    for (std::filesystem::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec))
        entries.emplace_back(plat::LowerUtf8(it->path().filename()), *it);
    std::sort(entries.begin(), entries.end(), [](const auto& a, const auto& b) { return a.first < b.first; });
    for (const auto& [name, entry] : entries) {
        const bool folder = entry.is_directory(bad), file = !folder && entry.is_regular_file(bad);
        // Reloaded-II's: its description, or a dvdroot folder in case it was left out
        if (!m.pc && depth <= 3)
            m.pc = file ? name == "modconfig.json" : name == "dvdroot";
        if (file)
            m.files.push_back(entry.path());
        else if (folder && depth < 32 &&
                 (entry.symlink_status(bad).type() == std::filesystem::file_type::directory || !LeadsBack(entry.path(), dir)))
            ListFiles(entry.path(), depth + 1, m);
    }
}

}  // namespace

const ModContents& ModRead(const std::filesystem::path& mod, bool again) {
    static std::map<std::filesystem::path, ModContents> s_mods;
    const auto [at, added] = s_mods.try_emplace(mod);
    ModContents& m = at->second;
    if (!added && !again)
        return m;
    m = {};
    ListFiles(mod, 0, m);
    return m;
}

namespace {
aurora::texture::ReplacementGroup LoadTexturePack(const std::filesystem::path& mod, int priority) {
    aurora::texture::ReplacementOptions opt;
    opt.priority = priority;
    // The files of a folder come together: each folder is looked at once.
    opt.accept = [mod, folder = std::filesystem::path(), wanted = false](const std::filesystem::path& file) mutable {
        if (std::filesystem::path parent = file.parent_path(); parent != folder) {
            folder = std::move(parent);
            wanted = true;
            for (const auto& part : folder.lexically_relative(mod)) {
                const std::string raw = plat::Utf8(part);
                wanted = wanted && !IsOtherGameFolder(raw) && !IsButtonSetFolder(Lower(raw));
            }
        }
        return wanted;
    };
    return aurora::texture::load_replacement_files(mod, ModRead(mod).files, opt);
}

// Mod description in the PC menu, in the game language (0 en, 1 de, 2 fr, 3 es, 4 it).
void DescribeMod(ModEntry& m) {
    static const char* const kText[5][6] = {
        {"Texture pack (%d). Applies instantly. ", "Replaces game files (%d): restart the game. ",
         "Gecko codes (%d): restart the game. ", "Nothing to load in this folder. ", "Folder: ",
         "Made for the PC version: only its voices, music and videos are used. "},
        {"Texturpaket (%d). Wird sofort \xc3\xbc" "bernommen. ", "Ersetzt Spieldateien (%d): Spiel neu starten. ",
         "Gecko-Codes (%d): Spiel neu starten. ", "In diesem Ordner gibt es nichts zu laden. ", "Ordner: ",
         "F\xc3\xbcr die PC-Version: Nur Stimmen, Musik und Videos werden verwendet. "},
        {"Pack de textures (%d). S'applique imm\xc3\xa9" "diatement. ",
         "Remplace des fichiers du jeu (%d) : red\xc3\xa9" "marre le jeu. ",
         "Codes Gecko (%d) : red\xc3\xa9" "marre le jeu. ", "Rien \xc3\xa0 charger dans ce dossier. ", "Dossier : ",
         "Con\xc3\xa7u pour la version PC : seules ses voix, sa musique et ses vid\xc3\xa9os sont utilis\xc3\xa9" "es. "},
        {"Pack de texturas (%d). Se aplica al momento. ", "Cambia archivos del juego (%d): hay que reiniciar el juego. ",
         "C\xc3\xb3" "digos Gecko (%d): hay que reiniciar el juego. ", "No hay nada que cargar en esta carpeta. ",
         "Carpeta: ", "Hecho para la versi\xc3\xb3n de PC: solo se usan sus voces, m\xc3\xbasica y v\xc3\xad" "deos. "},
        {"Pacchetto di texture (%d). Si applica subito. ", "Sostituisce file del gioco (%d): riavvia il gioco. ",
         "Codici Gecko (%d): riavvia il gioco. ", "Niente da caricare in questa cartella. ", "Cartella: ",
         "Creato per la versione PC: si usano solo voci, musica e video. "},
    };
    const auto& t = kText[std::clamp(g_settings.language, 0, 4)];
    std::string d;
    char buf[160];
    if (m.textures) {
        std::snprintf(buf, sizeof buf, t[0], m.textures);
        d += buf;
    }
    if (m.files) {
        std::snprintf(buf, sizeof buf, t[1], m.files);
        d += buf;
        if (m.pc)
            d += t[5];
    }
    if (m.codes) {
        std::snprintf(buf, sizeof buf, t[2], m.codes);
        d += buf;
    }
    if (d.empty())
        d = t[3];
    d += std::string(t[4]) + "mods\\" + plat::Utf8(m.dir.filename());
    m.desc = d;
}

void ScanMods() {
    if (g_mods_scanned || g_mods_dir.empty())
        return;
    g_mods_scanned = true;
    std::error_code ec;
    std::vector<std::filesystem::path> dirs;
    for (std::filesystem::directory_iterator it(g_mods_dir, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = plat::Utf8(it->path().filename());
        std::error_code bad;
        if (it->is_directory(bad) && !name.empty() && name[0] != '.')
            dirs.push_back(it->path());
    }
    std::sort(dirs.begin(), dirs.end());
    for (const auto& dir : dirs) {
        ModEntry m;
        m.dir = dir;
        m.name = plat::Utf8(dir.filename());
        m.underscore = m.name[0] == '_';
        if (m.underscore)
            m.name.erase(0, 1);
        const ModContents& contents = ModRead(dir);
        m.pc = contents.pc;
        for (const auto& file : contents.files) {
            const std::string fname = plat::LowerUtf8(file.filename());
            const std::string ext = plat::LowerUtf8(file.extension());
            if (fname.rfind("tex1_", 0) == 0) {
                m.textures++;
            } else if (ext == ".ini") {
                std::ifstream in(file, std::ios::binary);
                std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
                if (Lower(text).find("[gecko") != std::string::npos)
                    m.codes++;
            } else if (m.pc) {
                m.files += PcModFileWorks(file) || fname == "bank3e.pac";
            } else if (ext != ".txt" && ext != ".md" && ext != ".png" && ext != ".jpg" && ext != ".jpeg" &&
                       ext != ".dds" && ext != ".url" && ext != ".pdf" && ext != ".json" && ext != ".gif" &&
                       ext != ".webp" && ext != ".htm" && ext != ".html") {
                m.files++;
            }
        }
        m.on = !m.underscore && !IsDisabledInIni(m.name);
        m.boot_on = m.on;
        DescribeMod(m);
        g_mod_list.push_back(std::move(m));
    }
}

int ModPriority(const ModEntry& m) { return int(&m - g_mod_list.data()) + 1; }

}  // namespace

std::vector<std::filesystem::path> ModsEnabled(const std::filesystem::path& mods_dir) {
    std::vector<std::filesystem::path> mods;
    std::error_code ec;
    for (std::filesystem::directory_iterator it(mods_dir, ec), end; !ec && it != end; it.increment(ec)) {
        const std::string name = plat::Utf8(it->path().filename());
        std::error_code bad;
        if (it->is_directory(bad) && !name.empty() && name[0] != '_' && name[0] != '.' && !IsDisabledInIni(name))
            mods.push_back(it->path());
    }
    std::sort(mods.begin(), mods.end());
    return mods;
}

void ModsMenuInit(const std::filesystem::path& mods_dir) {
    g_mods_dir = mods_dir;
    g_boot_mods = g_settings.mods;
}

void ModsLoadTextures(const std::filesystem::path& mods_dir) {
    g_mods_dir = mods_dir;
    std::error_code ec;
    if (!std::filesystem::is_directory(mods_dir, ec)) {
        std::filesystem::create_directories(mods_dir, ec);
        return;
    }
    ScanMods();
    for (auto& m : g_mod_list) {
        if (!m.on) {
            Log("mod \"%s\": desactivado", m.name.c_str());
            continue;
        }
        if (m.textures == 0)
            continue;
        const double t0 = PerfSeconds();
        m.group = LoadTexturePack(m.dir, ModPriority(m));
        m.tex_loaded = true;
        Log("mod \"%s\": %zu textures (%.0f ms)", m.name.c_str(), m.group.registrations.size(),
            (PerfSeconds() - t0) * 1000.0);
    }
}

// The textures the game holds now: RwTexture -> id of its texture pack file (0: none has it). Exactly what each stage
// uses, whatever the mod. Game thread.
static std::unordered_map<uint32_t, uint64_t> g_textures;
static uint32_t g_raster_ext = 0;                 // where the GameCube data is in a RwRaster
static std::atomic<bool> g_packs_changed{false};  // a pack turned on or off while playing (render thread)

// A texture the game has added to a dictionary, its texels already in memory: its pack file starts loading.
// What a RwRaster has of the GameCube's own.
struct RasterGcData {
    static constexpr uint32_t kSize = 0x34u;
    uint32_t address;

    game::Value<uint32_t> format() const { return {address + 0x0Cu}; }  // GxFormat
    game::Value<uint32_t> texels() const { return {address + 0x1Cu}; }
    game::Value<uint32_t> palette() const { return {address + 0x20u}; }
};
// Where it is in the raster: the library decides it when it starts.
constexpr game::Value<uint32_t> raster_gc_data_offset() { return {0x8042CA48u}; }
// The console's texture formats: grey, grey and alpha, colour, with a palette (C) and compressed (Cmpr).
enum GxFormat : uint32_t { kI4 = 0x0, kI8 = 0x1, kIa4 = 0x2, kRgba8 = 0x6, kC4 = 0x8, kC8 = 0x9, kCmpr = 0xE };

static uint64_t PrefetchTexture(uint32_t texture) {
    const game::rw::Raster raster{IsGuestRam(texture, 4) ? game::rw::Texture{texture}.raster() : 0u};
    const RasterGcData gc{raster.address + g_raster_ext};
    if (!IsGuestRam(raster.address, 0x28) || !IsGuestRam(gc.address, RasterGcData::kSize))
        return 0;
    const uint32_t w = raster.width(), h = raster.height(), depth = raster.depth();
    const uint32_t format = gc.format(), texels = gc.texels(), palette = gc.palette();
    if (w == 0 || h == 0 || w > 1024 || h > 1024 || format > kCmpr)
        return 0;
    const bool wide = format == kI8 || format == kIa4 || format == kC8;     // 8x4 texel tiles
    const bool nibble = format == kI4 || format == kC4 || format == kCmpr;  // 8x8 tiles
    const uint32_t tw = wide || nibble ? 8 : 4, th = nibble ? 8 : 4;
    const uint32_t bytes = (w + tw - 1) / tw * ((h + th - 1) / th) * (format == kRgba8 ? 64 : 32);
    if (!IsGuestRam(texels, bytes))
        return 0;
    const bool indexed = (raster.type_and_format() & game::rw::Raster::kHasPalette) != 0;
    const uint32_t colours = indexed && depth <= 8 ? 2u << depth : 0;
    const void* tlut = colours != 0 && IsGuestRam(palette, colours) ? GuestPtr(palette, colours) : nullptr;
    return aurora::texture::prefetch_replacement(w, h, format, GuestPtr(texels, bytes), bytes, tlut,
                                                 tlut ? colours : 0);
}

// Loaded, or loaded again at the same address, or added to another dictionary: counted once.
static void HoldTexture(uint32_t texture) {
    uint64_t& id = g_textures[texture];
    const uint64_t before = id;
    id = PrefetchTexture(texture);
    aurora::texture::release_replacement(before);
}

static void DropTexture(uint32_t texture) {
    if (const auto it = g_textures.find(texture); it != g_textures.end()) {
        aurora::texture::release_replacement(it->second);
        g_textures.erase(it);
    }
}

int ModsTexturePacksLoaded() {
    int n = 0;
    for (const auto& m : g_mod_list)
        n += m.tex_loaded ? 1 : 0;
    return n;
}

int ModsCount() {
    ScanMods();
    return (int)g_mod_list.size();
}
const char* ModsName(int i) { return i >= 0 && i < ModsCount() ? g_mod_list[i].name.c_str() : ""; }
const char* ModsDesc(int i) { return i >= 0 && i < ModsCount() ? g_mod_list[i].desc.c_str() : ""; }
int ModsGet(int i) { return i >= 0 && i < ModsCount() && g_mod_list[i].on ? 1 : 0; }

void ModsSet(int i, int on_value) {
    if (i < 0 || i >= ModsCount())
        return;
    ModEntry& m = g_mod_list[i];
    const bool on = on_value != 0;
    if (on == m.on)
        return;
    if (on && m.underscore) {
        // Folder disabled by its '_' prefix: drop the prefix (nothing of it is loaded).
        std::error_code ec;
        const auto to = m.dir.parent_path() / std::filesystem::path(std::u8string(m.name.begin(), m.name.end()));
        std::filesystem::rename(m.dir, to, ec);
        if (ec) {
            Log("mod \"%s\": no se pudo renombrar la carpeta (%s)", m.name.c_str(), ec.message().c_str());
            return;
        }
        m.dir = to;
        m.underscore = false;
        DescribeMod(m);
    }
    SetDisabledInIni(m.name, !on);
    m.on = on;
    if (g_boot_mods && m.textures) {
        if (on && !m.tex_loaded) {
            ModRead(m.dir, true);  // its files may have changed since the game started
            m.group = LoadTexturePack(m.dir, ModPriority(m));
            m.tex_loaded = true;
        } else if (!on && m.tex_loaded) {
            aurora::texture::unregister_replacements(m.group);
            m.group = {};
            m.tex_loaded = false;
        }
        g_packs_changed = true;
    }
    Log("mod \"%s\": %s", m.name.c_str(), on ? "activado" : "desactivado");
    SettingsSave();
}

// Changes that only apply when the game starts again.
int ModsNeedRestart() {
    if (g_settings.mods != g_boot_mods)
        return 1;
    if (!g_boot_mods)
        return 0;  // no mod is loaded, nor will be
    return std::any_of(g_mod_list.begin(), g_mod_list.end(),
                       [](const ModEntry& m) { return m.on != m.boot_on && (m.files || m.codes); });
}

// ---- Gecko codes from mod ini files ([Gecko_Enabled]); memory writes only, no code patches ----
// Notas: docs/notas_codigo.md#mods-gecko-codes
namespace {

struct GeckoCode {
    std::string name;
    std::vector<uint32_t> words;  // pairs
    bool disabled = false;
};
std::vector<GeckoCode> g_gecko;
std::vector<std::pair<uint32_t, uint32_t>> g_text_ranges;  // main.dol text sections

bool InText(uint32_t addr) {
    for (const auto& r : g_text_ranges)
        if (addr >= r.first && addr < r.second)
            return true;
    return false;
}

std::string TrimS(const std::string& s) {
    const size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos)
        return {};
    return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

void LoadGeckoFile(const std::filesystem::path& file, const std::string& mod) {
    std::ifstream in(file);
    std::string line, section;
    std::vector<GeckoCode> codes;
    std::vector<std::string> enabled;
    bool has_enabled = false;
    while (std::getline(in, line)) {
        line = TrimS(line);
        if (line.empty())
            continue;
        if (line[0] == '[') {
            section = Lower(line);
            if (section == "[gecko_enabled]")
                has_enabled = true;
            continue;
        }
        if (section == "[gecko]") {
            if (line[0] == '$') {
                codes.push_back({TrimS(line.substr(1))});
            } else if (line[0] != '*' && !codes.empty()) {
                unsigned a = 0, b = 0;
                if (std::sscanf(line.c_str(), "%8x %8x", &a, &b) == 2) {
                    codes.back().words.push_back(a);
                    codes.back().words.push_back(b);
                }
            }
        } else if (section == "[gecko_enabled]" && line[0] == '$') {
            enabled.push_back(TrimS(line.substr(1)));
        }
    }
    int n = 0;
    for (auto& c : codes) {
        if (c.words.empty())
            continue;
        if (has_enabled && std::find(enabled.begin(), enabled.end(), c.name) == enabled.end())
            continue;
        g_gecko.push_back(std::move(c));
        n++;
    }
    if (n)
        Log("mod \"%s\": %d codigos Gecko (%s)", mod.c_str(), n, plat::Utf8(file.filename()).c_str());
}

void DisableCode(GeckoCode& c, const char* why) {
    c.disabled = true;
    Log("codigo Gecko \"%s\" desactivado: %s", c.name.c_str(), why);
}

// The first byte of each code says what it does.
namespace gecko {
constexpr uint32_t kTypeMask = 0xEEu;  // without the highest bit of the address and kUsePo
constexpr uint32_t kUsePo = 0x10u;     // the address is from po, not from ba
constexpr uint32_t kAddressMask = 0x01FFFFFFu;
// Types.
constexpr uint32_t kWrite8 = 0x00u, kWrite16 = 0x02u, kWrite32 = 0x04u, kWriteString = 0x06u, kWriteSerial = 0x08u;
constexpr uint32_t kFirstIf32 = 0x20u, kLastIf32 = 0x26u, kLastIf16 = 0x2Eu;
constexpr uint32_t kRunAsm = 0xC0u, kInsertAsm = 0xC2u, kInsertAsm2 = 0xC4u;  // PowerPC code in the lines after
constexpr uint32_t kIfBaInRange = 0xCEu;
// Whole first bytes.
constexpr uint32_t kInsertAsmPo = 0xC3u;
constexpr uint32_t kEndAll = 0xE0u, kEndSome = 0xE2u, kEndOfCodes = 0xF0u;
constexpr uint32_t kInsertAsmChecked = 0xF2u, kInsertAsmChecked2 = 0xF4u, kFindAndSetPo = 0xF6u;
// In kEndSome.
constexpr uint32_t kHowMany = 0x1Fu, kElse = 0x00100000u;
// How a kIf compares: two bits of its type.
constexpr uint32_t kTestMask = 6u, kTestEqual = 0u, kTestDifferent = 2u, kTestGreater = 4u;  // else, less
}  // namespace gecko

// Conditions: 2x memory, Ax registers and counters, CE range of the base address, F6 search.
bool IsCondition(uint32_t ct) {
    constexpr uint32_t kFamily = 0xE0u, kMemory = 0x20u, kRegisters = 0xA0u;
    return (ct & kFamily) == kMemory || (ct & kFamily) == kRegisters || (ct & gecko::kTypeMask) == gecko::kIfBaInRange;
}

// Words of data after the first line of a code.
size_t DataWords(uint32_t ct, uint32_t w0, uint32_t w1) {
    if (ct == gecko::kInsertAsmChecked || ct == gecko::kInsertAsmChecked2)
        return size_t(w1 & 0xFFu) * 2u;
    if (ct == gecko::kFindAndSetPo)
        return size_t(w0 & 0xFFu) * 2u;
    switch (ct & gecko::kTypeMask) {
    case gecko::kWriteString: return (size_t(w1) + 7u) / 8u * 2u;  // bytes
    case gecko::kWriteSerial: return 2u;
    case gecko::kRunAsm:
    case gecko::kInsertAsm:
    case gecko::kInsertAsm2: return size_t(w1) * 2u;
    default: return 0u;
    }
}

// As the original code handler (codehandler.s), one code at a time. Notas: docs/notas_codigo.md#mods-gecko-codes
void RunCode(GeckoCode& c) {
    uint32_t ba = kGuestRamStart, po = kGuestRamStart;  // "base address" and "pointer": a code can move them
    uint32_t off = 0;  // a bit for each condition still open, the innermost in bit 0: 1 = it or one around it is false
    const auto& w = c.words;
    for (size_t i = 0; i + 1 < w.size() && !c.disabled; i += 2) {
        const uint32_t w0 = w[i], w1 = w[i + 1];
        const uint32_t ct = w0 >> 24;
        const uint32_t type = ct & gecko::kTypeMask;
        const uint32_t addr = ((ct & gecko::kUsePo) ? po : ba) + (w0 & gecko::kAddressMask);
        if (IsCondition(ct) || ct == gecko::kFindAndSetPo) {
            if ((w0 & 1u) && ct != gecko::kFindAndSetPo)
                off >>= 1;  // ends the one before first
            off = off << 1 | (off & 1u);
        }
        if (ct == gecko::kEndAll || ct == gecko::kEndSome) {
            if (ct == gecko::kEndAll) {
                off = 0;
            } else {
                off >>= w0 & gecko::kHowMany;  // ends that many (none: only the "else")
                if ((w0 & gecko::kElse) && !(off & 2u))
                    off ^= 1u;  // else
            }
            if (w1 >> 16)
                ba = w1 & 0xFFFF0000u;
            if (w1 & 0xFFFFu)
                po = w1 << 16;
            continue;
        }
        if (ct == gecko::kEndOfCodes)
            break;
        if (off & 1u) {
            i += DataWords(ct, w0, w1);
            continue;
        }
        if (type >= gecko::kFirstIf32 && type <= gecko::kLastIf16) {
            const bool word = type <= gecko::kLastIf32;
            const uint32_t a = addr & (word ? ~3u : ~1u);
            bool met = false;
            if (GuestPtr(a, word ? 4u : 2u)) {
                const uint32_t v = word ? Read32(a) : Read16(a) & ~(w1 >> 16) & 0xFFFFu, x = word ? w1 : w1 & 0xFFFFu;
                const uint32_t test = type & gecko::kTestMask;
                met = test == gecko::kTestEqual       ? v == x
                      : test == gecko::kTestDifferent ? v != x
                      : test == gecko::kTestGreater   ? v > x
                                                      : v < x;
            }
            if (!met)
                off |= 1u;
            continue;
        }
        switch (type) {
        case gecko::kWrite8:
        case gecko::kWrite16:
        case gecko::kWrite32: {
            const uint32_t size = type == gecko::kWrite8 ? 1u : type == gecko::kWrite16 ? 2u : 4u;
            const uint32_t count = size == 4u ? 1u : (w1 >> 16) + 1u;
            if (InText(addr)) {
                DisableCode(c, "parche de codigo (el codigo esta recompilado)");
                break;
            }
            for (uint32_t k = 0; k < count; k++) {
                const uint32_t a = addr + k * size;
                if (!GuestPtr(a, size))
                    break;
                if (size == 1u)
                    *GuestPtr(a) = (uint8_t)w1;
                else if (size == 2u)
                    Write16(a, (uint16_t)w1);
                else
                    Write32(a, w1);
            }
            break;
        }
        case gecko::kWriteString: {  // w1 bytes follow
            const uint32_t len = w1;
            if (InText(addr)) {
                DisableCode(c, "parche de codigo (el codigo esta recompilado)");
                break;
            }
            for (uint32_t k = 0; k < len; k++) {
                const size_t wi = i + 2 + k / 4;
                if (wi >= w.size() || !GuestPtr(addr + k))
                    break;
                *GuestPtr(addr + k) = (uint8_t)(w[wi] >> (24 - 8 * (k % 4)));
            }
            i += ((len + 7u) / 8u) * 2u;
            break;
        }
        default:
            if (ct == gecko::kInsertAsm || ct == gecko::kInsertAsmPo || ct == gecko::kRunAsm)
                DisableCode(c, "inserta ensamblador PowerPC (no aplicable a codigo recompilado)");
            else {
                char why[64];
                std::snprintf(why, sizeof why, "tipo %02X no soportado", ct);
                DisableCode(c, why);
            }
            break;
        }
    }
}

}  // namespace

void ModsLoadCheats(const std::filesystem::path& mods_dir, const std::vector<uint8_t>& dol) {
    g_gecko.clear();
    g_text_ranges.clear();
    if (dol.size() >= game::DolHeader::kSize) {
        const game::DolHeader header{dol.data()};
        for (uint32_t s = 0; s < header.kFirstDataSection; s++) {
            const uint32_t addr = header.address(s), size = header.size(s);
            if (addr && size)
                g_text_ranges.push_back({addr, addr + size});
        }
    }
    std::error_code ec;
    if (!std::filesystem::is_directory(mods_dir, ec))
        return;
    for (const auto& mod : ModsEnabled(mods_dir))
        for (const auto& file : ModRead(mod).files)
            if (plat::LowerUtf8(file.extension()) == ".ini")
                LoadGeckoFile(file, plat::Utf8(mod.filename()));
}

void ModsTexturesFrame() {
    if (g_packs_changed.exchange(false))  // what is on screen now loads (and leaves) as if it had been there before
        for (const auto& entry : g_textures)
            HoldTexture(entry.first);
}

void ModsCheatsTick() {
    for (auto& c : g_gecko)
        if (!c.disabled)
            RunCode(c);
}

}  // namespace sh

PPC_EXTERN_FUNC(sub_801A4B3C_orig);
// RwTexDictionaryAddTexture (r3 = dictionary, r4 = texture).
void wrap_fn_801A4B3C(PPCContext& ctx, uint8_t* base) {
    const uint32_t texture = uint32_t(ctx.r[4]);
    sub_801A4B3C_orig(ctx, base);
    sh::g_raster_ext = sh::raster_gc_data_offset();
    if (sh::g_boot_mods)
        sh::HoldTexture(texture);
}

PPC_EXTERN_FUNC(sub_801A491C_orig);
// RwTextureDestroy (r3 = texture): one reference less; the last one frees it.
void wrap_fn_801A491C(PPCContext& ctx, uint8_t* base) {
    const uint32_t texture = uint32_t(ctx.r[3]);
    if (sh::IsGuestRam(texture, 0x58) && sh::game::rw::Texture{texture}.references() == 1u)
        sh::DropTexture(texture);
    sub_801A491C_orig(ctx, base);
}
