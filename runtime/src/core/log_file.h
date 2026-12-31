// A text file that never makes its writers wait for the disk. A thread writes it.
#pragma once

#include <condition_variable>
#include <cstdio>
#include <filesystem>
#include <mutex>
#include <string>

namespace sh {

class LogFile {
public:
    // Null if it can't be made. Never deleted, its thread uses it until the game ends.
    static LogFile* Open(const std::filesystem::path& path);
    void Write(const char* line);
    void Flush();  // waits until the lines are in the file
    void Close();  // what comes later is lost

private:
    explicit LogFile(FILE* file);

    FILE* file_;
    bool has_thread_ = false;
    std::timed_mutex waiting_mutex_, disk_mutex_;
    std::condition_variable_any wake_;
    std::string waiting_, writing_;
};

}  // namespace sh
