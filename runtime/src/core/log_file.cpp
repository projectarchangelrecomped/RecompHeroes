#include "log_file.h"

#include "platform.h"

#include <chrono>
#include <system_error>
#include <thread>

namespace sh {

LogFile* LogFile::Open(const std::filesystem::path& path) {
    FILE* const file = plat::Fopen(path, "w");
    return file != nullptr ? new LogFile(file) : nullptr;
}

LogFile::LogFile(FILE* file) : file_(file) {
    constexpr size_t kEnough = 64 * 1024;  // a crash can write without asking for memory
    waiting_.reserve(kEnough);
    writing_.reserve(kEnough);
    try {
        std::thread([this] {
            for (;;) {
                {
                    std::unique_lock lock{waiting_mutex_};
                    wake_.wait(lock, [this] { return !waiting_.empty(); });
                }
                Flush();
            }
        }).detach();
        has_thread_ = true;
    } catch (const std::system_error&) {
    }
}

void LogFile::Write(const char* line) {
    {
        std::lock_guard lock{waiting_mutex_};
        waiting_.append(line).push_back('\n');
    }
    if (has_thread_)
        wake_.notify_one();
    else
        Flush();
}

void LogFile::Flush() {
    constexpr auto kStuck = std::chrono::seconds(2);  // the thread that crashed may hold them
    std::unique_lock disk{disk_mutex_, kStuck};
    if (!disk)
        return;
    {
        std::unique_lock lock{waiting_mutex_, kStuck};
        if (!lock)
            return;
        waiting_.swap(writing_);
    }
    if (file_ != nullptr) {
        std::fwrite(writing_.data(), 1, writing_.size(), file_);
        std::fflush(file_);
    }
    writing_.clear();
}

void LogFile::Close() {
    Flush();
    std::lock_guard disk{disk_mutex_};
    if (file_ != nullptr)
        std::fclose(file_);
    file_ = nullptr;
}

}  // namespace sh
