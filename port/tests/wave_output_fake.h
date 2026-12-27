#pragma once

// A sound output for tests (OG-679, OG-762): the waveOut calls of wave_output.h over devices that play into buffers, in the
// time that play() gives them. It can fail as a real one does. Nothing here reaches the computer's sound.
#include "wave_output.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cstdint>
#include <deque>
#include <memory>
#include <mutex>
#include <vector>

namespace output {
constexpr size_t rate = 22050;

struct Device {
    WAVEFORMATEX format{};
    std::deque<WAVEHDR*> queue;
    std::vector<WAVEHDR*> prepared;
    size_t read = 0;               // samples taken from queue.front()
    size_t played = 0;             // frames
    size_t start = 0;              // the output sample at which it opened
    std::vector<int16_t> samples;  // what it played, silence included
    std::vector<bool> written;     // false: the device had no buffer for that sample
    double plays = 0;              // the time from which on it plays
    bool open = true;
    bool paused = false;
    bool dead = false;             // it was open when the output went away: it plays no more, also after the return
};
enum Call { callOpen, callClose, callReset, callPause, callRestart, callPrepare, callUnprepare, callWrite, callPosition, calls };

inline std::recursive_mutex mutex; // the helper thread calls too
inline std::vector<std::unique_ptr<Device>> devices;
inline std::vector<int32_t> mix; // every open device's sum, one entry per sample at `rate`
inline std::array<MMRESULT, calls> fails{}; // what a call returns instead of doing its work
inline std::array<size_t, calls> called{};
inline Device* gone = nullptr;   // pause and restart of this one fail
inline double time = 0;          // milliseconds
inline std::atomic<DWORD> openTakes{0}, resetTakes{0}; // real milliseconds that a call takes
inline std::atomic<unsigned> opening{0}; // calls of open that have begun
inline double startTakes = 0;    // milliseconds from a device's opening to the first sample that it plays

inline Device& of(HWAVEOUT handle) { return *reinterpret_cast<Device*>(handle); }
inline MMRESULT enter(Call call)
{
    ++called[call];
    return fails[call];
}

inline MMRESULT WINAPI open(HWAVEOUT* handle, UINT, const WAVEFORMATEX* format, DWORD_PTR, DWORD_PTR, DWORD)
{
    ++opening;
    if (const DWORD takes = openTakes) Sleep(takes);
    const std::lock_guard<std::recursive_mutex> lock(mutex);
    if (const auto failed = enter(callOpen)) return failed;
    if (format->wFormatTag != WAVE_FORMAT_PCM || format->wBitsPerSample != 16) return WAVERR_BADFORMAT;
    devices.push_back(std::make_unique<Device>());
    devices.back()->format = *format;
    devices.back()->start = mix.size();
    devices.back()->plays = time + startTakes;
    *handle = reinterpret_cast<HWAVEOUT>(devices.back().get());
    return MMSYSERR_NOERROR;
}
inline MMRESULT WINAPI reset(HWAVEOUT handle)
{
    if (const DWORD takes = resetTakes) Sleep(takes);
    const std::lock_guard<std::recursive_mutex> lock(mutex);
    if (const auto failed = enter(callReset)) return failed;
    for (auto* header : of(handle).queue) header->dwFlags = (header->dwFlags & ~WHDR_INQUEUE) | WHDR_DONE;
    of(handle).queue.clear();
    of(handle).read = 0;
    return MMSYSERR_NOERROR;
}
inline MMRESULT WINAPI pause(HWAVEOUT handle)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex);
    if (const auto failed = enter(callPause)) return failed;
    if (&of(handle) == gone || of(handle).dead) return MMSYSERR_NODRIVER;
    of(handle).paused = true;
    return MMSYSERR_NOERROR;
}
inline MMRESULT WINAPI restart(HWAVEOUT handle)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex);
    if (const auto failed = enter(callRestart)) return failed;
    if (&of(handle) == gone || of(handle).dead) return MMSYSERR_NODRIVER;
    of(handle).paused = false;
    return MMSYSERR_NOERROR;
}
inline MMRESULT WINAPI close(HWAVEOUT handle)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex);
    if (const auto failed = enter(callClose)) {
        if (failed == MMSYSERR_INVALHANDLE) { // the driver has forgotten the device
            of(handle).open = false;
            of(handle).prepared.clear();
        }
        return failed;
    }
    if (!of(handle).open) return MMSYSERR_INVALHANDLE;
    if (!of(handle).queue.empty()) return WAVERR_STILLPLAYING;
    of(handle).open = false;
    return MMSYSERR_NOERROR;
}
inline MMRESULT WINAPI prepare(HWAVEOUT handle, WAVEHDR* header, UINT)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex);
    if (const auto failed = enter(callPrepare)) return failed;
    header->dwFlags = WHDR_PREPARED;
    of(handle).prepared.push_back(header);
    return MMSYSERR_NOERROR;
}
inline MMRESULT WINAPI unprepare(HWAVEOUT handle, WAVEHDR* header, UINT)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex);
    if (const auto failed = enter(callUnprepare)) return failed;
    auto& device = of(handle);
    if (std::find(device.queue.begin(), device.queue.end(), header) != device.queue.end()) return WAVERR_STILLPLAYING;
    header->dwFlags &= ~WHDR_PREPARED;
    device.prepared.erase(std::remove(device.prepared.begin(), device.prepared.end(), header), device.prepared.end());
    return MMSYSERR_NOERROR;
}
inline MMRESULT WINAPI write(HWAVEOUT handle, WAVEHDR* header, UINT)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex);
    if (const auto failed = enter(callWrite)) return failed;
    if (of(handle).dead) return MMSYSERR_NODRIVER;
    if (!of(handle).open || !(header->dwFlags & WHDR_PREPARED)) return WAVERR_UNPREPARED;
    header->dwFlags = (header->dwFlags & ~WHDR_DONE) | WHDR_INQUEUE;
    of(handle).queue.push_back(header);
    return MMSYSERR_NOERROR;
}
inline MMRESULT WINAPI position(HWAVEOUT handle, MMTIME* time, UINT)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex);
    if (const auto failed = enter(callPosition)) return failed;
    if (of(handle).dead) return MMSYSERR_NODRIVER;
    time->wType = TIME_SAMPLES;
    time->u.sample = DWORD(of(handle).played);
    return MMSYSERR_NOERROR;
}
inline long long milliseconds() { return static_cast<long long>(time); }

// `count` samples at `rate` of every device.
inline void play(size_t count)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex);
    const size_t first = mix.size();
    mix.resize(first + count);
    for (const auto& device : devices) {
        if (!device->open || device->paused || device->dead || time < device->plays) continue; // a paused player keeps its place
        const bool mixed = device->format.nSamplesPerSec == rate && device->format.nChannels == 1;
        const size_t channels = device->format.nChannels;
        const size_t due = (first + count) * device->format.nSamplesPerSec / rate - first * device->format.nSamplesPerSec / rate;
        // In pieces of a buffer: this is most of the tests' time in a Debug build.
        for (size_t i = 0; i < due * channels;) {
            const size_t left = due * channels - i;
            if (device->queue.empty()) {
                device->samples.resize(device->samples.size() + left);
                device->written.insert(device->written.end(), left, false);
                break;
            }
            auto* header = device->queue.front();
            const auto* from = reinterpret_cast<const int16_t*>(header->lpData) + device->read;
            const size_t size = header->dwBufferLength / sizeof(int16_t), some = std::min(left, size - device->read);
            device->samples.insert(device->samples.end(), from, from + some);
            device->written.insert(device->written.end(), some, true);
            if (mixed)
                for (int32_t *to = mix.data() + first + i, *end = to + some; to != end;) *to++ += *from++;
            device->read += some;
            device->played += some / channels;
            i += some;
            if (device->read < size) continue;
            header->dwFlags = (header->dwFlags & ~WHDR_INQUEUE) | WHDR_DONE;
            device->queue.pop_front();
            device->read = 0;
        }
    }
}

// The output goes away: `results` for the calls, and the open devices play no more. `flush`: they give all buffers back.
inline void unplug(const std::array<MMRESULT, calls>& results, bool flush = false)
{
    const std::lock_guard<std::recursive_mutex> lock(mutex);
    fails = results;
    for (const auto& device : devices) {
        device->dead |= device->open;
        if (!device->open || !flush) continue;
        for (auto* header : device->queue) header->dwFlags = (header->dwFlags & ~WHDR_INQUEUE) | WHDR_DONE;
        device->queue.clear();
        device->read = 0;
    }
}
inline void unplug(MMRESULT result)
{
    std::array<MMRESULT, calls> results;
    results.fill(result);
    unplug(results);
}
inline void plug()
{
    const std::lock_guard<std::recursive_mutex> lock(mutex);
    fails = {};
}
// Devices that are open, and headers that are prepared.
inline size_t held()
{
    const std::lock_guard<std::recursive_mutex> lock(mutex);
    size_t count = 0;
    for (const auto& device : devices) count += device->open + device->prepared.size();
    return count;
}

inline void install(bool thread = false)
{
    waveOutCalls() = {open, close, reset, pause, restart, prepare, unprepare, write, position, milliseconds, thread};
}
}
