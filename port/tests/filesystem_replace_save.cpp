// OG-314: ResourceFileSystem::replaceSaveFile bounded retry of MoveFileExW on a transient
// ERROR_ACCESS_DENIED / ERROR_SHARING_VIOLATION (a host-platform robustness fix with no
// original-game counterpart). A helper thread stands in for a scanner holding the save open
// without FILE_SHARE_DELETE.
#include "filesystem.h"

#include <windows.h>

#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <system_error>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {
using Bytes = std::vector<unsigned char>;

Bytes readAll(const fs::path& path)
{
    std::ifstream file(path, std::ios::binary);
    if (!file) throw std::runtime_error("Could not read the test save.");
    return Bytes(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

void requireNoTemporary(const fs::path& saves)
{
    for (const auto& entry : fs::directory_iterator(saves))
        if (entry.path().extension() == L".tmp") throw std::runtime_error("A temporary save file was left behind.");
}

// Opens the target on a helper thread with FILE_SHARE_READ | FILE_SHARE_WRITE (no
// FILE_SHARE_DELETE), signals once the handle is held, and closes it `hold` after begin() unless
// `hold` is negative, in which case the handle stays open until release(). Timing the hold from
// begin() (called just before the measured replace) rather than from the open keeps the lower
// elapsed-time bound independent of scheduling delays on the main thread.
class Holder {
public:
    Holder(const fs::path& target, std::chrono::milliseconds hold)
        : opened(CreateEventW(nullptr, TRUE, FALSE, nullptr)), go(CreateEventW(nullptr, TRUE, FALSE, nullptr)),
          stop(CreateEventW(nullptr, TRUE, FALSE, nullptr))
    {
        if (!opened || !go || !stop) throw std::runtime_error("Could not create holder events.");
        thread = std::thread([this, target, hold] {
            const HANDLE handle = CreateFileW(target.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE,
                                              nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
            openError = handle == INVALID_HANDLE_VALUE ? GetLastError() : ERROR_SUCCESS;
            SetEvent(opened);
            if (handle == INVALID_HANDLE_VALUE) return;
            WaitForSingleObject(go, INFINITE);
            WaitForSingleObject(stop, hold.count() < 0 ? INFINITE : static_cast<DWORD>(hold.count()));
            CloseHandle(handle);
        });
        WaitForSingleObject(opened, INFINITE);
        if (openError != ERROR_SUCCESS) {
            release();
            throw std::system_error(static_cast<int>(openError), std::system_category(), "Hold test save");
        }
    }
    ~Holder()
    {
        release();
        CloseHandle(opened);
        CloseHandle(go);
        CloseHandle(stop);
    }
    void begin() { SetEvent(go); }
    void release()
    {
        SetEvent(go);
        SetEvent(stop);
        if (thread.joinable()) thread.join();
    }

private:
    HANDLE opened;
    HANDLE go;
    HANDLE stop;
    DWORD openError = ERROR_SUCCESS;
    std::thread thread;
};

// Upper bound only catches an unbounded retry loop. The retry sleeps total 310 ms, but the
// measured call also creates, writes and flushes the temporary save, and under parallel build
// or ctest load the flush and the sleeps can overrun by well over a second.
constexpr std::chrono::milliseconds retryCeiling{5000};

void verifyHeldThenReleased(const ResourceFileSystem& files, const fs::path& saves)
{
    const Bytes first{1, 2, 3, 4};
    const Bytes second{9, 8, 7, 6, 5};
    files.replaceSaveFile("Gangstar2.sav", first);
    const auto target = saves / "Gangstar2.sav";
    if (readAll(target) != first) throw std::runtime_error("Initial save not published.");

    // Without the hold being released this rename fails with ERROR_ACCESS_DENIED (see
    // verifyHeldForever); the retry must ride out a 40 ms hold.
    std::chrono::steady_clock::duration elapsed{};
    {
        Holder holder(target, std::chrono::milliseconds(40));
        holder.begin();
        const auto start = std::chrono::steady_clock::now();
        files.replaceSaveFile("Gangstar2.sav", second);
        elapsed = std::chrono::steady_clock::now() - start;
    }
    if (readAll(target) != second) throw std::runtime_error("Retried replace did not publish the new bytes.");
    if (elapsed < std::chrono::milliseconds(30))
        throw std::runtime_error("Replace succeeded while the target was still held; the hold was not exercised.");
    if (elapsed > retryCeiling)
        throw std::runtime_error("Replace retry exceeded its bounded budget.");
    requireNoTemporary(saves);
}

void verifyHeldForever(const ResourceFileSystem& files, const fs::path& saves)
{
    const Bytes kept{5, 5, 5};
    const Bytes rejected{6, 6, 6, 6};
    files.replaceSaveFile("Gangstar2.sav", kept);
    const auto target = saves / "Gangstar2.sav";
    Holder holder(target, std::chrono::milliseconds(-1));
    const auto start = std::chrono::steady_clock::now();
    bool reported = false;
    try {
        files.replaceSaveFile("Gangstar2.sav", rejected);
    } catch (const std::system_error& error) {
        const auto expected = std::system_error(static_cast<int>(ERROR_ACCESS_DENIED), std::system_category(),
                                                "Replace save");
        if (error.code() != expected.code() || std::string(error.what()) != expected.what())
            throw std::runtime_error(std::string("Unexpected replace failure: ") + error.what() + " (" +
                                     std::to_string(error.code().value()) + ")");
        reported = true;
    }
    const auto elapsed = std::chrono::steady_clock::now() - start;
    holder.release();
    if (!reported) throw std::runtime_error("Replacing a permanently held save did not fail.");
    if (elapsed > retryCeiling)
        throw std::runtime_error("Replace retry exceeded its bounded budget.");
    if (readAll(target) != kept) throw std::runtime_error("A failed replace changed the previous save.");
    requireNoTemporary(saves);
}
}

int main()
{
    struct Scratch {
        fs::path path;
        ~Scratch()
        {
            std::error_code ignored;
            fs::remove_all(path, ignored);
        }
    } scratch{fs::temp_directory_path() /
              ("OpenGangstar-og314-" + std::to_string(GetCurrentProcessId()) + '-' +
               std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()))};
    try {
        const auto resources = scratch.path / "resources";
        const auto saves = scratch.path / "saves";
        fs::create_directories(resources);
        const ResourceFileSystem files(resources, saves);
        verifyHeldThenReleased(files, saves);
        verifyHeldForever(files, saves);
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
    std::cout << "filesystem_replace_save: ok\n";
    return 0;
}
