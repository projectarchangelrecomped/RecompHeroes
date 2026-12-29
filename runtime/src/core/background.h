// Work off the game's thread that the game can do without. An exception leaving a thread, or one starting it, ends the
// process.
#pragma once

#include "runtime.h"

#include <exception>
#include <thread>
#include <utility>

namespace sh {

// Runs `job` on its own thread. If it throws, or there is no thread for it, the log says so and it is dropped. False: not started.
template <class Job>
bool RunBackground(const char* name, Job job) {
    try {
        std::thread([name, job = std::move(job)]() mutable {
            try {
                job();
            } catch (const std::exception& e) {
                Log("tarea \"%s\" abandonada: %s", name, e.what());
            }
        }).detach();
        return true;
    } catch (const std::exception& e) {
        Log("tarea \"%s\" sin empezar: %s", name, e.what());
        return false;
    }
}

}  // namespace sh
