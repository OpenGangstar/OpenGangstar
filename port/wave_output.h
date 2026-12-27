#pragma once

#include "windows_audio.h"

#include <cstdint>
#include <deque>
#include <memory>
#include <vector>

// OG-762 (AUDIO.md "A missing or lost sound device"): the waveOut devices of the game's sounds and of the intro movie, and
// what happens when they fail. Port-only: the original's Java MediaPlayers have no such failure.

// The waveOut calls and the clock behind them. Tests put their own device here before the first use. Windows' functions by
// default, through OPENGANGSTAR_AUDIO_FAULTS when that is set.
struct WaveOutCalls {
    MMRESULT(WINAPI* open)(HWAVEOUT*, UINT, const WAVEFORMATEX*, DWORD_PTR, DWORD_PTR, DWORD);
    MMRESULT(WINAPI* close)(HWAVEOUT);
    MMRESULT(WINAPI* reset)(HWAVEOUT);
    MMRESULT(WINAPI* pause)(HWAVEOUT);
    MMRESULT(WINAPI* restart)(HWAVEOUT);
    MMRESULT(WINAPI* prepare)(HWAVEOUT, WAVEHDR*, UINT);
    MMRESULT(WINAPI* unprepare)(HWAVEOUT, WAVEHDR*, UINT);
    MMRESULT(WINAPI* write)(HWAVEOUT, WAVEHDR*, UINT);
    MMRESULT(WINAPI* position)(HWAVEOUT, MMTIME*, UINT);
    long long (*milliseconds)();  // the time in which a device plays: steady_clock
    bool thread = true;           // false: what the helper thread does runs inside the calls of WaveOutputs
};
WaveOutCalls& waveOutCalls();
// OPENGANGSTAR_AUDIO_FAULTS counts the frames (RetailMediaBackend::pump) of the game's sounds with this.
void nextWaveOutFrame();
// Helper threads that have not ended yet (tests).
int waveOutHelpers();
bool wholePcm(const WAVEFORMATEX& format); // what WaveOutputs::open takes

// One open device and the buffers it has.
class WaveOutput {
public:
    struct Buffer {
        std::vector<BYTE> bytes;
        double start = 0;  // the owner's position of its first sample
        WAVEHDR header{};
    };
    // A device that takes no buffer to its end for this long is gone, even when no call fails; sooner when others are.
    // One that has just started may need longer for its first buffer (Bluetooth). A gap between two looks counts as
    // glanceMs at most: the game may have loaded, or the computer slept.
    static constexpr long long standstillMs = 1000, suspectMs = 300, beginMs = 5000, glanceMs = 100;

    explicit WaveOutput(HWAVEOUT device);
    ~WaveOutput();
    WaveOutput(const WaveOutput&) = delete;
    WaveOutput& operator=(const WaveOutput&) = delete;

    // These throw WaveDeviceError when the device fails.
    // Drops the played buffers; whether there were any. Also finds a device that stands still.
    bool collect(bool suspect = false);
    void queue(std::vector<BYTE> bytes, double start);
    void pause();
    void restart();
    MMTIME position();
    const std::deque<Buffer>& buffers() const { return queued; }

    // Gives the buffers and the device back to Windows. False: it still holds them, and a later call may have more luck.
    bool release();
    // At the end of the program: buffers that Windows did not give back stay allocated, as it may still read them.
    void abandon();

private:
    HWAVEOUT device;
    std::deque<Buffer> queued;
    int refusals = 0;    // times that release could not unprepare a buffer
    bool begun = false;  // a buffer has ended since the start
    long long seen;      // the last look at it
    long long stood = 0; // for how long no buffer ended
};

// The devices of one owner. A helper thread opens and closes them, as both can take long when a device is going away: the
// frame waits for a new device, but not longer than patienceMs for one call. After a failure the owner plays on without a
// device, and the thread tries to open a new one about once a second.
class WaveOutputs {
public:
    static constexpr long long retryMs = 1000, patienceMs = 500;

    WaveOutputs();
    ~WaveOutputs();
    WaveOutputs(const WaveOutputs&) = delete;
    WaveOutputs& operator=(const WaveOutputs&) = delete;

    // A device for a new sound at once; none when that fails, takes too long, or the device is lost already.
    std::unique_ptr<WaveOutput> open(const WAVEFORMATEX& format);
    // `output` failed (it may be none): the device is lost from now on.
    void lose(std::unique_ptr<WaveOutput> output, const WaveDeviceError& error);
    // The end of a sound.
    void discard(std::unique_ptr<WaveOutput> output);

    bool lost() const { return isLost; }
    // Every frame while lost: a new device when there is one, at most one a frame. `wanted` is the format of a sound that
    // waits, or none.
    std::unique_ptr<WaveOutput> poll(const WAVEFORMATEX* wanted);
    // Every sound has a device again.
    void returned();

private:
    struct Helper;
    std::shared_ptr<Helper> helper; // its thread holds it too, and may outlive this object inside a call of Windows
    bool isLost = false;
    bool waiting = false; // for the helper's answer
    long long nextTry = 0;
    WAVEFORMATEX format{}; // of the last sound that asked
};
