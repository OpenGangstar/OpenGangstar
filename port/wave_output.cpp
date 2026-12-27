#include "wave_output.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>

namespace {
long long steadyMilliseconds()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
        std::chrono::steady_clock::now().time_since_epoch()).count();
}

const WaveOutCalls windowsCalls{waveOutOpen,          waveOutClose,           waveOutReset, waveOutPause,       waveOutRestart,
                                waveOutPrepareHeader, waveOutUnprepareHeader, waveOutWrite, waveOutGetPosition, steadyMilliseconds};

// ---------------------------------------------------------------- OPENGANGSTAR_AUDIO_FAULTS

enum class Call { open, close, reset, pause, restart, prepare, unprepare, write, position, all };
struct Fault {
    Call call = Call::all;
    unsigned long first = 0, count = 1;
    MMRESULT result = MMSYSERR_ERROR;
};
auto& faults = *new std::vector<Fault>; // a helper thread may read it while the program ends
std::atomic<unsigned long> frame{0};

std::vector<Fault> readFaults(const std::string& text)
{
    constexpr std::pair<std::string_view, Call> calls[]{
        {"open", Call::open},       {"close", Call::close},         {"reset", Call::reset}, {"pause", Call::pause},
        {"restart", Call::restart}, {"prepare", Call::prepare},     {"write", Call::write}, {"unprepare", Call::unprepare},
        {"position", Call::position}, {"all", Call::all}};
    constexpr std::pair<std::string_view, MMRESULT> results[]{
        {"error", MMSYSERR_ERROR},         {"badDeviceId", MMSYSERR_BADDEVICEID}, {"allocated", MMSYSERR_ALLOCATED},
        {"invalHandle", MMSYSERR_INVALHANDLE}, {"noDriver", MMSYSERR_NODRIVER},   {"noMem", MMSYSERR_NOMEM},
        {"badFormat", WAVERR_BADFORMAT},   {"stillPlaying", WAVERR_STILLPLAYING}};
    std::vector<Fault> read;
    for (size_t start = 0; start < text.size();) {
        const auto end = std::min(text.find(',', start), text.size());
        const auto entry = text.substr(start, end - start);
        start = end + 1;
        const auto fail = [&] { throw std::runtime_error("OPENGANGSTAR_AUDIO_FAULTS: cannot read \"" + entry + "\"."); };
        const auto number = [&](const std::string& digits) {
            if (digits.empty() || digits.size() > 9 || digits.find_first_not_of("0123456789") != std::string::npos) fail();
            return std::stoul(digits);
        };
        const auto first = entry.find(':'), second = entry.find(':', first == std::string::npos ? first : first + 1);
        if (second == std::string::npos) fail();
        const auto star = entry.find('*', second);
        const auto called = entry.substr(0, first);
        const auto named = entry.substr(second + 1, star == std::string::npos ? star : star - second - 1);
        const auto call = std::find_if(std::begin(calls), std::end(calls), [&](const auto& c) { return c.first == called; });
        const auto result =
            std::find_if(std::begin(results), std::end(results), [&](const auto& r) { return r.first == named; });
        if (call == std::end(calls) || result == std::end(results)) fail();
        read.push_back({call->second, number(entry.substr(first + 1, second - first - 1)),
                        star == std::string::npos ? 1 : number(entry.substr(star + 1)), result->second});
    }
    return read;
}

MMRESULT fault(Call call)
{
    const auto now = frame.load();
    for (const auto& entry : faults)
        if ((entry.call == call || entry.call == Call::all) && now >= entry.first && now - entry.first < entry.count)
            return entry.result;
    return MMSYSERR_NOERROR;
}

WaveOutCalls faultyCalls()
{
    auto calls = windowsCalls;
    calls.open = [](HWAVEOUT* device, UINT id, const WAVEFORMATEX* format, DWORD_PTR callback, DWORD_PTR instance, DWORD flags) {
        const auto result = fault(Call::open);
        return result ? result : waveOutOpen(device, id, format, callback, instance, flags);
    };
    // The real device stops in any case, and a handle that the caller will forget is really closed.
    calls.reset = [](HWAVEOUT device) {
        const auto real = waveOutReset(device);
        const auto result = fault(Call::reset);
        return result ? result : real;
    };
    calls.close = [](HWAVEOUT device) {
        const auto result = fault(Call::close);
        if (result && result != MMSYSERR_INVALHANDLE) return result;
        const auto real = waveOutClose(device);
        return result ? result : real;
    };
    calls.pause = [](HWAVEOUT device) {
        const auto result = fault(Call::pause);
        return result ? result : waveOutPause(device);
    };
    calls.restart = [](HWAVEOUT device) {
        const auto result = fault(Call::restart);
        return result ? result : waveOutRestart(device);
    };
    calls.prepare = [](HWAVEOUT device, WAVEHDR* header, UINT size) {
        const auto result = fault(Call::prepare);
        return result ? result : waveOutPrepareHeader(device, header, size);
    };
    calls.unprepare = [](HWAVEOUT device, WAVEHDR* header, UINT size) {
        const auto result = fault(Call::unprepare);
        return result ? result : waveOutUnprepareHeader(device, header, size);
    };
    calls.write = [](HWAVEOUT device, WAVEHDR* header, UINT size) {
        const auto result = fault(Call::write);
        return result ? result : waveOutWrite(device, header, size);
    };
    calls.position = [](HWAVEOUT device, MMTIME* time, UINT size) {
        const auto result = fault(Call::position);
        return result ? result : waveOutGetPosition(device, time, size);
    };
    return calls;
}

// One line for a loss and one for the return, whoever of the owners finds it. Frame thread only.
bool reportedLost = false;
}

WaveOutCalls& waveOutCalls()
{
    static WaveOutCalls calls = [] {
        char* value = nullptr;
        size_t length = 0;
        if (_dupenv_s(&value, &length, "OPENGANGSTAR_AUDIO_FAULTS") != 0 || !value) return windowsCalls;
        const std::unique_ptr<char, decltype(&std::free)> text(value, std::free);
        faults = readFaults(value);
        return faults.empty() ? windowsCalls : faultyCalls();
    }();
    return calls;
}

void nextWaveOutFrame() { ++frame; }

// ---------------------------------------------------------------- one device

WaveOutput::WaveOutput(HWAVEOUT device) : device(device), seen(waveOutCalls().milliseconds()) {}

WaveOutput::~WaveOutput()
{
    if (device && !release()) abandon();
}

bool WaveOutput::collect(bool suspect)
{
    const auto now = waveOutCalls().milliseconds();
    stood += std::min(now - std::exchange(seen, now), glanceMs);
    bool played = false;
    while (!queued.empty() && (queued.front().header.dwFlags & WHDR_DONE)) {
        auto& header = queued.front().header;
        checkWaveOutput(waveOutCalls().unprepare(device, &header, sizeof header), "Release sound buffer");
        queued.pop_front();
        begun = played = true;
    }
    if (played || queued.empty()) stood = 0;
    if (stood > (!begun ? beginMs : suspect ? suspectMs : standstillMs)) throw WaveDeviceError("The sound output stands still");
    return played;
}

void WaveOutput::queue(std::vector<BYTE> bytes, double start)
{
    if (bytes.empty() || bytes.size() > MAXDWORD) throw std::logic_error("A sound buffer needs samples.");
    auto& buffer = queued.emplace_back();
    buffer.bytes = std::move(bytes);
    buffer.start = start;
    auto& header = buffer.header;
    header.lpData = reinterpret_cast<LPSTR>(buffer.bytes.data());
    header.dwBufferLength = static_cast<DWORD>(buffer.bytes.size());
    checkWaveOutput(waveOutCalls().prepare(device, &header, sizeof header), "Prepare sound buffer");
    checkWaveOutput(waveOutCalls().write(device, &header, sizeof header), "Queue sound buffer");
}

void WaveOutput::pause() { checkWaveOutput(waveOutCalls().pause(device), "Pause sound output"); }

void WaveOutput::restart()
{
    seen = waveOutCalls().milliseconds();
    stood = 0;
    begun = false;
    checkWaveOutput(waveOutCalls().restart(device), "Start sound output");
}

MMTIME WaveOutput::position()
{
    MMTIME time{};
    time.wType = TIME_SAMPLES;
    checkWaveOutput(waveOutCalls().position(device, &time, sizeof time), "Read sound position");
    return time;
}

bool WaveOutput::release()
{
    if (!device) return true;
    const auto& calls = waveOutCalls();
    calls.reset(device);
    bool prepared = false;
    for (auto& buffer : queued)
        if (buffer.header.dwFlags & WHDR_PREPARED)
            prepared |= calls.unprepare(device, &buffer.header, sizeof buffer.header) != MMSYSERR_NOERROR;
    // A closed device takes no buffer back: it is closed with some only when it keeps refusing them.
    if (prepared && ++refusals < 10) return false;
    const auto result = calls.close(device);
    if (result == MMSYSERR_NOERROR) {
        device = nullptr;
        queued.clear();
        return true;
    }
    if (result != MMSYSERR_INVALHANDLE) return false;
    abandon(); // Windows no longer knows the handle, and may give its value to another device
    return true;
}

void WaveOutput::abandon()
{
    device = nullptr;
    const bool read = std::any_of(queued.begin(), queued.end(), [](const Buffer& buffer) {
        return (buffer.header.dwFlags & WHDR_INQUEUE) && !(buffer.header.dwFlags & WHDR_DONE);
    });
    if (read) static_cast<void>(new std::deque<Buffer>(std::move(queued)));
    queued.clear();
}

// ---------------------------------------------------------------- the devices of one owner

static std::atomic<int> helpers{0};

int waveOutHelpers() { return helpers; }

bool wholePcm(const WAVEFORMATEX& format)
{
    return format.wFormatTag == WAVE_FORMAT_PCM && format.nChannels && format.nSamplesPerSec && format.wBitsPerSample &&
           format.nBlockAlign == format.nChannels * format.wBitsPerSample / 8 &&
           format.nAvgBytesPerSec == format.nSamplesPerSec * format.nBlockAlign && !format.cbSize;
}

struct WaveOutputs::Helper {
    void close(std::vector<std::unique_ptr<WaveOutput>>& outputs)
    {
        const auto given = [this](auto& output) {
            ++steps;
            return output->release();
        };
        outputs.erase(std::remove_if(outputs.begin(), outputs.end(), given), outputs.end());
    }

    // Waits for `done`, with the lock held, but no longer than patienceMs in one call of the thread.
    template <class Done> bool wait(std::unique_lock<std::mutex>& lock, const Done& done)
    {
        for (;;) {
            const auto before = steps.load();
            if (changed.wait_for(lock, std::chrono::milliseconds(patienceMs), done)) return true;
            if (steps == before) return false;
        }
    }

    // One round without the lock: the closing devices first, as they may keep the new one from opening.
    void work(std::unique_lock<std::mutex>& lock)
    {
        auto outputs = std::exchange(closing, {});
        const auto format = std::exchange(request, std::nullopt);
        lock.unlock();
        close(outputs);
        HWAVEOUT device = nullptr;
        MMRESULT result = MMSYSERR_NOERROR;
        if (format) result = waveOutCalls().open(&device, WAVE_MAPPER, &*format, 0, 0, CALLBACK_NULL);
        lock.lock();
        for (auto& output : outputs) closing.push_back(std::move(output));
        if (!format) return;
        if (result == MMSYSERR_NOERROR) opened = std::make_unique<WaveOutput>(device);
        answer = result;
        changed.notify_all();
    }

    void finish()
    {
        if (opened) closing.push_back(std::move(opened));
        for (int attempt = 0; attempt < 5 && !closing.empty(); ++attempt) {
            if (attempt) Sleep(10);
            close(closing);
        }
        for (auto& output : closing) output->abandon();
        closing.clear();
    }

    void run()
    {
        std::unique_lock<std::mutex> lock(mutex);
        const auto call = [&] { return stop || request || fresh; };
        while (!stop) {
            fresh = false;
            work(lock);
            if (closing.empty()) wake.wait(lock, call);
            else wake.wait_for(lock, std::chrono::milliseconds(retryMs), call);
        }
        lock.unlock();
        finish(); // the owner is gone: nobody else uses this any more
        lock.lock();
        ended = true;
        --helpers;
        changed.notify_all();
    }

    // With the lock held.
    static void start(const std::shared_ptr<Helper>& self)
    {
        if (!waveOutCalls().thread) return;
        if (!self->running) {
            std::thread([self] { self->run(); }).detach();
            self->running = true;
            ++helpers;
        }
        self->wake.notify_one();
    }

    static void close(const std::shared_ptr<Helper>& self, std::unique_ptr<WaveOutput> output)
    {
        const std::lock_guard<std::mutex> lock(self->mutex);
        self->closing.push_back(std::move(output));
        self->fresh = true;
        start(self);
    }

    std::mutex mutex;
    std::condition_variable wake, changed; // for the thread, and from it
    bool running = false, stop = false, ended = false;
    bool fresh = false; // a new entry in `closing`
    std::atomic<unsigned> steps{0}; // devices that `close` came to
    std::vector<std::unique_ptr<WaveOutput>> closing;
    std::optional<WAVEFORMATEX> request; // what to open
    std::optional<MMRESULT> answer;      // and what came of it, with the device in `opened`
    std::unique_ptr<WaveOutput> opened;
};

WaveOutputs::WaveOutputs() : helper(std::make_shared<Helper>()) {}

// The thread gives everything back. It is not waited for when it hangs in a call.
WaveOutputs::~WaveOutputs()
{
    std::unique_lock<std::mutex> lock(helper->mutex);
    if (!helper->running) {
        lock.unlock();
        helper->finish();
        return;
    }
    helper->stop = true;
    helper->wake.notify_one();
    helper->wait(lock, [&] { return helper->ended; });
}

std::unique_ptr<WaveOutput> WaveOutputs::open(const WAVEFORMATEX& wanted)
{
    if (!wholePcm(wanted)) throw std::logic_error("A sound output needs a whole PCM format.");
    if (isLost) return nullptr;
    format = wanted;
    std::unique_ptr<WaveOutput> output;
    try {
        std::unique_lock<std::mutex> lock(helper->mutex);
        helper->request = format;
        waiting = true;
        Helper::start(helper);
        if (!waveOutCalls().thread) helper->work(lock);
        else if (!helper->wait(lock, [&] { return helper->answer.has_value(); }))
            throw WaveDeviceError("Open sound output takes too long"); // poll gets the answer
        waiting = false;
        output = std::move(helper->opened);
        checkWaveOutput(*std::exchange(helper->answer, std::nullopt), "Open sound output");
    } catch (const WaveDeviceError& error) {
        lose(nullptr, error);
        return nullptr;
    }
    if (reportedLost) returned(); // another owner's loss, which ended since
    return output;
}

void WaveOutputs::lose(std::unique_ptr<WaveOutput> output, const WaveDeviceError& error)
{
    if (output) Helper::close(helper, std::move(output));
    nextTry = waveOutCalls().milliseconds() + retryMs;
    isLost = true;
    if (std::exchange(reportedLost, true)) return;
    std::cerr << "The sound device is lost (" << error.what() << "). The game goes on in silence until there is one.\n"
              << std::flush;
}

void WaveOutputs::discard(std::unique_ptr<WaveOutput> output)
{
    if (!output || (!waveOutCalls().thread && output->release())) return;
    Helper::close(helper, std::move(output));
}

std::unique_ptr<WaveOutput> WaveOutputs::poll(const WAVEFORMATEX* wanted)
{
    if (!isLost) return nullptr;
    std::unique_ptr<WaveOutput> output;
    {
        std::unique_lock<std::mutex> lock(helper->mutex);
        if (!waiting) {
            if (waveOutCalls().milliseconds() < nextTry) return nullptr;
            if (wanted) format = *wanted;
            helper->request = format;
            waiting = true;
            Helper::start(helper);
            if (!waveOutCalls().thread) helper->work(lock);
            return nullptr;
        }
        const auto answer = std::exchange(helper->answer, std::nullopt);
        if (!answer) return nullptr;
        waiting = false;
        if (*answer != MMSYSERR_NOERROR) nextTry = waveOutCalls().milliseconds() + retryMs;
        output = std::move(helper->opened);
    }
    // The sound that it was opened for may have ended. nextTry has passed: the next one is asked for in the next frame.
    if (output && wanted && std::memcmp(wanted, &format, sizeof format) != 0) discard(std::move(output));
    return output;
}

void WaveOutputs::returned()
{
    isLost = false;
    if (std::exchange(reportedLost, false)) std::cerr << "The sound device is back.\n" << std::flush;
}
