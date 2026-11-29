// OG-165: the SoundManager radio (RadioStationController, _getRadioTrack,
// playRadio/stopRadio/changeRadioStation/last/next, the radio branch of
// update, pause/resume, cutscenes, the iPod/playlist calls) and the Vehicle
// radio methods against executed retail ARM code
// (port/build/reviews/OG-165/og165_oracle.py -> retail_radio_original.inc).
// With `--assets <dir>` the retail RadioStation.gmap/RadioAds.array must load
// to the catalog the original constructor read.
#include "filesystem.h"
#include "retail_audio.h"
#include "retail_radio.h"
#include "retail_randomizer.h"

#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

#include "retail_radio_original.inc"

namespace {
namespace R = radio_original;

void check(bool ok, const std::string& what)
{
    if (!ok) throw std::runtime_error(what);
}

uint32_t bits(float value)
{
    uint32_t out;
    std::memcpy(&out, &value, sizeof out);
    return out;
}

enum Call : uint32_t { callPlayBig = 1, callStopBig = 2, callStopAll = 3, callVolumeBig = 4, callHudHide = 7, callHudShow = 8, callUpdateCarSounds = 9 };
struct Row {
    uint32_t kind, id, value, flag;
    bool operator==(const Row& other) const
    {
        return kind == other.kind && id == other.id && value == other.value && flag == other.flag;
    }
};

// jni_GLMediaPlayer.c as the oracle captures it: playBig marks the id
// playing, stopBig/stopAll clear it, a scripted track end clears the radio
// track (GLMediaPlayer.isMediaPlaying: now - beginPlay >= durationPlay).
struct Media final : RetailMediaBackend {
    std::vector<Row>* log;
    std::set<int> live;
    mutable int queries = 0;
    explicit Media(std::vector<Row>* log) : log(log) {}
    void playBig(unsigned id, float volume, bool loop) override
    {
        log->push_back({callPlayBig, id, bits(volume), loop});
        live.insert(static_cast<int>(id));
    }
    void setVolumeBig(unsigned id, float volume) override { log->push_back({callVolumeBig, id, bits(volume), 0}); }
    void stopBig(unsigned id) override
    {
        log->push_back({callStopBig, id, 0, 0});
        live.erase(static_cast<int>(id));
    }
    void stopAll() override
    {
        log->push_back({callStopAll, 0, 0, 0});
        live.clear();
    }
    void setPitch(unsigned, float) override { throw std::logic_error("The Android radio has no pitch."); }
    bool mediaPlaying(int id) const override
    {
        ++queries;
        return live.count(id) != 0;
    }
    bool playing(unsigned id) const override { return live.count(static_cast<int>(id)) != 0; }
    float volume(unsigned) const override { return 0; }
    void pump() override {}
};

struct VehicleHost final : RetailVehicleRadioHost {
    std::vector<Row>* log;
    RetailVehicleRadio* vehicle = nullptr;
    bool cinematic = false;
    explicit VehicleHost(std::vector<Row>* log) : log(log) {}
    void hudHide() override { log->push_back({callHudHide, 0, 0, 0}); }
    void hudShow() override { log->push_back({callHudShow, 0, 0, 0}); }
    bool inCinematic() override { return cinematic; }
    void updateCarSounds() override
    {
        log->push_back({callUpdateCarSounds, static_cast<uint32_t>(vehicle->carSoundMode), 0, 0});
    }
};

std::vector<std::string> resourceNames()
{
    // Names that SoundManager::SoundManager classifies to the executed types.
    std::vector<std::string> names;
    for (const auto type : R::soundTypes) {
        if (type == 0x440002) names.push_back("m_radio_wav");
        else if (type == 0x40002) names.push_back("sfx_wav");
        else throw std::logic_error("Unexpected retail sound type.");
    }
    return names;
}

RadioCatalog fixtureCatalog()
{
    RadioCatalog catalog;
    size_t at = 0;
    const auto word = [&] { return R::catalog[at++]; };
    const auto list = [&] {
        std::vector<uint32_t> ids(static_cast<size_t>(word()));
        for (auto& id : ids) id = static_cast<uint32_t>(word());
        return ids;
    };
    const auto stations = word();
    for (int32_t i = 0; i < stations; ++i) {
        auto jingles = list();
        auto songs = list();
        catalog.stations.push_back({std::move(jingles), std::move(songs), static_cast<uint32_t>(word())});
    }
    catalog.ads = list();
    check(at == std::size(R::catalog), "catalog fixture length");
    return catalog;
}

std::vector<int32_t> snapshot(const RetailAudio& audio, const RetailIrrlichtRandomizer& random, const RetailVehicleRadio& vehicle)
{
    const auto& schedule = audio.radioSchedule();
    const auto& radio = *audio.radioStations();
    std::vector<int32_t> out{audio.radioTrackId(), audio.radioStationIndex(), static_cast<int32_t>(audio.managerFlags()),
                             schedule.frequenciesRemaining()};
    for (const auto value : schedule.trackFrequencies()) out.push_back(value);
    out.push_back(schedule.previousJingle());
    out.push_back(random.state());
    out.push_back(radio.adsRemaining());
    for (const auto id : radio.availableAds()) out.push_back(static_cast<int32_t>(id));
    for (int32_t i = 0; i < radio.stationCount(); ++i) {
        const auto& queue = radio.queue(i);
        out.push_back(queue.songsRemaining);
        for (const auto id : queue.songs) out.push_back(static_cast<int32_t>(id));
        out.push_back(queue.jinglesRemaining);
        for (const auto id : queue.jingles) out.push_back(static_cast<int32_t>(id));
    }
    out.insert(out.end(), {vehicle.enabled, vehicle.started, vehicle.savedStation, vehicle.sound119Playing, vehicle.carSoundMode});
    return out;
}

void sameState(const std::vector<int32_t>& actual, const int32_t* expected, const std::string& what)
{
    check(actual.size() == R::stateWords, what + ": state size");
    for (size_t i = 0; i < actual.size(); ++i)
        check(actual[i] == expected[i], what + ": state word " + std::to_string(i) + " is " + std::to_string(actual[i]) +
                                            ", retail " + std::to_string(expected[i]));
}

void scripted()
{
    std::vector<Row> log;
    auto backend = std::make_unique<Media>(&log);
    auto& media = *backend;
    RetailAudio audio(resourceNames(), std::move(backend));
    RetailIrrlichtRandomizer random;  // the application's irr::os::Randomizer, borrowed
    audio.attachRadio(fixtureCatalog(), random);
    RetailVehicleRadio vehicle;
    vehicle.enabled = true;   // flags344 bit 23
    vehicle.defaultStation = 2;
    VehicleHost host(&log);
    host.vehicle = &vehicle;

    for (size_t i = 0; i < 6; ++i)
        check(audio.radioSchedule().trackFrequencies()[i] == R::frequencies[i], "SoundManager ctor frequency table");
    check(audio.radioTrackId() == R::constructed[0] && audio.radioStationIndex() == R::constructed[1] &&
              audio.radioSchedule().frequencyCount() == R::constructed[2] &&
              audio.radioSchedule().frequenciesRemaining() == R::constructed[3],
          "SoundManager ctor radio words");
    sameState(snapshot(audio, random, vehicle), R::initialState, "constructed");

    size_t calls = 0, picks = 0, queries = 0;
    for (size_t n = 0; n < std::size(R::ops); ++n) {
        const auto op = R::ops[n];
        const auto& e = R::expected[n];
        const std::string what = "op " + std::to_string(n) + " (code " + std::to_string(op.code) + ")";
        log.clear();
        media.queries = 0;
        const auto before = random.state();
        int32_t ret = 0;
        char name[64] = {};
        switch (op.code) {
        case 1: audio.playRadio(op.arg); break;
        case 2: audio.stopRadio(); break;
        case 3: audio.nextRadioStation(); break;
        case 4: audio.lastRadioStation(); break;
        case 5: audio.changeRadioStation(op.arg); break;
        case 6: audio.update(static_cast<double>(op.arg)); break;
        case 7: media.live.erase(audio.radioTrackId()); break;
        case 8: audio.pauseAllSounds(); break;
        case 9: audio.resumeAllSounds(); break;
        case 10: audio.beginCutscene(); break;
        case 11: audio.endCutscene(); break;
        case 12: vehicle.onCameraEnter(audio, host); break;
        case 13: vehicle.cleanupSounds(audio, host, true); break;
        case 14:
            // CDrivingControlHandler case 8 (RetailDrivingControlHandler radioToggle).
            if (op.arg) audio.playRadio(-1);
            else audio.stopRadio();
            vehicle.enabled = op.arg != 0;
            break;
        case 15: audio.initIPod(); break;
        case 16: audio.useIPodRadio(); break;
        case 17: audio.setPlaylist(op.arg); break;
        case 18: audio.useBuiltInRadio(); break;
        case 19: ret = audio.canUseIPod(); break;
        case 20: ret = audio.iPodIsInitialized(); break;
        case 21: ret = audio.getPlaylistCount(); break;
        case 22: ret = audio.getCurPlaylist(); break;
        case 23: ret = audio.getPlaylistIndexFromString("Playlist"); break;
        case 24: audio.cleanupIPod(); break;
        case 25: ret = audio.getNumRadioStations(); break;
        case 26: audio.getPlaylistName(op.arg, name); check(!name[0], what + ": playlist name"); break;
        case 27: vehicle.sound119Playing = op.arg != 0; break;
        case 28: host.cinematic = op.arg != 0; break;
        default: throw std::logic_error("Unknown radio op.");
        }
        check(ret == e.ret, what + ": return");
        check(log.size() == e.count, what + ": " + std::to_string(log.size()) + " calls, retail " + std::to_string(e.count));
        for (size_t k = 0; k < log.size(); ++k) {
            const Row want{R::calls[4 * (e.first + k)], R::calls[4 * (e.first + k) + 1], R::calls[4 * (e.first + k) + 2],
                           R::calls[4 * (e.first + k) + 3]};
            check(log[k] == want, what + ": call " + std::to_string(k));
        }
        check(media.queries == e.queries, what + ": " + std::to_string(media.queries) + " isMediaPlaying calls, retail " +
                                              std::to_string(e.queries));
        int draws = 0;
        {
            // Count the Randomizer draws by replaying the stream from `before`.
            RetailIrrlichtRandomizer probe;
            while (probe.state() != before) probe.rand();
            while (probe.state() != random.state() && draws < 8) {
                probe.rand();
                ++draws;
            }
        }
        check(draws == e.rand, what + ": Randomizer draws");
        sameState(snapshot(audio, random, vehicle), R::states + n * R::stateWords, what);
        calls += log.size();
        picks += static_cast<size_t>(draws);
        queries += static_cast<size_t>(media.queries);
    }
    std::cout << "Radio scripted sequence: " << std::size(R::ops) << " operations, " << calls << " SoundManager/Vehicle calls, "
              << queries << " isMediaPlaying queries, " << picks << " Randomizer draws and " << std::size(R::ops) << " x "
              << R::stateWords << " state words match the original.\n";
}

struct SlotLog final : RetailSoundSlotHost {
    std::vector<int32_t> calls;
    void stop(uint32_t sound, int fadeMs) override
    {
        check(fadeMs == 0, "resumeAllSounds Stop fade");
        calls.insert(calls.end(), {static_cast<int32_t>(sound), 0x0c});
    }
    void resume(uint32_t sound) override { calls.insert(calls.end(), {static_cast<int32_t>(sound), 0x14}); }
    [[noreturn]] static void unexpected() { throw std::logic_error("resumeAllSounds reached another CSound call."); }
    void setVolume(uint32_t, float) override { unexpected(); }
    void update(uint32_t, int) override { unexpected(); }
    void destroy(uint32_t) override { unexpected(); }
    uint32_t staticSound(int) override { unexpected(); }
    uint32_t streamingSound(int) override { unexpected(); }
    void releaseStatic(uint32_t) override { unexpected(); }
    void releaseStreaming(uint32_t) override { unexpected(); }
    void playerVolume(int, float) override { unexpected(); }
};

void resumeSlots()
{
    // resumeAllSounds 0x352dc9 over populated slots (handles are the sound ids).
    RetailSoundSlots slots(std::vector<uint32_t>(std::begin(R::soundTypes), std::end(R::soundTypes)));
    const auto install = [&](int id, int channel, int status) {
        auto& slot = slots.slot(id, channel);
        slot.handle = static_cast<uint32_t>(id);
        slot.status = status;
    };
    install(4, 2, 1);
    install(22, 0, 1);
    install(23, 1, 0);
    install(46, 3, 1);
    for (const auto& pass : R::resumePasses) {
        SlotLog host;
        if (pass.flags & 2) slots.resumeAll(host, 46, (pass.flags & 256) != 0);
        check(host.calls.size() == 2 * pass.count, "resumeAllSounds slot calls");
        for (size_t i = 0; i < host.calls.size(); ++i)
            check(host.calls[i] == R::resumeCalls[2 * pass.first + i], "resumeAllSounds slot call order");
        const uint32_t after = (pass.flags & 2) ? pass.flags & ~0xc0u : pass.flags;
        check(after == pass.after, "resumeAllSounds flags");
    }
    std::cout << "resumeAllSounds slot pass: " << std::size(R::resumePasses) << " flag states match the original.\n";
}

void sharedRandomizer()
{
    // RadioPlayback (the vulkan.cpp adapter) borrows the application's Randomizer.
    std::vector<Row> log;
    RetailAudio audio(resourceNames(), std::make_unique<Media>(&log));
    auto& shared = retailApplicationRandomizer();
    shared.reset();
    RadioPlayback playback(audio, fixtureCatalog());
    shared.rand();  // another consumer (SpawnPoint) draws first
    RetailIrrlichtRandomizer expected;
    expected.rand();
    expected.rand();
    expected.rand();
    playback.start(2);
    check(shared.state() == expected.state(), "The radio did not draw from the application's Randomizer.");
    check(audio.radioOn() && audio.radioStationIndex() == 2, "RadioPlayback::start is Vehicle::onCameraEnter.");
    playback.change(1);
    check(audio.radioTrackId() == 124 && audio.radioStationIndex() == 3, "RadioPlayback::change is nextRadioStation.");
    playback.change(-1);
    check(audio.radioStationIndex() == 2, "RadioPlayback::change(-1) is lastRadioStation.");
    playback.stop();
    check(!audio.radioOn(), "RadioPlayback::stop is Vehicle::_cleanupSounds.");
    playback.start(2);
    check(audio.radioOn() && audio.radioStationIndex() == 2, "Second entry plays the saved station.");
    playback.stop();
    shared.reset();
    std::cout << "Radio draws share the application irr::os::Randomizer stream.\n";
}

void assets(const std::filesystem::path& root)
{
    ResourceFileSystem files(root);
    const auto loaded = loadRetailRadio(files);
    const auto expected = fixtureCatalog();
    check(loaded.ads == expected.ads && loaded.stations.size() == expected.stations.size(), "retail radio catalog");
    for (size_t i = 0; i < loaded.stations.size(); ++i)
        check(loaded.stations[i].jingles == expected.stations[i].jingles && loaded.stations[i].songs == expected.stations[i].songs &&
                  loaded.stations[i].identifier == expected.stations[i].identifier,
              "retail radio station " + std::to_string(i));
    std::cout << "Retail RadioStation.gmap/RadioAds.array: " << loaded.stations.size() << " stations, " << loaded.ads.size()
              << " advertisements, as the original constructor read them.\n";
}
}

int wmain(int argc, wchar_t** argv)
try {
    scripted();
    resumeSlots();
    sharedRandomizer();
    for (int i = 1; i + 1 < argc; ++i)
        if (std::wstring(argv[i]) == L"--assets") assets(argv[i + 1]);
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
