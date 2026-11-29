#pragma once
// OG-186 test only: the record of every other-cluster host method the world session reaches.

#include <cstdint>
#include <stdexcept>
#include <string>
#include <vector>

struct RetailOtherClusterReached : std::logic_error {
    RetailOtherClusterReached(const std::string &cluster, const std::string &name)
        : std::logic_error(cluster + " " + name), clusterId(cluster), method(name) {}
    std::string clusterId, method;
};

struct RetailWorldSessionReachLog {
    struct Entry {
        std::string cluster, method;
        std::int32_t step;  // GSLoading step being run (RetailLoadingState::step before the update)
        bool answered;      // answered by a test rig host (true) or thrown by a strict host (false)
    };
    std::vector<Entry> entries;
    std::int32_t step = -1;
    static RetailWorldSessionReachLog &get() {
        static RetailWorldSessionReachLog log;
        return log;
    }
};

// A strict host method: recorded, then the load stops there.
[[noreturn]] inline void retailWorldSessionReach(const char *cluster, const char *method) {
    auto &log = RetailWorldSessionReachLog::get();
    log.entries.push_back({cluster, method, log.step, false});
    throw RetailOtherClusterReached(cluster, method);
}
// A test rig answer for an other-cluster host method (recorded, the load continues).
inline void retailWorldSessionRigAnswer(const char *cluster, const char *method) {
    auto &log = RetailWorldSessionReachLog::get();
    log.entries.push_back({cluster, method, log.step, true});
}
