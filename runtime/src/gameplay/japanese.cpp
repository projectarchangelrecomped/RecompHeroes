// Other > JP Disc settings: the Japanese release's mouths, title logo and short voices, all of them on this disc. A mod
// with Japanese voices (pc_mods.cpp) brings the mouths and the short voices too, and the logo if it changes the title.
// Notas: docs/notas_codigo.md#jp_version
#include <cstdint>
#include <cstring>
#include <string>
#include <string_view>
#include <vector>

#include "bytes.h"
#include "disc_assets.h"
#include "ppc_recomp_shared.h"
#include "runtime.h"

namespace sh {
namespace {
// The game's sound library: where each bank of sounds is.
struct SoundLibrary {
    uint32_t address;

    game::Value<uint32_t> samples(uint32_t bank) const { return {address + 0x52F8u + bank * 8u}; }  // ARAM address
    game::Value<uint32_t> samples_room(uint32_t bank) const { return {address + 0x52FCu + bank * 8u}; }
    game::Value<uint32_t> tables(uint32_t bank) const { return {address + 0x5378u + bank * 8u}; }
    game::Value<uint32_t> tables_size(uint32_t bank) const { return {address + 0x537Cu + bank * 8u}; }
};
SoundLibrary sound_library() { return {Read32(0x8042CF6Cu)}; }
constexpr uint32_t kVoiceBank = 3u;
constexpr uint32_t kFirstSample = 0x20u;  // in the tables: its length and its coefficients
constexpr const char* kSong = "SNG_TBSFA4E.adx";  // Team Chaotix's Team Blast, in English

bool g_mod_voices = false;     // a mod's voices are Japanese
bool g_mod_logo = false;       // and so is its title logo
bool g_song_japanese = false;  // the Team Blast song playing or last played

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
    const std::vector<uint8_t> file = disc::ReadAll(DvdHostPath(name));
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

// The Japanese file for the one the game asks for ("" = that one).
std::string JapanesePath(std::string_view path) {
    const auto ends = [&](std::string_view s) { return path.size() >= s.size() && path.substr(path.size() - s.size()) == s; };
    constexpr std::string_view kScript = "_e.scr", kTitle = "_us.one";
    if (ends(kScript) && path.find("event") != path.npos && (g_settings.jp_mouths || g_mod_voices))
        return std::string(path.substr(0, path.size() - kScript.size())) + ".scr";
    if (ends(kTitle) && path.find("adv_title") != path.npos && (g_settings.jp_logo || g_mod_logo))  // each language has its own
        return std::string(path.substr(0, path.size() - kTitle.size())) + ".one";
    return {};
}
}  // namespace

void SetJapaneseMod(bool voices, bool logo) {
    g_mod_voices = voices;
    g_mod_logo = logo;
}

void SyncJapaneseVoices() {
    static bool s_japanese = false;    // the bank now in place; the game loads the English one at boot
    static uint8_t s_mark[0x50] = {};  // first sample of the bank put here
    static int s_failed = -1;          // language that could not be loaded: not tried again until the option changes
    const bool want = g_settings.jp_voices || g_mod_voices;
    if (!want && !s_japanese)
        s_failed = -1;
    if ((!want && !s_japanese) || s_failed == int(want))
        return;
    s_failed = -1;
    const SoundLibrary library = sound_library();
    if (!IsGuestRam(library.address, 0x10000u))
        return;
    const uint32_t aram = library.samples(kVoiceBank), room = library.samples_room(kVoiceBank);
    const uint32_t tables = library.tables(kVoiceBank), size = library.tables_size(kVoiceBank);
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

// The game's voice language is Japanese while fn runs.
template <class Fn>
static void InJapanese(PPCContext& ctx, uint8_t* base, Fn fn) {
    const sh::game::ModeSwitch settings = sh::game::mode_switch();
    if (!sh::IsGuestRam(settings.address, 0x40u))
        return fn(ctx, base);
    const uint8_t own = settings.voice_language();
    settings.voice_language() = 0;
    fn(ctx, base);
    settings.voice_language() = own;
}

static bool TeamBlastIsStarting(sh::game::Team team) {
    return team.next_state() == sh::game::TeamState::TeamBlast;
}

// Both calls or neither: one without the other leaves the stage without its music.
static void SkipTeamBlastSong(bool skip) {
    g_ppc_patch_on[sh::game::kPatchNoBlastSong] = skip;
    g_ppc_patch_on[sh::game::kPatchNoMusicReturn] = skip;
}

// Others > Modifiers > Team Blast Audio (team_blast_audio), with the song and the music both on: the game starts the song
// and tells the stage's music to go silent, which it does little by little from the next frame. Telling it to come back at
// once, it is never heard to go. In Hang Castle the game stops its two tracks for the song: here the song takes the
// channel of the one that is not being heard. When the Team Blast ends the game starts both again, as it always does there.
class SongOverStageMusic {
public:
    explicit SongOverStageMusic(bool on)
        : on_(on && sh::game::music_channel(0) != 0u && sh::game::music_channel(1) != 0u),
          two_tracks_(on_ ? sh::game::music_has_two_tracks() : uint8_t(0)),
          stage_channel_(two_tracks_ == 1 ? sh::game::music_track() & 1u : 0u) {
        if (two_tracks_ == 1)
            sh::game::music_has_two_tracks() = 0;
        if (stage_channel_ == 1)
            SwapChannels();
    }
    ~SongOverStageMusic() {
        if (!on_)
            return;
        if (stage_channel_ == 1)
            SwapChannels();
        if (two_tracks_ == 1)
            sh::game::music_has_two_tracks() = two_tracks_;
        const sh::game::MusicChannel stage{sh::game::music_channel(stage_channel_)};
        if (stage.state() == sh::game::MusicState::GoingSilent)
            stage.state() = sh::game::MusicState::ComingBack;
    }
    SongOverStageMusic(const SongOverStageMusic&) = delete;
    SongOverStageMusic& operator=(const SongOverStageMusic&) = delete;

private:
    static void SwapChannels() {
        const uint32_t first = sh::game::music_channel(0);
        sh::game::music_channel(0) = sh::game::music_channel(1);
        sh::game::music_channel(1) = first;
    }

    const bool on_;
    const uint8_t two_tracks_;
    const uint32_t stage_channel_;
};

// fn_80098730: the team enters its next state, if it has one waiting. Runs every frame.
// The option is read when a Team Blast starts: it ends the way it started, whatever the menu says by then.
PPC_EXTERN_FUNC(sub_80098730_orig);
void wrap_fn_80098730(PPCContext& ctx, uint8_t* base) {
    const sh::game::Team team{uint32_t(ctx.r[3])};  // the game function's first argument
    const bool starting = TeamBlastIsStarting(team);
    if (starting)
        SkipTeamBlastSong(sh::g_settings.team_blast_audio == sh::kStageMusicOnly);
    const SongOverStageMusic both(starting && sh::g_settings.team_blast_audio == sh::kBlastAndStageMusic);
    const bool wanted = sh::g_mod_voices || sh::g_settings.jp_voices, mod_song = wanted && sh::DvdFromMod(sh::kSong);
    sh::g_song_japanese = sh::g_mod_voices || (wanted && !mod_song);
    if (sh::g_song_japanese && !mod_song)
        return InJapanese(ctx, base, sub_80098730_orig);
    sub_80098730_orig(ctx, base);
}

// fn_80093290: the Team Blast each frame. Team Chaotix's ends with its song, longer in Japanese.
PPC_EXTERN_FUNC(sub_80093290_orig);
void wrap_fn_80093290(PPCContext& ctx, uint8_t* base) {
    if (sh::g_song_japanese)
        return InJapanese(ctx, base, sub_80093290_orig);
    sub_80093290_orig(ctx, base);
}

// DVDConvertPathToEntrynum(path) -> the file's number (-1: none). A mod's file wins over the Japanese one, looked up by its
// number: the seven title folders use the same names. The Japanese path is shorter: written over the game's for the call.
PPC_EXTERN_FUNC(sub_801D8644_orig);
void wrap_DVDConvertPathToEntrynum(PPCContext& ctx, uint8_t* base) {
    constexpr uint32_t kMax = 128u;
    const uint32_t at = ctx.r[3];
    if (!sh::IsGuestRam(at, kMax))
        return sub_801D8644_orig(ctx, base);
    char* const path = reinterpret_cast<char*>(base + at);
    const size_t size = strnlen(path, kMax);
    const std::string own(path, size), japanese = size < kMax ? sh::JapanesePath(own) : std::string();
    sub_801D8644_orig(ctx, base);
    const uint64_t entry = ctx.r[3];
    if (japanese.empty() || japanese.size() > size || sh::DvdEntryFromMod(uint32_t(entry)))
        return;
    std::memcpy(path, japanese.c_str(), japanese.size() + 1);
    ctx.r[3] = at;
    sub_801D8644_orig(ctx, base);
    std::memcpy(path, own.c_str(), size + 1);
    if (int32_t(uint32_t(ctx.r[3])) < 0)
        ctx.r[3] = entry;
}
