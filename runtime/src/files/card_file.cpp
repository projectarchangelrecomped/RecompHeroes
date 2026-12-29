// The player's save on the disk. See card_file.h.
#include "card_file.h"

#include "background.h"
#include "platform.h"
#include "runtime.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <mutex>
#include <optional>
#include <regex>
#include <string>
#include <thread>

namespace fs = std::filesystem;

namespace sh::card_file {
namespace {

// The biggest memory card there is has 16 MB. A bigger file is not one: it is not read, only moved.
constexpr uintmax_t kBiggestFile = 16u << 20;
constexpr int kMostKept = 10;

fs::path& g_path = *new fs::path;

// What the file had when this session last read it or wrote it. Something else there: another program changed it.
// With g_path, only touched by whoever holds g_file.
std::vector<uint8_t>& g_known = *new std::vector<uint8_t>;  // never destroyed, like the writer below
std::mutex& g_file = *new std::mutex;

std::atomic<uint64_t> g_saved_version{0};
std::atomic<uint32_t> g_failures{0};

// Tests. SH_CARD_CUT=<n>: the process ends at the n-th step of writing a file, as in a power cut.
// SH_CARD_SLOW_MS=<ms>: a disk that takes that long to start.
void DiskStep() {
    static const int s_cut = std::getenv("SH_CARD_CUT") ? std::atoi(std::getenv("SH_CARD_CUT")) : 0;
    static std::atomic<int> s_steps{0};
    if (s_cut != 0 && ++s_steps == s_cut) {
        Log("tarjeta: prueba, corte en el paso %d", s_cut);
        plat::ExitNow(9);
    }
}
void DiskWakesUp() {
    static const char* const s_slow = std::getenv("SH_CARD_SLOW_MS");
    if (s_slow != nullptr)
        std::this_thread::sleep_for(std::chrono::milliseconds(std::atoi(s_slow)));
}

bool IsThere(const fs::path& path) {
    std::error_code ec;
    return fs::symlink_status(path, ec).type() != fs::file_type::not_found;
}

bool IsReadOnly(const fs::path& path) {
    std::error_code ec;
    return (fs::status(path, ec).permissions() & fs::perms::owner_write) == fs::perms::none;
}

void MakeWritable(const fs::path& path) {
    std::error_code ec;
    fs::permissions(path, fs::perms::owner_write, fs::perm_options::add, ec);
}

bool ReadWhole(const fs::path& path, std::vector<uint8_t>* contents) {
    std::error_code ec;
    const uintmax_t size = fs::file_size(path, ec);
    if (ec || size > kBiggestFile)
        return false;
    FILE* f = plat::Fopen(path, "rb");
    if (f == nullptr)
        return false;
    contents->resize(size_t(size));
    const bool whole = std::fread(contents->data(), 1, contents->size(), f) == contents->size() && std::fgetc(f) == EOF &&
                       std::ferror(f) == 0;
    std::fclose(f);
    return whole;
}

// Its own name for each copy of the game: two of them never write the same one.
fs::path TemporaryName(const fs::path& path) {
    fs::path temporary = path;
    temporary += ".tmp-" + std::to_string(plat::ProcessId());
    return temporary;
}

bool WriteTemporary(const fs::path& temporary, const std::vector<uint8_t>& contents) {
    std::error_code ec;
    fs::create_directories(temporary.parent_path(), ec);
    FILE* f = plat::Fopen(temporary, "wb");
    if (f == nullptr)
        return false;
    DiskStep();
    bool ok = std::fwrite(contents.data(), 1, contents.size(), f) == contents.size();
    ok = plat::SyncFile(f) && ok;
    ok = std::fclose(f) == 0 && ok;
    DiskStep();
    if (!ok)
        fs::remove(temporary, ec);
    return ok;
}

fs::path KeptName(int number) {
    fs::path kept = g_path;
    kept += ".kept" + std::to_string(number);
    return kept;
}

// The first name that is free. There are never more than kMostKept files: with all of them there, the last one gives way,
// and the first ones, from before anything went wrong, stay.
fs::path NextKeptName() {
    int number = 1;
    while (number < kMostKept && IsThere(KeptName(number)))
        ++number;
    return KeptName(number);
}

// Keeps a copy of what the file has now. The file itself stays where it is.
bool KeepCopy(const std::vector<uint8_t>& contents) {
    std::vector<uint8_t> other;
    for (int number = 1; number <= kMostKept; ++number)
        if (IsThere(KeptName(number)) && ReadWhole(KeptName(number), &other) && other == contents)
            return true;  // there is one already
    const fs::path kept = NextKeptName();
    if (IsThere(kept))
        MakeWritable(kept);
    if (!ReplaceWholeFile(kept, contents))
        return false;
    Log("tarjeta: queda una copia de la que habia en %s", plat::Utf8(kept).c_str());
    return true;
}

// For a file that cannot be read: it cannot be copied, so it gets a second name and the first one is then given to the new
// card. A disk without second names (FAT) has it renamed.
bool KeepUnreadable() {
    std::error_code ec;
    if (!plat::MoveOver(g_path, g_path))
        return false;  // another program holds it: it could not be replaced, and it may be readable later
    for (int number = 1; number <= kMostKept; ++number)
        if (fs::equivalent(g_path, KeptName(number), ec))
            return true;  // it has its second name already
    const fs::path kept = NextKeptName();
    const fs::path temporary = TemporaryName(kept);
    fs::create_hard_link(g_path, temporary, ec);
    if (!plat::MoveOver(ec ? g_path : temporary, kept)) {
        fs::remove(temporary, ec);
        return false;
    }
    Log("tarjeta: la que habia no se puede leer: queda en %s", plat::Utf8(kept).c_str());
    return true;
}

// After this, replacing the file loses nothing. False: it has something that could not be kept.
bool NothingToLose(bool readable, const std::vector<uint8_t>& contents) {
    if (!IsThere(g_path))
        return true;
    if (!readable)
        return KeepUnreadable();
    const bool read_only = IsReadOnly(g_path);
    if (contents == g_known && !read_only)
        return true;
    if (!KeepCopy(contents))
        return false;
    if (read_only)
        MakeWritable(g_path);
    g_known = contents;
    return true;
}

// Whoever calls it holds g_file.
bool SaveNow(const std::vector<uint8_t>& card) {
    const fs::path temporary = TemporaryName(g_path);
    if (!WriteTemporary(temporary, card))
        return false;
    // Looked at last, with the new card already on the disk: another program has the least time to change it.
    std::vector<uint8_t> contents;
    const bool readable = ReadWhole(g_path, &contents);
    if (!NothingToLose(readable, contents) || !plat::MoveOver(temporary, g_path)) {
        std::error_code ec;
        fs::remove(temporary, ec);
        return false;
    }
    DiskStep();
    g_known = card;
    return true;
}

// Whoever calls it holds g_file.
bool RehearseNow() {
    std::vector<uint8_t> contents;
    const bool there = IsThere(g_path);
    if (there && ReadWhole(g_path, &contents))
        return SaveNow(contents);
    // No file, or one that cannot be read: is there room for the card, and can that one be moved?
    const fs::path temporary = TemporaryName(g_path);
    if (!WriteTemporary(temporary, std::vector<uint8_t>(kCardSize, 0xFF)))
        return false;
    std::error_code ec;
    fs::remove(temporary, ec);
    return !there || plat::MoveOver(g_path, g_path);
}

// ---- The writer: one thread, and at most one request waiting for it.

struct Job {
    Request request = 0;
    uint64_t version = 0;
    std::optional<std::vector<uint8_t>> card;  // none: a rehearsal
};

struct Writer {
    std::mutex mutex;  // guards the rest
    std::condition_variable news;
    std::optional<Job> waiting;
    Request last_request = 0;
    Request last_finished = 0;
    bool last_written = false;
    bool runs = false;
};
// Never destroyed: its thread is still waiting when the process ends, and Linux would wait for it for ever.
Writer& g_writer = *new Writer;

bool Do(const Job& job) {
    DiskWakesUp();
    std::lock_guard lock(g_file);
    if (!job.card)
        return RehearseNow();
    if (!SaveNow(*job.card))
        return false;
    g_saved_version.store(job.version, std::memory_order_release);
    return true;
}

// A backup program or an antivirus holds the file for a moment: that is not a failure.
bool DoPatiently(const Job& job) {
    constexpr int kTries = 4;
    constexpr auto kPause = std::chrono::milliseconds(150);
    for (int tries = 1;; ++tries) {
        bool done = false;
        try {
            done = Do(job);
        } catch (const std::exception& e) {
            Log("tarjeta: %s", e.what());
        }
        if (done || tries == kTries)
            return done;
        std::this_thread::sleep_for(kPause);
    }
}

void Finish(const Job& job, bool written) {
    if (!written && g_failures++ == 0)
        Log("tarjeta: no se puede guardar en %s, se sigue intentando", plat::Utf8(g_path).c_str());
    if (written && g_failures.exchange(0) != 0)
        Log("tarjeta: ya se puede guardar");
    {
        std::lock_guard lock(g_writer.mutex);
        g_writer.last_finished = job.request;
        g_writer.last_written = written;
    }
    g_writer.news.notify_all();
}

void WriterThread() {
    plat::SetThreadName("guardar tarjeta");
    for (;;) {
        std::unique_lock lock(g_writer.mutex);
        g_writer.news.wait(lock, [] { return g_writer.waiting.has_value(); });
        const Job job = std::move(*g_writer.waiting);
        g_writer.waiting.reset();
        lock.unlock();
        Finish(job, DoPatiently(job));
    }
}

Request Ask(Job job) {
    std::unique_lock lock(g_writer.mutex);
    const Request request = job.request = ++g_writer.last_request;
    if (!job.card && g_writer.waiting) {  // a card that is waiting is never lost to a rehearsal: writing it answers the same
        job.version = g_writer.waiting->version;
        job.card = std::move(g_writer.waiting->card);
    }
    if (!g_writer.runs)
        g_writer.runs = RunBackground("guardar tarjeta", WriterThread);
    if (g_writer.runs) {
        g_writer.waiting = std::move(job);
        lock.unlock();
        g_writer.news.notify_all();
    } else {  // no thread to be had: the game waits for it
        lock.unlock();
        Finish(job, DoPatiently(job));
    }
    return request;
}

Answer ResultLocked(Request request) {
    if (g_writer.last_finished < request)
        return Answer::Waiting;
    return g_writer.last_written ? Answer::Written : Answer::Failed;
}

// A power cut in the middle of a save leaves its temporary file. One that another copy of the game is writing now cannot
// be deleted on Windows; on Linux that game writes it again. Only the names the game gives: MemoryCardA.raw.tmp-<process>,
// MemoryCardA.raw.kept<n>.tmp-<process>, and MemoryCardA.raw.tmp up to 0.9.9. A copy the player calls anything else stays.
void DeleteOldTemporaries() {
    static const std::regex kOurs(R"((\.kept\d+)?\.tmp(-\d+)?)");
    const std::string card = plat::Utf8(g_path.filename());
    std::error_code ec;
    std::vector<fs::path> old;
    for (fs::directory_iterator it(g_path.parent_path(), ec), end; !ec && it != end; it.increment(ec))
        if (const std::string name = plat::Utf8(it->path().filename());
            name.starts_with(card) && std::regex_match(name.substr(card.size()), kOurs))
            old.push_back(it->path());
    for (const fs::path& path : old)
        fs::remove(path, ec);
}

}  // namespace

void SetPath(const fs::path& path) {
    g_path = path;
    DeleteOldTemporaries();
}

const fs::path& Path() { return g_path; }

bool ReplaceWholeFile(const fs::path& path, const std::vector<uint8_t>& contents) {
    const fs::path temporary = TemporaryName(path);
    if (!WriteTemporary(temporary, contents))
        return false;
    if (plat::MoveOver(temporary, path)) {
        DiskStep();
        return true;
    }
    std::error_code ec;
    fs::remove(temporary, ec);
    return false;
}

Found Read(std::vector<uint8_t>* card) {
    std::unique_lock lock(g_file, std::try_to_lock);
    if (!lock)
        return Found::WriterBusy;
    if (!IsThere(g_path))
        return Found::Nothing;
    std::vector<uint8_t> contents;
    if (!ReadWhole(g_path, &contents))
        return Found::Unreadable;
    // One cut short, or a bigger card of another program, is used, but a copy of it is kept before it is replaced.
    const bool whole = contents.size() == kCardSize;
    if (whole)
        g_known = contents;
    Log("memory card A: %s%s", plat::Utf8(g_path).c_str(),
        whole ? "" : " (no mide lo que una tarjeta: se usa, y al guardar queda una copia)");
    contents.resize(kCardSize, 0xFF);
    *card = std::move(contents);
    return Found::Card;
}

Request Save(std::vector<uint8_t> card, uint64_t version) { return Ask({0, version, std::move(card)}); }
Request Rehearse() { return Ask({}); }

Answer Result(Request request) {
    std::lock_guard lock(g_writer.mutex);
    return ResultLocked(request);
}

Request LastRequest() {
    std::lock_guard lock(g_writer.mutex);
    return g_writer.last_request;
}

Answer WaitFor(Request request, unsigned ms) {
    std::unique_lock lock(g_writer.mutex);
    g_writer.news.wait_for(lock, std::chrono::milliseconds(ms),
                           [request] { return ResultLocked(request) != Answer::Waiting; });
    return ResultLocked(request);
}

bool FileHas(const std::vector<uint8_t>& card) {
    std::unique_lock lock(g_file, std::try_to_lock);
    return lock && card == g_known && IsThere(g_path);
}

uint64_t SavedVersion() { return g_saved_version.load(std::memory_order_acquire); }
uint32_t FailuresInARow() { return g_failures.load(std::memory_order_relaxed); }

}  // namespace sh::card_file
