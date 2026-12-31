// Disc reads served from the exported game/ directory: disc offsets are mapped back to the
// files they came from through the disc's own FST (game/sys/fst.bin).
#include "background.h"
#include "game_memory.h"
#include "bytes.h"
#include "disc_assets.h"
#include "runtime.h"

#include <aurora/texture.hpp>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <compare>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <list>
#include <map>
#include <mutex>
#include <string>
#include <thread>
#include <sstream>
#include <utility>
#include <vector>

#include "platform.h"

namespace sh {
namespace {
std::atomic<uint32_t> g_dvd_opens{0}, g_dvd_reads{0};
std::atomic<uint64_t> g_dvd_open_us{0}, g_dvd_seek_us{0}, g_dvd_us{0};

struct DiscFile {
    uint64_t offset;
    uint32_t size;
    std::filesystem::path path;
    bool special_bank = false;  // se_s40_tbl.bin
    std::string name = {};      // UTF-8, for the log
};

std::vector<DiscFile> g_files;  // sorted by offset

// Special stage sound table (#51): 12-byte entries {u16 id, ..., +5 3D range in hundreds, 0 = 400}.
// The Chao ship flies 300-900 units ahead, so at the default range its voices are silent, on the
// disc too. Option chao_voices: range 2000 for those voices.
void WidenChaoRange(uint8_t* data, uint64_t pos, uint32_t length) {
    for (uint64_t entry = (pos + 11) / 12 * 12; entry + 12 <= pos + length; entry += 12) {
        uint8_t* e = data + (entry - pos);
        const unsigned id = (e[0] << 8) | e[1];
        if ((id == 0x7800 || (id >= 0x7808 && id <= 0x7813)) && e[5] == 0)
            e[5] = 20;
    }
}

struct OpenFile {
    const DiscFile* file;
    FILE* fp;
};
std::list<OpenFile> g_open;  // LRU of open handles

// FST names are Shift-JIS; the exporter wrote them as Unicode file names.
std::filesystem::path FstName(const std::string& name) { return plat::FstName(name); }

// Reads the files whole (of the music and voices, the start), in the background: only the system's cache keeps them, nothing
// is held here. Bytes read.
size_t ReadAhead(const std::vector<std::filesystem::path>& files) {
    std::vector<char> block(1u << 20);
    size_t total = 0;
    for (const auto& file : files) {
        std::ifstream f(file, std::ios::binary);
        const bool streamed = file.extension() == ".adx" || file.extension() == ".afs";
        do {
            f.read(block.data(), std::streamsize(block.size()));
            total += size_t(f.gcount());
        } while (f && !streamed);
    }
    return total;
}

// The texture packs' images for the textures in those files: loaded now, not when the game gets to each texture.
void PrefetchImages(const std::vector<std::filesystem::path>& files) {
    if (!g_settings.mods)
        return;
    plat::LowerThreadPriority();
    const double t0 = PerfSeconds();
    size_t images = 0;
    for (const auto& file : files)
        disc::EachTexture(file, [&images](const disc::RawTexture& t) {
            images += aurora::texture::prefetch_replacement(t.w, t.h, t.format, t.texels, t.size, t.palette, t.palette_size,
                                                            true) != 0;
        });
    Log("dvd: %zu imagenes de paquetes pedidas por adelantado (%.0f ms)", images, (PerfSeconds() - t0) * 1000.0);
}

// The files of a stage and its teams, read ahead while the stage's card shows: the game opens the card (`file`), waits two
// seconds and then asks for the rest one by one. On a hard disk finding each one takes longer than reading it.
void PrefetchStage(const DiscFile& file) {
    if (!file.name.starts_with("stg") || file.name.find("title_disp") != 5u)
        return;
    const std::string stage = file.name.substr(3, 2);  // of stg01title_disp.one: the rest of its files have the same number
    static std::atomic<bool> s_reading{false};
    if (s_reading.exchange(true))
        return;
    std::vector<std::string> starts;  // of the names, in the order the game asks for them
    constexpr const char* kMembers[][3] = {{"so", "ta", "kn"}, {"sh", "ro", "om"}, {"am", "cr", "bi"}, {"es", "be", "ve"}};
    for (uint32_t player : {0u, 1u})
        if (const uint32_t team = game::action().team(player); team < std::size(kMembers))
            for (const std::string member : kMembers[team])
                starts.insert(starts.end(), {member + "_", member + "."});
    std::string sounds;  // two stages in a row share them, with the number of the first: the last one up to this stage
    for (const DiscFile& f : g_files)
        if (f.name.starts_with("SE_S") && f.name.ends_with("ST.mlt") && f.name <= "SE_S" + stage + "ST.mlt")
            sounds = std::max(sounds, f.name.substr(4, 2));
    starts.insert(starts.end(), {"s" + stage, "stg" + stage, "SE_S" + sounds, "se_s" + sounds, "hint0" + stage, "SNG_STG" + stage});
    starts.insert(starts.end(), {"setidtbl", "cmn_", "eff_", "ef_", "en_"});
    std::vector<std::filesystem::path> list, used;  // used: all but the enemies, that each stage has a few of
    for (const std::string& start : starts)
        for (const DiscFile& f : g_files)
            if (f.name.starts_with(start)) {
                list.push_back(f.path);
                if (start != "en_")
                    used.push_back(f.path);
            }
    if (!RunBackground("precarga de la fase", [list = std::move(list), used = std::move(used), stage] {
            const double t0 = PerfSeconds();
            const size_t total = ReadAhead(list);
            s_reading = false;
            Log("dvd: fase %s leida por adelantado (%zu archivos, %zu KB, %.0f ms)", stage.c_str(), list.size(), total / 1024u,
                (PerfSeconds() - t0) * 1000.0);
            PrefetchImages(used);
        }))
        s_reading = false;
}

// The file open, or nullptr with errno.
FILE* Handle(const DiscFile* file) {
    for (auto it = g_open.begin(); it != g_open.end(); ++it) {
        if (it->file == file) {
            g_open.splice(g_open.begin(), g_open, it);
            return it->fp;
        }
    }
    const double t0 = PerfSeconds();
    FILE* fp = plat::Fopen(file->path, "rb");
    const int error = errno;
    const double open_ms = (PerfSeconds() - t0) * 1000.0;
    g_dvd_opens.fetch_add(1, std::memory_order_relaxed);
    g_dvd_open_us.fetch_add((uint64_t)(open_ms * 1000.0), std::memory_order_relaxed);
    static const bool s_log = std::getenv("SH_DVD_LOG") != nullptr;  // debug: disc files opened
    if (s_log)
        Log("dvd open %s %.1f ms", plat::Utf8(file->path).c_str(), open_ms);
    if (open_ms > 10.0) {  // perf.log: slow opens (antivirus scan on open, cold disk)
        char line[512];
        std::snprintf(line, sizeof line, "dvd    abrir %.1f ms %s (%u KB)", open_ms, plat::Utf8(file->path.filename()).c_str(),
                      file->size / 1024u);
        PerfText(line);
    }
    if (!fp) {
        errno = error;
        return nullptr;
    }
    PrefetchStage(*file);
    g_open.push_front({file, fp});
    if (g_open.size() > 16) {
        std::fclose(g_open.back().fp);
        g_open.pop_back();
    }
    return fp;
}

const DiscFile* g_bad_file = nullptr;  // the last read that failed: its file and errno (0: the file ends too soon)
int g_bad_errno = 0;

// A handle that failed (a disk unplugged, a network folder gone) never works again: the next try opens the file anew.
bool ReadFailed(const DiscFile* file) {
    g_bad_errno = errno;
    g_bad_file = file;
    for (auto it = g_open.begin(); it != g_open.end(); ++it)
        if (it->file == file) {
            std::fclose(it->fp);
            g_open.erase(it);
            break;
        }
    return false;
}

}  // namespace

std::filesystem::path g_game_dir;

// perf.log: disc work since the last call: opens, seeks and reads, each its count and time.
void DvdPerfTake(DvdPerf* out) {
    out->opens = g_dvd_opens.exchange(0, std::memory_order_relaxed);
    out->open_ms = (double)g_dvd_open_us.exchange(0, std::memory_order_relaxed) / 1000.0;
    out->seek_ms = (double)g_dvd_seek_us.exchange(0, std::memory_order_relaxed) / 1000.0;
    out->reads = g_dvd_reads.exchange(0, std::memory_order_relaxed);
    out->read_ms = (double)g_dvd_us.exchange(0, std::memory_order_relaxed) / 1000.0;
}

namespace {
std::vector<uint8_t> g_fst;                      // disc FST, mod files patched in
std::vector<std::filesystem::path> g_override;   // per FST entry: mod file serving it
std::vector<bool> g_off_disc;                    // per FST entry: that file has no place on the disc, only its name
std::map<std::string, std::filesystem::path> g_by_name;  // lower-case disc file name -> host file, mods included

void Put32(uint8_t* p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

// Voices in an .afs (0: not one). The game asks for them by number.
uint32_t AfsCount(const std::filesystem::path& file) {
    std::ifstream in(file, std::ios::binary);
    uint8_t h[8] = {};
    in.read(reinterpret_cast<char*>(h), sizeof h);
    return in && h[0] == 'A' && h[1] == 'F' && h[2] == 'S' ? uint32_t(h[4] | h[5] << 8 | h[6] << 16) | uint32_t(h[7]) << 24 : 0;
}

// The place of each mod file in the FST the game sees: past the end of the disc, one after another. A disc position is 32 bits
// of bytes, so there is room up to 4 GB. The player of videos opens them by name (DvdHostPath): they go last, smallest first,
// and one with no room left still plays; only Sofdec, its fallback, would read the original.
void PlaceMods(const std::vector<uint64_t>& sizes, uint64_t disc_end) {
    constexpr uint64_t kAlign = 0x8000u, kEnd = 0xFFFF0000u, kMaxSize = 0x7FFFFFFFu;  // the game's file sizes are signed
    struct File {
        bool video;
        uint64_t size;
        uint32_t entry;
        auto operator<=>(const File&) const = default;
    };
    std::vector<File> files;
    for (uint32_t i = 0; i < g_override.size(); i++)
        if (!g_override[i].empty())
            files.push_back({plat::LowerUtf8(g_override[i].extension()) == ".sfd", sizes[i], i});
    std::sort(files.begin(), files.end());
    g_off_disc.assign(g_override.size(), false);
    uint64_t next = (disc_end + kAlign - 1) / kAlign * kAlign;
    for (const File& f : files) {
        if (f.size <= kMaxSize && next + f.size <= kEnd) {
            Put32(&g_fst[f.entry * 12 + 4], (uint32_t)next);
            Put32(&g_fst[f.entry * 12 + 8], (uint32_t)f.size);
            next += (f.size / kAlign + 1) * kAlign;  // an empty file has its own place too
            continue;
        }
        Log("mods: %s (%llu MB) no cabe en el disco, %s", plat::Utf8(g_override[f.entry].filename()).c_str(),
            (unsigned long long)(f.size >> 20), f.video ? "se abre por su nombre" : "se usa el del juego");
        if (f.video)
            g_off_disc[f.entry] = true;
        else
            g_override[f.entry].clear();
    }
}

// Disc file mods: every file under mods\<mod>\ whose path ends like a disc file (files\...,
// <anything>\files\..., or the bare disc path) replaces that file, at any size (PlaceMods). Code (main.dol, .rel modules) is
// recompiled into the executable and cannot be swapped; Dolphin texture packs (tex1_*) are not
// disc files. Of a mod made for the PC release only the files that are the same on both are used; if
// its voices are Japanese, the disc's Japanese short voices and mouths go with them, and its title
// logo if the mod changes the title (japanese.cpp).
void ApplyFileMods(const std::filesystem::path& game_dir, const std::filesystem::path& mods_dir) {
    std::error_code ec;
    if (!std::filesystem::is_directory(mods_dir, ec) || g_fst.size() < 12)
        return;
    const uint32_t count = Be32(&g_fst[8]);
    if ((uint64_t)count * 12 > g_fst.size())
        return;
    const char* strings = (const char*)g_fst.data() + count * 12;
    const size_t strings_size = g_fst.size() - count * 12;
    std::map<std::string, uint32_t> by_path;  // lower-case disc path ("files/x/y") -> entry
    uint64_t disc_end = 0x57058000ull;          // GameCube disc size
    struct Dir {
        std::string path;
        uint32_t end;
    };
    std::vector<Dir> stack{{"", count}};
    for (uint32_t i = 1; i < count; i++) {
        while (stack.size() > 1 && i >= stack.back().end)
            stack.pop_back();
        const uint8_t* e = &g_fst[i * 12];
        const uint32_t name_off = Be32(e) & 0x00FFFFFFu;
        if (name_off >= strings_size)
            return;
        const std::string name = plat::LowerUtf8(FstName(strings + name_off));
        const std::string path = stack.back().path.empty() ? name : stack.back().path + "/" + name;
        if (e[0] != 0) {
            stack.push_back({path, Be32(e + 8)});
        } else {
            by_path[path] = i;
            disc_end = std::max<uint64_t>(disc_end, (uint64_t)Be32(e + 4) + Be32(e + 8));
        }
    }
    const std::vector<std::filesystem::path> mods = ModsEnabled(mods_dir);  // later mods win
    g_override.assign(count, {});
    std::vector<uint64_t> sizes(count);
    bool japanese = false, japanese_logo = false;
    for (const auto& mod : mods) {
        const ModContents& contents = ModRead(mod);
        const bool pc = contents.pc;
        bool voices = false, title = false;  // of the PC release: Japanese voices, its own title
        const std::string mod_name = plat::Utf8(mod.filename());
        int replaced = 0, skipped = 0;
        for (const auto& file : contents.files) {
            const std::string fname = plat::LowerUtf8(file.filename());
            if (fname.rfind("tex1_", 0) == 0)
                continue;
            if (pc && !PcModFileWorks(file)) {
                if (fname == "bank3e.pac")
                    japanese = voices = IsJapaneseBank(file, game_dir);
                title |= fname == "adv_title_us.one";
                ++skipped;
                continue;
            }
            std::vector<std::string> parts;
            for (const auto& part : file.lexically_relative(mod))
                parts.push_back(plat::LowerUtf8(part));
            uint32_t entry = 0;
            for (size_t k = 0; k < parts.size() && entry == 0; k++) {
                std::string key;
                for (size_t j = k; j < parts.size(); j++)
                    key += (j > k ? "/" : "") + parts[j];
                if (auto f = by_path.find(key); f != by_path.end())
                    entry = f->second;
            }
            if (entry == 0)
                continue;
            const std::string ext = plat::LowerUtf8(file.extension());
            if (ext == ".rel" || ext == ".dol") {
                Log("mod \"%s\": %s es codigo recompilado, no se puede sustituir", mod_name.c_str(), fname.c_str());
                continue;
            }
            const auto size = std::filesystem::file_size(file, ec);
            if (ec) {
                Log("mod \"%s\": %s no se puede leer, se ignora", mod_name.c_str(), fname.c_str());
                continue;
            }
            if (pc && ext == ".afs" && AfsCount(file) != AfsCount(game_dir / "files" / "SH_VOICE_E.afs")) {
                Log("mod \"%s\": %s no tiene las voces de este juego, se ignora", mod_name.c_str(), fname.c_str());
                continue;
            }
            g_override[entry] = file;
            sizes[entry] = size;
            replaced++;
        }
        if (replaced)
            Log("mod \"%s\": %d archivos del disco", mod_name.c_str(), replaced);
        if (title)
            japanese_logo = voices;
        if (pc)
            Log("mod \"%s\": de la version de PC, %d archivos que solo valen alli", mod_name.c_str(), skipped);
    }
    if (japanese)
        Log("mods: voces en japones");
    SetJapaneseMod(japanese, japanese && japanese_logo);
    PlaceMods(sizes, disc_end);
}
}  // namespace

bool DvdPrepare(const std::filesystem::path& game_dir, const std::filesystem::path& mods_dir, bool mods) {
    g_fst.clear();
    g_override.clear();
    g_off_disc.clear();
    g_fst = disc::ReadAll(game_dir / "sys" / "fst.bin");
    if (g_fst.empty())
        return false;
    if (mods)
        ApplyFileMods(game_dir, mods_dir);
    return true;
}

const std::vector<uint8_t>& DvdFst() { return g_fst; }

namespace {
// What the game reads until the main menu, in its order, and before the card of every stage, read in the background while the
// window opens: the game asks for it file by file, and on a hard disk finding each one takes longer than reading it.
void PrefetchMenus() {
    RunBackground("precarga de menus", [] {
        static const char* const kLang[5] = {"E", "G", "F", "S", "I"};  // 0 en, 1 de, 2 fr, 3 es, 4 it
        static const char* const kText[5] = {"TextEnglish.utx", "TextGerman.utx", "TextFrench.utx", "TextSpanish.utx",
                                             "TextItalian.utx"};
        const int language = std::clamp(g_settings.language, 0, 4);
        const std::filesystem::path files = g_game_dir / "files";
        std::vector<std::filesystem::path> list;
        const auto add = [&list](std::string_view name) {
            for (const DiscFile& file : g_files)
                if (file.name == name)
                    list.push_back(file.path);
        };
        for (const std::string_view name :
             {"am_dff.one", "so_dff.one", "so_anm.one", "ro_anm.one", "be_anm.one",  // Amy's wall jump (PrepareWall)
              "startLoad.txd", "SE_BASIC.mlt", "SE_CMNGK.mlt", "SE_PLAYERS.mlt", "SE_ENEMY.mlt", "SE_VOICE_E.mlt",
              "se_sy_tbl.bin", "se_cn_tbl.bin", "se_en_tbl.bin", "se_pl_tbl.bin", "SE_VO_tbl.bin", "TSonic.str",
              "advertiseD.rel", "adv_num24.met", "adv_num24.bmp", "madv_num24.bmp", "sega.prs", "mc_bunner_e.tp",
              "mc_icon01.tp", "mc_icon02.tp", "mc_icon03.tp", "SH_VOICE_E.afs", "a_euascii00.met", "a_euascii_0.png",
              "a_euascii01.met", "a_euascii_1.png", "a_euascii02.met", "a_euascii_2.png", kText[language],
              "SNG_TITLE1.adx", "SNG_TITLE2.adx", "SNG_SYS4.adx", "SNG_SYS1.adx"})
            add(name);
        const auto add_folder = [&list](const std::filesystem::path& folder) {
            std::error_code ec, bad;
            for (std::filesystem::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec))
                if (it->is_regular_file(bad) && it->path().extension() == ".one")
                    list.push_back(it->path());
        };
        add_folder(files / "advertise");
        add_folder(files / "advertise" / kLang[language]);
        constexpr std::string_view kOfEveryStage[] = {
            "loading.txd", "loading.anm", "adv_sonicoutline.dff", "adv_ef_warpa.dff", "adv_ef_warpb.dff", "en_common.one",
            "en_icon.one", "obj_common.txd", "mte_gcn.mtd", "comobj.one", "eff_shadow.txd", "null.dff",
            "a_num_s.met", "a_num_sa.png", "a_num_sb.png"};
        const size_t common = list.size();
        for (const std::string_view name : kOfEveryStage)
            add(name);
        for (const std::string_view name : {"stgtitle_disp", "game_disp"})
            add(std::string(name) + kLang[language] + ".one");
        const std::vector<std::filesystem::path> of_every_stage(list.begin() + std::ptrdiff_t(common), list.end());
        add_folder(files / "stgtitle");
        for (const DiscFile& file : g_files)
            if (file.name.ends_with(".rel"))
                list.push_back(file.path);
        if (g_settings.challenge_cheese)
            list.push_back(files / "playmodel" / "cheese.one");
        const double t0 = PerfSeconds();
        const size_t total = ReadAhead(list);
        Log("dvd: menus precargados (%zu archivos, %zu KB, %.0f ms)", list.size(), total / 1024u,
            (PerfSeconds() - t0) * 1000.0);
        PrefetchImages(of_every_stage);  // the card of a stage has no time for them on a hard disk
    });
}
}  // namespace

bool DvdInit(const std::filesystem::path& game_dir) {
    g_game_dir = game_dir;
    g_files.clear();
    g_by_name.clear();
    const auto sys = game_dir / "sys";
    const std::vector<uint8_t> boot = disc::ReadAll(sys / "boot.bin");
    if (g_fst.empty() && !DvdPrepare(game_dir, {}, false))
        return false;
    const std::vector<uint8_t>& fst = g_fst;
    if (boot.size() < 0x440)
        return false;
    const uint32_t dol_off = Be32(&boot[0x420]);
    const uint32_t fst_off = Be32(&boot[0x424]);
    auto add_sys = [&](uint64_t off, const char* name) {
        const auto p = sys / name;
        std::error_code ec;
        const auto size = std::filesystem::file_size(p, ec);
        if (!ec)
            g_files.push_back({off, (uint32_t)size, p});
    };
    add_sys(0, "boot.bin");
    add_sys(0x440, "bi2.bin");
    add_sys(0x2440, "apploader.img");
    add_sys(dol_off, "main.dol");
    add_sys(fst_off, "fst.bin");

    // FST: 12-byte entries, then the string table.
    if (fst.size() < 12)
        return false;
    const uint32_t count = Be32(&fst[8]);
    if ((uint64_t)count * 12 > fst.size())
        return false;
    const char* strings = (const char*)fst.data() + count * 12;
    const size_t strings_size = fst.size() - count * 12;
    struct Dir {
        std::filesystem::path path;
        uint32_t end;
    };
    std::vector<Dir> stack{{game_dir / "files", count}};
    for (uint32_t i = 1; i < count; i++) {
        while (stack.size() > 1 && i >= stack.back().end)
            stack.pop_back();
        const uint8_t* e = &fst[i * 12];
        const uint32_t name_off = Be32(e) & 0x00FFFFFFu;
        const bool dir = e[0] != 0;
        if (name_off >= strings_size)
            return false;
        const std::string name(strings + name_off);
        const auto path = stack.back().path / FstName(name);
        if (dir) {
            stack.push_back({path, Be32(e + 8)});
            continue;
        }
        const auto& host = DvdEntryFromMod(i) ? g_override[i] : path;
        g_files.push_back({Be32(e + 4), Be32(e + 8), DvdEntryFromMod(i) && g_off_disc[i] ? path : host,
                           name == "se_s40_tbl.bin"});
        g_by_name.emplace(plat::LowerUtf8(FstName(name)), host);  // some names repeat: the first one
    }
    std::sort(g_files.begin(), g_files.end(),
              [](const DiscFile& a, const DiscFile& b) { return a.offset < b.offset; });
    for (DiscFile& file : g_files)
        file.name = plat::Utf8(file.path.filename());
    Log("disc: %zu files mapped", g_files.size());
    PrefetchMenus();
    return true;
}

// Host file of a disc file, by name ("E0000_GC.sfd", any case; mods included). Empty if none.
std::filesystem::path DvdHostPath(const std::string& name) {
    const auto file = g_by_name.find(plat::LowerUtf8(FstName(name).filename()));
    return file != g_by_name.end() ? file->second : std::filesystem::path();
}

bool DvdFromMod(const std::string& name) {
    const std::filesystem::path file = DvdHostPath(name);
    return !file.empty() && std::find(g_override.begin(), g_override.end(), file) != g_override.end();
}

bool DvdEntryFromMod(uint32_t entry) { return entry < g_override.size() && !g_override[entry].empty(); }

namespace {
std::string g_read_chain;  // SH_DVD_LOG=3: guest call chain that asked for the read in progress

int LogReads() {
    static const int s_level = [] {
        const char* v = std::getenv("SH_DVD_LOG");
        return v && v[0] >= '2' ? v[0] - '0' : 0;
    }();
    return s_level;
}

// Guest call chain (LR, then saved return addresses). Game thread.
std::string GuestChain() {
    std::string chain = std::string(" <- ") + SymbolName(g_ctx.lr);
    uint32_t sp = g_ctx.r[1];
    for (int k = 0; k < 18 && IsGuestRam(sp); k++) {
        const uint32_t next = game::StackFrame{sp}.caller();
        if (!next || !IsGuestRam(next))
            break;
        chain += " <- ";
        chain += SymbolName(game::StackFrame{next}.return_address());
        sp = next;
    }
    return chain + " [hilo " + std::to_string(uint32_t(game::current_thread())) + "]";
}

bool IsSound(const DiscFile& file) { return file.name.ends_with(".adx") || file.name.ends_with(".afs"); }

// The game reads most files 10 KB at a time and waits for each one: what comes after it in the file is read along with it,
// and those reads need no drive. Of the drive's thread while it is busy, of the game's otherwise.
constexpr uint32_t kAlong = 128u * 1024u;
struct {
    uint64_t offset = 0;
    uint32_t size = 0;
    std::vector<uint8_t> bytes;  // with zeros after the end of the file, for a read rounded up to 32
} g_along;

bool TakeAlong(uint64_t offset, void* out, uint32_t length) {
    const uint64_t at = offset - g_along.offset;
    if (offset < g_along.offset || at >= g_along.size || at + length > g_along.bytes.size())
        return false;
    std::memcpy(out, &g_along.bytes[size_t(at)], length);
    return true;
}

// Drive thread. Without dst nothing is kept: it only tells whether the files can be read.
bool Read(uint64_t offset, uint8_t* dst, uint32_t length) {
    static uint8_t s_unused[0x10000];
    // SH_DVD_DELAY_MS=<n>[:<name>[:<second>]] (tests): a slow card / disc, every read (of the files whose name has that)
    // takes n ms more; with a second, only the first one after it.
    struct Delay {
        int ms = 0;
        std::string name;
        double from = -1.0;
    };
    static Delay s_delay = [] {
        Delay d;
        if (const char* e = std::getenv("SH_DVD_DELAY_MS")) {
            std::istringstream in{e};
            std::string ms, from;
            std::getline(in, ms, ':');
            std::getline(in, d.name, ':');
            std::getline(in, from);
            d.ms = std::atoi(ms.c_str());
            if (!from.empty())
                d.from = PerfSeconds() + std::atof(from.c_str());
        }
        return d;
    }();
    bool started = false;  // something of another file is read already
    while (length) {
        // Reads are rounded up to 32 bytes, and most files have the next one that close: it is not what the game asked for, and
        // opening it costs as much as the file itself.
        if (started && length < 32) {
            if (dst)
                std::memset(dst, 0, length);
            return true;
        }
        auto it = std::upper_bound(g_files.begin(), g_files.end(), offset,
                                   [](uint64_t o, const DiscFile& f) { return o < f.offset; });
        const DiscFile* file = nullptr;
        if (it != g_files.begin()) {
            const DiscFile& f = *std::prev(it);
            if (offset < f.offset + f.size)
                file = &f;
        }
        if (!file) {
            // Padding between files reads as zero.
            const uint64_t next = it == g_files.end() ? offset + length : it->offset;
            const uint32_t n = (uint32_t)std::min<uint64_t>(length, next - offset);
            if (n == 0)
                return false;
            if (dst) {
                std::memset(dst, 0, n);
                dst += n;
            }
            offset += n;
            length -= n;
            continue;
        }
        const uint32_t n = (uint32_t)std::min<uint64_t>(dst ? length : std::min<uint32_t>(length, sizeof s_unused),
                                                        file->offset + file->size - offset);
        FILE* fp = Handle(file);
        const double t0 = PerfSeconds();
#ifndef _WIN32
#define _fseeki64 fseeko
#endif
        double t_seek = t0;
        bool ok = fp && _fseeki64(fp, (int64_t)(offset - file->offset), SEEK_SET) == 0;
        if (ok) {
            t_seek = PerfSeconds();
            errno = 0;
            static const DiscFile* s_damaged = nullptr;  // what comes after could not be read: only what the game asks for
            if (dst && n <= kAlong / 2 && !IsSound(*file) && !file->special_bank && file != s_damaged) {
                const uint32_t rest = file->offset + file->size - offset;
                g_along.size = 0;
                g_along.bytes.resize(std::min(rest, kAlong));
                g_along.offset = offset;
                g_along.size = uint32_t(std::fread(g_along.bytes.data(), 1, g_along.bytes.size(), fp));
                g_along.bytes.resize(g_along.size + (g_along.size == rest ? 31u : 0u));
                ok = TakeAlong(offset, dst, n);
                if (!ok) {
                    s_damaged = file;
                    ok = _fseeki64(fp, (int64_t)(offset - file->offset), SEEK_SET) == 0 && std::fread(dst, 1, n, fp) == n;
                }
            } else {
                ok = std::fread(dst ? dst : s_unused, 1, n, fp) == n;
            }
        }
        if (!ok) {
            ReadFailed(file);
            return false;
        }
        started = true;
        const double t_read = PerfSeconds();
        if (s_delay.ms && file->name.find(s_delay.name) != std::string::npos && PerfSeconds() >= s_delay.from) {
            if (s_delay.from >= 0.0)
                s_delay.from = 1e30;
            std::this_thread::sleep_for(std::chrono::milliseconds(s_delay.ms));
        }
        if (dst && file->special_bank && g_settings.chao_voices)
            WidenChaoRange(dst, offset - file->offset, n);
        const double read_ms = (t_read - t_seek) * 1000.0;
        if (LogReads())
            Log("dvd read %.4f %s +%llX %u%s", t0, plat::Utf8(file->path.filename()).c_str(),
                (unsigned long long)(offset - file->offset), n, g_read_chain.c_str());
        g_dvd_reads.fetch_add(1, std::memory_order_relaxed);
        g_dvd_us.fetch_add((uint64_t)(read_ms * 1000.0), std::memory_order_relaxed);
        g_dvd_seek_us.fetch_add((uint64_t)((t_seek - t0) * 1000000.0), std::memory_order_relaxed);
        if (const double ms = read_ms; ms > 10.0) {
            char line[512];
            std::snprintf(line, sizeof line, "dvd    leer %.1f ms %s (%u KB)", ms, plat::Utf8(file->path.filename()).c_str(),
                          n / 1024u);
            PerfText(line);
        }
        if (dst)
            dst += n;
        offset += n;
        length -= n;
    }
    return true;
}

// The drive, on its own thread: one command at a time, as on the console. The game waits for a read only while it is as
// good as instant, so a slow disk (one that sleeps, a card, the antivirus scan on open) delays the data, never a frame.
// Notas: docs/notas_codigo.md#dvd-drive
// A read that fails is tried again until it works or the game breaks it: a disk that comes back goes on where it was. The
// game only hears of it after kPatience, and shows its disc error screen until the drive is well again (DvdLost).
// Music and voices are read as they play: with the rest of the disc well, one that cannot be read comes as silence after
// kPatience, and almost at once from then on until it can. The game loses that sound; it would stay at its error screen for
// good.
constexpr std::chrono::milliseconds kInstant{1}, kFirstPause{10}, kLongestPause{1000};
constexpr double kPatience = 3.0;  // seconds
struct {
    std::mutex mutex;  // of all below
    std::condition_variable change;
    DvdState state = DvdState::Idle;
    bool waiting = false;  // the game is, for this read
    bool busy = false;     // the thread is on a command, also after telling the game it failed
    bool lost = false;     // the game was told: its memory is no longer written, the thread only looks for the disc
    bool cancel = false;   // the game wants no more of it
    uint64_t offset = 0;
    uint8_t* out = nullptr;
    uint32_t length = 0;
} g_drive;

bool TryRead(uint8_t* out) {
    g_bad_file = nullptr;
    try {
        return Read(g_drive.offset, out, g_drive.length);  // not written while it reads
    } catch (const std::exception&) {  // no memory
        g_bad_errno = ENOMEM;
        return false;
    }
}

// Opened anew: what was read before a disk went may still be in memory.
bool DiscWell() {
    FILE* fp = g_files.empty() ? nullptr : plat::Fopen(g_files.front().path, "rb");
    if (!fp)
        return false;
    const bool ok = std::fgetc(fp) != EOF;
    std::fclose(fp);
    return ok;
}

void DriveThread(void*) {
    constexpr double kSilentPatience = 0.1;
    std::map<const DiscFile*, int> silent;  // the sounds that could not be read: good reads since
    std::unique_lock lock(g_drive.mutex);
    for (;;) {
        g_drive.change.wait(lock, [] { return g_drive.busy; });
        const double t0 = PerfSeconds();
        unsigned tries = 0, next_log = 1;
        const DiscFile* bad = nullptr;
        for (auto pause = kFirstPause; !g_drive.cancel; pause = std::min(pause * 2, kLongestPause)) {
            uint8_t* const out = g_drive.lost ? nullptr : g_drive.out;
            lock.unlock();
            bool ok = TryRead(out);
            if (!ok)
                bad = g_bad_file;
            const char* const name = bad ? bad->name.c_str() : "?";
            if (!ok && bad && IsSound(*bad) &&
                PerfSeconds() - t0 > (silent.contains(bad) ? kSilentPatience : kPatience) && DiscWell()) {
                if (silent.insert_or_assign(bad, 0).second)
                    Log("dvd: %s no se puede leer: el juego sigue sin ese sonido", name);
                if (out)
                    std::memset(out, 0, g_drive.length);
                ok = true;
            } else if (ok && !silent.empty()) {
                const auto it = std::ranges::find_if(silent, [](const auto& s) {
                    return g_drive.offset >= s.first->offset && g_drive.offset < s.first->offset + s.first->size;
                });
                if (it != silent.end() && ++it->second >= 8) {
                    Log("dvd: %s ya se lee", it->first->name.c_str());
                    silent.erase(it);
                }
            } else if (ok && tries) {
                Log("dvd: %s ya se lee (%u intentos fallidos, %.1f s)", name, tries, PerfSeconds() - t0);
            } else if (!ok && ++tries == next_log && !silent.contains(bad)) {
                next_log *= 10;
                Log("dvd: no se puede leer %s: %s (intento %u, se sigue probando)", name,
                    g_bad_errno ? std::strerror(g_bad_errno) : "es mas corto que en el disco", tries);
            }
            lock.lock();
            if (ok)
                break;
            if (!g_drive.lost && !g_drive.cancel && PerfSeconds() - t0 > kPatience) {
                g_drive.lost = true;
                g_drive.state = DvdState::Failed;
                WakeIdle();
            }
            g_drive.change.wait_for(lock, pause, [] { return g_drive.cancel; });
        }
        if (!g_drive.lost)
            g_drive.state = DvdState::Done;  // of a cancelled one nobody asks (DvdCancelRead)
        g_drive.busy = g_drive.lost = false;
        if (g_drive.waiting)
            g_drive.change.notify_all();
        else
            WakeIdle();
    }
}

DvdState TakeRead() {
    const DvdState state = g_drive.state;
    if (state != DvdState::Reading)
        g_drive.state = DvdState::Idle;
    return state;
}
}  // namespace

DvdState DvdStartRead(uint64_t offset, void* out, uint32_t length) {
    static const bool s_started = (plat::StartThread("disc", DriveThread, nullptr), true);
    (void)s_started;
    DvdCancelRead();
    if (TakeAlong(offset, out, length))
        return DvdState::Done;
    if (LogReads() >= 3)
        g_read_chain = GuestChain();
    std::unique_lock lock(g_drive.mutex);
    g_drive.offset = offset;
    g_drive.out = static_cast<uint8_t*>(out);
    g_drive.length = length;
    g_drive.state = DvdState::Reading;
    g_drive.busy = true;
    g_drive.waiting = true;
    g_drive.change.notify_all();
    g_drive.change.wait_for(lock, kInstant, [] { return g_drive.state != DvdState::Reading; });
    g_drive.waiting = false;
    return TakeRead();
}

DvdState DvdTakeRead() {
    std::lock_guard lock(g_drive.mutex);
    return TakeRead();
}

void DvdCancelRead() {
    std::unique_lock lock(g_drive.mutex);
    g_drive.waiting = g_drive.cancel = true;
    g_drive.change.notify_all();  // it may be in the pause between two tries
    g_drive.change.wait(lock, [] { return !g_drive.busy; });
    g_drive.waiting = g_drive.cancel = false;
    TakeRead();
}

bool DvdLost() {
    std::lock_guard lock(g_drive.mutex);
    return g_drive.lost;
}

}  // namespace sh
