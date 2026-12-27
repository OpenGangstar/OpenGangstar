// OG-762 (AUDIO.md "A missing or lost sound device"): the game's sounds and the intro movie over an output device
// (wave_output_fake.h) that is missing, fails at each call, stands still, goes away and comes back. The sounds must end, loop
// and follow each other at the same times as with a device, and sound again where they would be.
#include "wave_output_fake.h"

#include "IFileStream.h"
#include "filesystem.h"
#include "intro_movie.h"
#include "retail_audio.h"
#include "retail_randomizer.h"
#include "retail_scene_pool.h"
#include "vorbis_audio.h"

#include <chrono>
#include <cmath>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <map>
#include <process.h>
#include <sstream>
#include <stdexcept>
#include <string>

namespace {
constexpr unsigned music = RetailAudio::mainMenuMusic, street = 101;
constexpr int frameMs = 16;

void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

std::vector<int16_t> decode(ResourceFileSystem& files, unsigned id)
{
    const std::unique_ptr<IFileStream> file(files.openResource(retailSoundPath(id).c_str()));
    VorbisStream stream(*file);
    std::vector<int16_t> samples(size_t(stream.frameCount()));
    size_t have = 0;
    while (const size_t count = stream.readFrames(samples.data() + have, samples.size() - have)) have += count;
    require(have == samples.size() && have > 0, "sound " + std::to_string(id) + " decodes whole");
    return samples;
}

// The first one-shot sound that is no music and lasts about `seconds`.
unsigned lasting(ResourceFileSystem& files, double seconds)
{
    const auto names = readRetailSoundIndex(files);
    for (unsigned id = 130; id < names.size(); ++id) {
        const std::unique_ptr<IFileStream> file(files.openResource(retailSoundPath(id).c_str()));
        if (!file || !file->size() || (retailSoundEntryType(names[id]) & RetailSoundType::music)) continue;
        if (std::abs(double(VorbisStream(*file).frameCount()) / output::rate - seconds) < seconds / 5) return id;
    }
    throw std::runtime_error("No sound of " + std::to_string(seconds) + " s.");
}

struct Log {
    Log() : before(std::cerr.rdbuf(text.rdbuf())) {}
    ~Log() { std::cerr.rdbuf(before); }
    size_t count(const std::string& what) const
    {
        const auto all = text.str();
        size_t found = 0;
        for (size_t at = all.find(what); at != std::string::npos; at = all.find(what, at + 1)) ++found;
        return found;
    }
    size_t losses() const { return count("The sound device is lost ("); }
    size_t returns() const { return count("The sound device is back."); }
    std::ostringstream text;
    std::streambuf* before;
};

struct Clock final : RetailScenePoolTimer { // the smokes' simulated media clock
    std::uint32_t getRealTime() override { return now; }
    std::uint32_t now = 0;
};

struct Session {
    explicit Session(ResourceFileSystem& files) : files(files), audio(files, &clock)
    {
        output::devices.clear();
        output::mix.clear();
        output::time = 0;
        output::called = {};
        output::startTakes = 0;
        output::plug();
        audio.setBusVolumes(1, 1);
        audio.attachRadio(loadRetailRadio(files), random);
    }
    void frame()
    {
        audio.update(double(frameMs));
        clock.now += frameMs;
        output::time += frameMs;
        const auto next = size_t(output::time * output::rate / 1000);
        output::play(next - output::mix.size());
        ++frames;
    }
    void run(double seconds)
    {
        for (const auto end = frames + int(seconds * 1000 / frameMs); frames < end;) frame();
    }
    // The device that plays `file` now is at the place `since` samples of output after its beginning, within 60 ms.
    void sounds(const std::vector<int16_t>& file, bool loop, size_t since, const std::string& what)
    {
        for (const auto& device : output::devices) {
            if (!device->open || device->dead || device->samples.size() < 3000) continue;
            const auto place = [&](size_t at) { return loop ? at % file.size() : std::min(at, file.size() - 1); };
            const size_t last = device->samples.size() - 2500, now = output::mix.size() - 2500;
            for (long long off = -1323; off <= 1323; ++off) {
                const auto from = static_cast<long long>(now - since) + off;
                if (from < 0) continue;
                size_t i = 0, loud = 0;
                for (; i < 2000 && device->samples[last + i] == file[place(size_t(from) + i)]; ++i)
                    loud += std::abs(int(device->samples[last + i])) > 50;
                if (i < 2000 || !loud) continue;
                // A new device has nothing to play until the sound's next frame.
                auto k = std::find(device->written.begin(), device->written.end(), true);
                require(std::find(k, device->written.end(), false) == device->written.end(), what + ": a gap");
                return;
            }
        }
        throw std::runtime_error(what + " does not sound at its place");
    }
    ResourceFileSystem& files;
    Clock clock;
    RetailIrrlichtRandomizer random;
    RetailAudio audio;
    int frames = 0;
};

struct Outage {
    int from = 0, to = 0; // frames
    std::function<void()> begin;
    int times = 1;        // again after as long
};

// Which sounds a fixed way of 16 seconds ends, and when.
struct Way {
    std::vector<int> radio;                 // the track of each frame
    std::map<unsigned, std::vector<bool>> playing;
};
struct Sounds {
    unsigned brief, middle, longer;
};
Way way(ResourceFileSystem& files, const Sounds& ids, const Outage* outage, const std::string& what)
{
    Way result;
    {
        Session session(files);
        auto& audio = session.audio;
        static const auto theme = decode(files, music);
        for (int i = 0; i < 1000; ++i) {
            if (outage)
                for (int time = 0; time < outage->times; ++time) {
                    const int length = outage->to - outage->from;
                    if (i == outage->from + 2 * time * length) outage->begin();
                    if (i == outage->to + 2 * time * length) output::plug();
                }
            if (i == 1) audio.play(music, true);
            if (i == 2) audio.playRadio(2);
            if (i == 3) audio.play(street, true);
            if (i == 20) audio.play(ids.middle, false);
            if (i == 60) audio.play(ids.longer, false);
            if (i == 70) audio.changeRadioStation(3); // the tuning sound, then the next track
            if (i == 160) audio.play(ids.brief, false);
            if (i == 200) audio.stop(street);
            if (i == 260) audio.play(ids.brief, false);
            if (i == 420) audio.play(ids.middle, false);
            session.frame();
            result.radio.push_back(audio.radioTrackId());
            for (const auto id : {music, street, ids.brief, ids.middle, ids.longer})
                result.playing[id].push_back(audio.playing(id));
        }
        session.sounds(theme, true, size_t(frameMs * output::rate / 1000.), what + ": the music");
    }
    require(output::held() == 0, what + ": " + std::to_string(output::held()) + " devices or buffers were not given back");
    return result;
}

void same(const Way& plain, const Way& lost, const std::string& what)
{
    require(plain.radio == lost.radio, what + ": the radio took another way");
    for (const auto& [id, frames] : plain.playing) {
        const auto& other = lost.playing.at(id);
        // Each start and end at most four frames (64 ms) away: a device's buffers last two frames.
        int apart = 0;
        for (size_t i = 0; i < frames.size(); ++i) {
            apart = frames[i] == other[i] ? 0 : apart + 1;
            require(apart <= 4, what + ": sound " + std::to_string(id) + " ends at another time, frame " + std::to_string(i) +
                                    (other[i] ? ": it still plays" : ": it is over"));
        }
    }
}

void everyFailure(ResourceFileSystem& files, const Sounds& ids)
{
    const auto plain = way(files, ids, nullptr, "without a loss");
    const std::pair<const char*, MMRESULT> results[]{
        {"NODRIVER", MMSYSERR_NODRIVER},   {"BADDEVICEID", MMSYSERR_BADDEVICEID}, {"NOMEM", MMSYSERR_NOMEM},
        {"ALLOCATED", MMSYSERR_ALLOCATED}, {"INVALHANDLE", MMSYSERR_INVALHANDLE}, {"STILLPLAYING", WAVERR_STILLPLAYING},
        {"BADFORMAT", WAVERR_BADFORMAT},   {"ERROR", MMSYSERR_ERROR},             {"INVALPARAM", MMSYSERR_INVALPARAM},
        {"UNPREPARED", WAVERR_UNPREPARED}};
    const std::pair<const char*, output::Call> calls[]{
        {"open", output::callOpen},           {"prepare", output::callPrepare}, {"write", output::callWrite},
        {"unprepare", output::callUnprepare}, {"reset", output::callReset},     {"close", output::callClose}};
    size_t runs = 0;
    // wave_output.cpp tells one result from the others: MMSYSERR_INVALHANDLE, and that only at close. So each call fails with
    // that one and with one other, and each result comes from every call at once.
    size_t other = 0;
    for (const auto& [callName, call] : calls) {
        for (const auto& [name, result] : {results[4], results[other++ % 4]}) {
            const std::string what = std::string(callName) + " " + name;
            Outage outage{100, 350, [call = call, result = result] { output::fails[call] = result; }};
            same(plain, way(files, ids, &outage, what), what);
            ++runs;
        }
    }
    for (const auto& [name, result] : results) {
        const std::string what = std::string("every call ") + name;
        for (const int from : {0, 100}) { // no device at the start, and lost while playing
            if (!from && result != MMSYSERR_NODRIVER && result != MMSYSERR_INVALHANDLE) continue;
            const Log log;
            Outage outage{from, 350, [result = result] { output::unplug(result); }};
            same(plain, way(files, ids, &outage, what), what);
            require(log.losses() == 1 && log.returns() == 1, what + ": not one line for the loss and one for the return:\n" + log.text.str());
            ++runs;
        }
    }
    for (const bool flush : {false, true}) {
        // The devices stand still, and calls fail only when one is made; and they give every buffer back at once.
        const std::string what = flush ? "flushed buffers" : "a device that stands still";
        Outage outage{100, 350, [flush] {
                          std::array<MMRESULT, output::calls> fails{};
                          if (flush) fails.fill(MMSYSERR_NODRIVER);
                          output::unplug(fails, flush);
                      }};
        same(plain, way(files, ids, &outage, what), what);
        ++runs;
    }
    {
        // One device stands still and no call ever fails: found after a second, and the music is at its place again.
        Session session(files);
        const auto theme = decode(files, music);
        session.audio.play(music, true);
        session.run(1);
        while (output::devices.back()->queue.size() < 8) session.frame();
        output::devices.back()->dead = true;
        session.run(3);
        session.sounds(theme, true, 0, "a silent standstill: the music");
        require(!output::devices.front()->open, "the device that stood still is open");
        ++runs;
    }
    {
        // Not a loss: a computer that slept for an hour, and a device that needs three seconds before it plays, also after a
        // loss and beside others.
        const Log log;
        Session session(files);
        const auto theme = decode(files, music);
        session.audio.play(music, true);
        session.run(1);
        output::time += 3600 * 1000;
        output::mix.resize(size_t(output::time * output::rate / 1000));
        session.clock.now += 3600 * 1000;
        session.audio.update(double(frameMs));
        session.run(1);
        require(output::devices.size() == 1 && !log.losses(), "an hour of sleep is a lost device");
        for (const unsigned id : {street, 100u, ids.longer}) session.audio.play(id, id != ids.longer);
        session.run(0.5);
        output::unplug(MMSYSERR_NODRIVER);
        session.run(1);
        output::plug();
        output::startTakes = 3000;
        const auto before = output::devices.size();
        session.run(10);
        require(output::devices.size() == before + 4 && log.losses() == 1 && log.returns() == 1,
                "a device that is slow to start: " + std::to_string(output::devices.size() - before) + " opened\n" + log.text.str());
        for (const auto& device : output::devices)
            require(!device->open || !device->samples.empty(), "a device that is slow to start plays nothing");
        // One that never plays is lost all the same.
        output::startTakes = 1e12;
        session.audio.play(ids.brief, false);
        session.run(3);
        require(log.losses() == 1, "a device that is slow to start is lost");
        output::startTakes = 0;
        session.run(4);
        require(log.losses() == 2 && log.returns() == 2 && !session.audio.playing(ids.brief), "a device that never plays is not lost");
        ++runs;
    }
    {
        const Log log;
        Outage outage{40, 120, [] { output::unplug(MMSYSERR_NODRIVER); }, 5};
        same(plain, way(files, ids, &outage, "five losses"), "five losses");
        require(log.losses() == 5 && log.returns() == 5, "five losses: their lines:\n" + log.text.str());
        ++runs;
    }
    std::cout << runs << " ways with a failing device: the same times, the music at its place, nothing left open.\n";
}

void longLoss(ResourceFileSystem& files, const Sounds& ids)
{
    const auto theme = decode(files, music), spoken = decode(files, ids.longer);
    {
        Session session(files);
        auto& audio = session.audio;
        audio.play(music, true);
        session.run(1);
        output::unplug(MMSYSERR_NODRIVER);
        session.run(1);
        const auto before = output::called[output::callOpen];
        const auto started = std::chrono::steady_clock::now();
        session.run(600);
        const auto took = std::chrono::duration<double>(std::chrono::steady_clock::now() - started).count();
        const auto tries = output::called[output::callOpen] - before;
        require(tries > 500 && tries <= 600, "ten minutes without a device: " + std::to_string(tries) + " tries to open one");
        audio.play(ids.longer, false);
        const auto spokenAt = output::mix.size();
        session.run(0.5);
        output::plug();
        session.run(1.6);
        session.sounds(theme, true, 0, "The music after ten minutes");
        session.sounds(spoken, false, spokenAt, "A sound that began without a device");
        // The mix starts where the sounds are: nothing was kept to play it now.
        std::cout << "Ten minutes without a device: " << tries << " tries, " << took << " s of work for 37,500 frames.\n";
    }
    require(output::held() == 0, "the long loss left a device open");

    // Ten seconds without the focus are no time of a sound, with a device and without.
    for (const bool lost : {false, true}) {
        Session session(files);
        session.audio.play(ids.longer, false);
        if (lost) output::unplug(MMSYSERR_NODRIVER);
        session.run(1);
        session.audio.suspendOutput();
        session.clock.now += 10000;
        output::time += 10000;
        output::mix.resize(size_t(output::time * output::rate / 1000));
        session.audio.continueOutput();
        while (session.audio.playing(ids.longer)) session.frame();
        const double seconds = session.frames * frameMs / 1000., whole = double(spoken.size()) / output::rate;
        require(std::abs(seconds - whole) < 0.1, "a sound of " + std::to_string(whole) + " s took " + std::to_string(seconds) +
                                                     " s beside a pause");
    }

    // The port's pitch holds without a device too.
    int plain = 0;
    for (const bool lost : {false, true}) {
        Session session(files);
        session.audio.play(ids.longer, false, 1, 2);
        session.run(0.5);
        if (lost) output::unplug(MMSYSERR_NODRIVER);
        while (session.audio.playing(ids.longer)) session.frame();
        if (!lost) plain = session.frames;
        require(std::abs(session.frames - plain) <= 4 && plain * frameMs < 3500, "a sound of twice the pitch ends at another time");
    }
}

// Real faults stay errors, with a device and without.
void faults(ResourceFileSystem& files, const std::filesystem::path& folder)
{
    const auto refused = [&](const std::function<void()>& call, const std::string& what) {
        try {
            call();
        } catch (const WaveDeviceError&) {
            throw std::runtime_error(what + " counts as a lost device");
        } catch (const std::exception&) {
            return;
        }
        throw std::runtime_error(what + " is no error");
    };
    {
        // A wrong call of the port is found before Windows gets it.
        const WAVEFORMATEX good{WAVE_FORMAT_PCM, 1, 22050, 44100, 2, 16, 0};
        output::plug();
        output::devices.clear();
        WaveOutputs outputs;
        const auto calls = output::called;
        for (int field = 0; field < 7; ++field) {
            auto wrong = good;
            if (field == 0) wrong.wFormatTag = 3;
            if (field == 1) wrong.nChannels = 0;
            if (field == 2) wrong.nSamplesPerSec = 0;
            if (field == 3) wrong.nAvgBytesPerSec = 22050;
            if (field == 4) wrong.nBlockAlign = 4;
            if (field == 5) wrong.wBitsPerSample = 0;
            if (field == 6) wrong.cbSize = 22;
            refused([&] { outputs.open(wrong); }, "a wrong format");
        }
        require(output::called == calls && !outputs.lost(), "a wrong format reached the device");
        auto device = outputs.open(good);
        require(device != nullptr, "a right format gets no device");
        refused([&] { device->queue({}, 0); }, "an empty buffer");
        // The device that was asked for a sound which has ended does not fit the next one.
        const Log log;
        outputs.lose(std::move(device), WaveDeviceError("test"));
        auto stereo = good;
        stereo.nChannels = 2, stereo.nBlockAlign = 4, stereo.nAvgBytesPerSec *= 2;
        output::time += 1100;
        require(!outputs.poll(&good) && !outputs.poll(&stereo), "a device of another format");
        for (int i = 0; i < 3 && !device; ++i) device = outputs.poll(&stereo);
        require(device && output::devices.back()->format.nChannels == 2, "no device of the format that is wanted");
        outputs.returned();
        outputs.discard(std::move(device));
    }
    require(output::held() == 0, "the wrong calls left a device");
    {
        const std::unique_ptr<IFileStream> index(files.openResource("Res.array"));
        std::vector<char> bytes(size_t(index->size()));
        index->read(reinterpret_cast<unsigned char*>(bytes.data()), bytes.size());
        std::ofstream(folder / "Res.array", std::ios::binary).write(bytes.data(), std::streamsize(bytes.size()));
        std::ofstream(folder / retailSoundPath(music), std::ios::binary) << "no Vorbis stream";
    }
    ResourceFileSystem damaged(folder);
    Clock clock;
    for (const bool lost : {false, true}) {
        if (lost) output::unplug(MMSYSERR_NODRIVER);
        RetailAudio audio(damaged, &clock);
        refused([&] { audio.play(music, true); }, "a damaged file");
        refused([&] { audio.play(street, true); }, "a missing file");
        output::plug();
    }
}

double realMs(const std::function<void()>& call)
{
    const auto before = std::chrono::steady_clock::now();
    call();
    return std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - before).count();
}

bool within(double seconds, const std::function<bool()>& done)
{
    const auto end = std::chrono::steady_clock::now() + std::chrono::duration<double>(seconds);
    while (!done()) {
        if (std::chrono::steady_clock::now() > end) return false;
        Sleep(5);
    }
    return true;
}

// The helper thread, with devices that take long to open, to refuse and to stop, or hang.
void thread(ResourceFileSystem& files)
{
    // The longest wait that WaveOutputs allows itself, and room for a busy computer.
    constexpr double patience = double(WaveOutputs::patienceMs) + 250;
    const auto open = [] {
        const std::lock_guard<std::recursive_mutex> lock(output::mutex);
        return std::count_if(output::devices.begin(), output::devices.end(),
                             [](const auto& device) { return device->open && !device->dead; });
    };
    const auto ended = [&](const std::string& what) {
        require(within(20, [] { return waveOutHelpers() == 0; }), what + ": the helper thread does not end");
        require(output::held() == 0, what + ": the helper thread left a device or a buffer");
    };
    output::install(true);
    {
        const Log log;
        auto session = std::make_unique<Session>(files);
        auto& audio = session->audio;
        for (const unsigned id : {music, street, 100u}) audio.play(id, true);
        require(open() == 3 && !log.losses(), "the helper thread gives no device at once");
        session->run(0.5);
        output::openTakes = 300;
        output::resetTakes = 300;
        output::unplug(MMSYSERR_NODRIVER);
        double longest = 0;
        const auto frames = [&](double seconds, const std::function<bool()>& done) {
            within(seconds, [&] {
                longest = std::max(longest, realMs([&] { session->frame(); }));
                return done();
            });
        };
        const auto tried = output::called[output::callOpen];
        frames(20, [&] { return output::called[output::callOpen] > tried + 2; });
        require(output::called[output::callOpen] > tried + 2, "the helper thread does not try to open a device");
        output::resetTakes = 0;
        output::plug();
        frames(20, [&] { return open() == 3; });
        require(open() == 3, "the helper thread gave no devices back");
        require(longest < 150, "a frame waited " + std::to_string(longest) + " ms for a device");
        frames(0.3, [] { return false; });
        require(log.returns() == 1, "the return has no line");

        // A stop that hangs holds up no frame.
        output::resetTakes = 1500;
        const double stopped = realMs([&] { audio.stop(100); });
        require(stopped < 150, "a sound's end waited " + std::to_string(stopped) + " ms for its device");
        output::resetTakes = 0;
        require(within(20, [&] { return open() == 2; }), "the stopped sound's device stays open");
        // Nor does a device that hangs while it opens for a new sound, for long. It is taken when it is there.
        output::openTakes = 2500;
        const unsigned asked = output::opening;
        const double played = realMs([&] { audio.play(100, true); });
        require(played > 400 && played < patience && audio.playing(100) && log.losses() == 2,
                "a new sound waited " + std::to_string(played) + " ms for its device");
        output::openTakes = 0;
        frames(10, [&] { return log.returns() == 2; });
        frames(0.2, [] { return false; });
        require(output::opening == asked + 1, "the device that was slow to open was asked for again");
        require(open() == 3 && log.returns() == 2, "the device that was slow to open is not used");
        // And the end while a device is being opened.
        output::openTakes = 3000;
        output::unplug(MMSYSERR_NODRIVER);
        const unsigned before = output::opening;
        frames(20, [&] { return output::opening > before; });
        require(output::opening > before && log.losses() == 3, "no device is opened after the third loss");
        output::plug();
        const double end = realMs([&] { session.reset(); });
        require(end > 100 && end < patience, "the end took " + std::to_string(end) + " ms while a device opens");
        std::cout << "The helper thread: the longest frame took " << longest << " ms, the end " << end << " ms.\n";
        output::openTakes = 0;
        ended("the end while a device opens");
    }
    {
        // Losses, returns, ends of sounds and of owners at any time.
        const Log log;
        unsigned seed = 762;
        const auto random = [&](unsigned below) { return (seed = seed * 214013 + 2531011) / 65536 % below; };
        for (int owner = 0; owner < 12; ++owner) {
            Session session(files);
            output::openTakes = random(4);
            output::resetTakes = random(3);
            for (int i = 0; i < 60; ++i) {
                const unsigned id = 100 + random(6);
                switch (random(8)) {
                case 0: output::unplug(random(2) ? MMSYSERR_NODRIVER : MMSYSERR_INVALHANDLE); break;
                case 1: output::plug(); break;
                case 2: session.audio.stop(id); break;
                case 3: session.audio.suspendOutput(); break;
                case 4: session.audio.continueOutput(); break;
                case 5: output::time += 300; break;
                default: session.audio.play(id, random(2) != 0); break;
                }
                session.frame();
                if (!random(4)) Sleep(1);
            }
            output::plug();
        }
        output::openTakes = 0;
        output::resetTakes = 0;
        ended("the stress");
    }
    output::install();
    const Log log; // the next owner of a device says that it is back
    {
        WaveOutputs lost;
        lost.lose(nullptr, WaveDeviceError("test"));
    }
    Session(files).audio.play(music, true);
    require(log.returns() == 1 && log.losses() <= 1, "a loss that its owner did not outlive has no end:\n" + log.text.str());
}

// The movie's clock and sound with a loss, a pause in it and the return.
void movie(const std::filesystem::path& path)
{
    for (const int mode : {0, 1, 2}) { // a device all the time, lost while playing, none at the start
        output::devices.clear();
        output::mix.clear();
        output::time = 0;
        output::plug();
        {
            const Log log;
            IntroMovie intro(path);
            if (mode == 2) output::unplug(MMSYSERR_BADDEVICEID);
            intro.startAudio();
            double expected = 0;
            const auto frame = [&](bool paused = false) {
                output::time += frameMs;
                output::play(size_t(output::time * output::rate / 1000) - output::mix.size());
                if (paused) return;
                expected += frameMs;
                const auto position = intro.audioPositionMs();
                require(position && std::abs(*position - expected) < 70,
                        "the movie's clock is at " + std::to_string(position.value_or(-1)) + " ms, not " + std::to_string(expected));
            };
            for (int i = 0; i < 60; ++i) frame();
            if (mode == 1) output::unplug(MMSYSERR_NODRIVER);
            for (int i = 0; i < 100; ++i) frame();
            intro.pauseAudio();
            for (int i = 0; i < 200; ++i) frame(true);
            intro.resumeAudio();
            for (int i = 0; i < 30; ++i) frame();
            output::plug();
            for (int i = 0; i < 150; ++i) frame();
            const auto& last = *output::devices.back();
            require(last.open && !last.dead && last.samples.size() > last.format.nSamplesPerSec / 2, "the movie has no sound");
            require(output::devices.size() == (mode == 1 ? 2u : 1u), "the movie opened too many devices");
            require(log.losses() == (mode ? 1u : 0u) && log.returns() == log.losses(), "the movie's lines:\n" + log.text.str());
        }
        require(output::held() == 0, "the movie left a device open");
    }
    std::cout << "The intro movie keeps its clock and has its sound again.\n";
}
}

int wmain(int argc, wchar_t** argv)
{
    const auto folder = std::filesystem::temp_directory_path() / ("opengangstar_sound_loss_" + std::to_string(_getpid()));
    int result = 1;
    try {
        if (argc != 2) throw std::runtime_error("sound_device_loss_test <extracted game data>");
        std::filesystem::create_directories(folder);
        output::install();
        ResourceFileSystem files(argv[1]);
        const Sounds ids{lasting(files, 0.6), lasting(files, 2), lasting(files, 5)};
        everyFailure(files, ids);
        longLoss(files, ids);
        faults(files, folder);
        thread(files);
        movie(std::filesystem::path(argv[1]) / "intro.mp4");
        std::cout << "Sound device loss checks passed.\n";
        result = 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << '\n';
    }
    std::error_code ignored;
    std::filesystem::remove_all(folder, ignored);
    return result;
}
