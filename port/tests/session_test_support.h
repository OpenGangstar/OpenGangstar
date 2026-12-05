#pragma once
// OG-341: test-only plumbing shared by the world-session tests (tests/world_session.cpp,
// world_host_npc.cpp, world_host_player.cpp, world_host_side_mission_session.cpp and the other tests that
// build a per-process save directory under %TEMP%). Nothing here is production code.
//
// * SteppedClock: the session's device clock (RetailWorldSessionOwners::deviceClock, OG-335). It advances
//   only by what the test steps, so GS3DStuff::update's `getRealTime() - lastTime` and every scene-pool
//   timestamp are independent of the wall-clock duration of the load (parallel ctest, Debug).
// * freshTestDirectory / installTestCleanup: a per-process %TEMP% directory that is removed on every exit
//   path the process can still act on: the normal return and std::exit (atexit), an uncaught exception
//   (std::terminate, whose handler ends with std::_Exit), abort() (SIGABRT: Debug CRT assertions) and the
//   unhandled SEH exceptions the CRT maps to signals (SIGSEGV / SIGILL / SIGFPE: an access violation, illegal
//   instruction or float exception; not an integer division by zero, a stack overflow or a fail-fast, which
//   end the process with their own status and leave the directory). A process killed from outside
//   (TerminateProcess, as a ctest timeout does) runs none of them, so the Debug CRT's abort() and assertion
//   message boxes, which would block an unattended test until the ctest timeout, are replaced: a Debug CRT
//   report (_ASSERTE, _CRT_ERROR such as heap corruption) is written to stderr and fails the test through
//   abort(), as the message box's Abort would.

#include "retail_scene_pool.h"

#include <array>
#include <crtdbg.h>
#include <csignal>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <exception>
#include <filesystem>
#include <initializer_list>
#include <iostream>
#include <stdexcept>
#include <string>
#include <system_error>

#include <process.h>

namespace session_test {

// OG-335: one 33 ms frame per StateMachine::update is the caller's `clock.now += 33`.
struct SteppedClock final : RetailScenePoolTimer {
    std::uint32_t now = 0;
    std::uint32_t getRealTime() override { return now; }
};

// The registered directories. Fixed storage of trivially destructible paths (wide strings in static arrays
// would be destroyed by the static destructors, before or after the atexit handler): the handlers below may
// run in any order relative to static destruction, from a signal or an SEH filter.
struct TestDirectories {
    static constexpr std::size_t capacity = 8, length = 260;
    std::array<wchar_t[length], capacity> paths{};
    std::size_t count = 0;
};
inline TestDirectories &testDirectories() {
    static TestDirectories directories; // trivially destructible: never torn down before a late handler
    return directories;
}

inline void removeTestDirectories() noexcept {
    auto &directories = testDirectories();
    for (std::size_t i = 0; i < directories.count; ++i) {
        std::error_code ignored;
        std::filesystem::remove_all(std::filesystem::path(directories.paths[i]), ignored);
    }
}

// Reports an uncaught exception and removes the directories; std::_Exit skips the static destructors.
[[noreturn]] inline void terminateHandler() {
    try {
        if (auto e = std::current_exception())
            std::rethrow_exception(e);
        std::cerr << "terminate without exception\n";
    } catch (const std::exception &error) {
        std::cerr << "terminate: " << error.what() << '\n';
    } catch (...) {
        std::cerr << "terminate: non-standard exception\n";
    }
    removeTestDirectories();
    std::_Exit(3);
}

// abort() (a Debug CRT assertion, an abort in a callee) and the CRT's signals for an unhandled SEH
// exception: named on stderr (the CRT's default action ends every one of them with exit code 3), removed,
// then the default action ends the process.
inline void signalHandler(int signal) {
    std::fputs(signal == SIGABRT   ? "session_test: SIGABRT (abort)\n"
               : signal == SIGSEGV ? "session_test: SIGSEGV (access violation)\n"
               : signal == SIGILL  ? "session_test: SIGILL (illegal instruction)\n"
                                   : "session_test: SIGFPE (float exception)\n",
               stderr);
    std::fflush(stderr);
    removeTestDirectories();
    std::signal(signal, SIG_DFL);
    std::raise(signal);
}

#ifdef _DEBUG
// A Debug CRT report of type _CRT_ASSERT (_ASSERTE, the debug heap's checks) or _CRT_ERROR (heap corruption)
// is a test failure, as the message box's Abort made it: the report is written to stderr, then abort() (the
// SIGABRT handler: removal, exit code 3). With only the stderr report mode the CRT would continue and the
// test could pass. _CRT_WARN reports keep their default handling.
inline int __cdecl crtReportHook(int type, char *message, int *) {
    if (type == _CRT_WARN)
        return 0;
    std::fputs(message, stderr);
    std::fflush(stderr);
    std::abort();
}
#endif

// Installed once per process, before the first directory is created.
inline void installTestCleanup() {
    static const bool installed = [] {
        // No message box (Debug abort(), _ASSERTE, _CRT_ERROR) and no Windows Error Reporting: the process
        // ends at once and the handlers below run.
        _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#ifdef _DEBUG
        for (const int type : {_CRT_ASSERT, _CRT_ERROR}) {
            _CrtSetReportMode(type, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
            _CrtSetReportFile(type, _CRTDBG_FILE_STDERR);
        }
        _CrtSetReportHook2(_CRT_RPTHOOK_INSTALL, crtReportHook);
#endif
        std::set_terminate(terminateHandler);
        std::atexit([] { removeTestDirectories(); });
        for (const int signal : {SIGABRT, SIGSEGV, SIGILL, SIGFPE})
            std::signal(signal, signalHandler);
        return true;
    }();
    (void)installed;
}

// %TEMP%/<prefix>_<pid>, emptied and created; removed on every exit path above. Repeated calls with one
// prefix reuse (and re-empty) the same directory.
inline std::filesystem::path freshTestDirectory(const std::string &prefix) {
    installTestCleanup();
    auto path = std::filesystem::temp_directory_path() / (prefix + "_" + std::to_string(_getpid()));
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    auto &directories = testDirectories();
    const auto &name = path.native();
    bool known = false;
    for (std::size_t i = 0; i < directories.count; ++i)
        known = known || name == directories.paths[i];
    if (!known) {
        if (directories.count == TestDirectories::capacity || name.size() >= TestDirectories::length)
            throw std::runtime_error("session_test::freshTestDirectory: cannot register " + path.string());
        name.copy(directories.paths[directories.count], name.size());
        directories.paths[directories.count][name.size()] = L'\0';
        ++directories.count;
    }
    return path;
}

} // namespace session_test
