#pragma once

#include <iostream>
#include <mutex>
#include <set>
#include <string>

// OG-760: a place where the original reads or writes memory that is not its own, and where the port goes on with a defined
// result. Each such place writes one line to the log the first time the program comes there. `place` names it, and is the
// key: a later call with the same `place` writes nothing.
inline void retailReportDeviation(const char *place, const std::string &what) {
    static std::mutex mutex;
    static std::set<std::string> reported;
    const std::lock_guard<std::mutex> lock(mutex);
    if (reported.insert(place).second)
        std::cerr << "Deviation (reported once): " << place << ": " << what << std::endl;
}
