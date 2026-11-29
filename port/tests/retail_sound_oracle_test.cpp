// OG-129: SoundManager, CarSounds and Vehicle::UpdateCarSounds parity against
// executed retail ARM results (port/build/reviews/OG-129/og129_oracle.py).
#include "retail_audio.h"

#include <algorithm>
#include <cstdint>
#include <memory>
#include <type_traits>
#include <cstring>
#include <iostream>
#include <map>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace oracle {
struct Event { const char* op; int id; int channel; uint32_t value; uint32_t value2; int flag; };
struct SlotEvent { const char* op; int id; int channel; uint32_t value; uint32_t value2; int flag; const char* label; };
struct Call { const char* label; int ret; size_t first, count; };
struct CutsceneCall { const char* label; size_t first, count; uint32_t flags; int soundsPlaying; int inCutscene; };
struct SlotCall { const char* label; int ret; size_t first, count; int extra; };
struct CtorFacts { int soundCount, resourceIdBase, radioTrack; uint32_t flags, sfx, music, effects; };
struct EngineFacts {
    const char* name;
    int maximumRpm, initialRpm, initialLoad, initialGear, gear16, gear20;
    std::vector<int> onIds; uint32_t onGain; std::vector<int> onRef, onLower, onUpper, offIds;
    uint32_t offGain; std::vector<int> offRef; int startupSound; uint32_t startupGain;
    std::vector<int> offLower, offUpper; uint32_t filterFrequency; bool filterRpm;
    int soundMinimumRpm, soundRpmRange, previousSoundRpm, onCount;
};
struct CarInput { int mode, trigger, rpm, load; uint32_t gear; float scale; int rpmA, rpmB; };
struct FadeFacts { uint32_t gain; int remaining, state; };
struct CarStep {
    CarInput in; size_t first, count; int rpm; uint32_t filtered; int onActive, offActive;
    FadeFacts onFade, offFade; int clutch;
};
struct TurboInit {
    int turboRpm, secondaryTurboRpm, turboRef, turboMax, turboMin, secMax, secMin;
    uint32_t pitchMix; int thresholds[4]; uint32_t inputCoef, feedbackCoef;
};
struct FeedParams { int mode, trigger, rpm, load; uint32_t gear; uint32_t scale; int rpmA, rpmB; };
struct FeedRow {
    const char* event; uint32_t speed; uint32_t gear; bool updated; FeedParams params;
    int mode, trigger, countdown, previousLoad, previousRpm; uint32_t previousGear;
};
}
#include "retail_sound_oracle_data.cpp"

namespace {
uint32_t bits(float value)
{
    uint32_t out;
    std::memcpy(&out, &value, 4);
    return out;
}

float real(uint32_t value)
{
    float out;
    std::memcpy(&out, &value, 4);
    return out;
}

std::string hex(uint32_t value)
{
    std::ostringstream text;
    text << std::hex << value;
    return text.str();
}

void check(bool ok, const std::string& what)
{
    if (!ok) throw std::runtime_error(what);
}

struct Row {
    std::string op;
    int id = 0, channel = 0;
    uint32_t value = 0, value2 = 0;
    int flag = 0;
    std::string label;
    std::string text() const
    {
        return op + "(" + std::to_string(id) + "," + std::to_string(channel) + "," + hex(value) + "," + hex(value2) +
            "," + std::to_string(flag) + (label.empty() ? "" : "," + label) + ")";
    }
    bool operator==(const Row& other) const
    {
        return op == other.op && id == other.id && channel == other.channel && value == other.value &&
            value2 == other.value2 && flag == other.flag && label == other.label;
    }
};

void same(const std::vector<Row>& actual, const std::vector<Row>& expected, const std::string& what)
{
    for (size_t i = 0; i < std::max(actual.size(), expected.size()); ++i) {
        const auto a = i < actual.size() ? actual[i].text() : std::string("<none>");
        const auto e = i < expected.size() ? expected[i].text() : std::string("<none>");
        if (i >= actual.size() || i >= expected.size() || !(actual[i] == expected[i]))
            throw std::runtime_error(what + ": event " + std::to_string(i) + " is " + a + ", retail " + e);
    }
}

template <class E>
std::vector<Row> rows(const E* events, size_t first, size_t count)
{
    std::vector<Row> out;
    for (size_t i = first; i < first + count; ++i) {
        Row row{events[i].op, events[i].id, events[i].channel, events[i].value, events[i].value2, events[i].flag};
        if constexpr (std::is_same_v<E, oracle::SlotEvent>) row.label = events[i].label;
        out.push_back(row);
    }
    return out;
}

// Records the jni_GLMediaPlayer.c bridge calls.
struct Recorder final : RetailMediaBackend {
    std::vector<Row>* log;
    std::map<unsigned, float> volumes;
    explicit Recorder(std::vector<Row>* log) : log(log) {}
    void playBig(unsigned id, float volume, bool loop) override
    {
        log->push_back({"playBig", static_cast<int>(id), 0, bits(volume), 0, loop});
        volumes[id] = volume;
    }
    void setVolumeBig(unsigned id, float volume) override
    {
        log->push_back({"volumeBig", static_cast<int>(id), 0, bits(volume), 0, 0});
        if (volumes.count(id)) volumes[id] = volume;
    }
    void stopBig(unsigned id) override
    {
        log->push_back({"stopBig", static_cast<int>(id), 0, 0, 0, 0});
        volumes.erase(id);
    }
    void stopAll() override { log->push_back({"stopAll"}); volumes.clear(); }
    void setPitch(unsigned id, float pitch) override { log->push_back({"pitch", static_cast<int>(id), 0, bits(pitch)}); }
    bool mediaPlaying(int) const override { return false; }
    bool playing(unsigned id) const override { return volumes.count(id) != 0; }
    float volume(unsigned id) const override { return volumes.count(id) ? volumes.at(id) : 0.f; }
    void pump() override {}
};

std::vector<std::string> names()
{
    return {oracle::resourceNames, oracle::resourceNames + oracle::resourceNameCount};
}

void soundManagerConstructor()
{
    // SoundManager::SoundManager 0x353525 over the retail Res.array.
    std::vector<Row> log;
    RetailAudio audio(names(), std::make_unique<Recorder>(&log));
    check(static_cast<int>(audio.soundSlots().size()) == oracle::ctorFacts.soundCount, "sound count");
    check(oracle::ctorFacts.resourceIdBase == 0, "retail resource id base is 0");
    for (int id = 0; id < oracle::ctorFacts.soundCount; ++id) {
        check(audio.soundType(id) == oracle::ctorTypes[id], "type of sound " + std::to_string(id));
        check(audio.soundSlots().entryChannel(id) == -1, "initial entry channel");
        for (int channel = 0; channel < 4; ++channel)
            check(!audio.soundSlots().slot(id, channel).handle, "slot starts empty");
    }
    check(bits(audio.musicVolume()) == oracle::ctorFacts.music, "music volume 0.8");
    check(bits(audio.effectsVolume()) == oracle::ctorFacts.effects, "effects volume 0.8");
    check(audio.soundSlots().allocated() == 0 && audio.soundSlots().active() == 0, "no allocated sounds");
    check(log.empty(), "constructor touched the media player");
    int music = 0, effects = 0;
    for (int id = 0; id < oracle::ctorFacts.soundCount; ++id)
        (oracle::ctorTypes[id] == 0x440002 ? music : effects) += 1;
    check(music == 53 && effects == 221, "retail category counts");
    check(retailSoundEntryType("mem_x_wav") == 0x340001 && retailSoundEntryType("m_x_swav") == 0x420002 &&
              retailSoundEntryType("sfx_raw") == 2,
          "constructor prefix and suffix rules");
    std::cout << "SoundManager constructor classified " << music << " music and " << effects << " effect sounds.\n";
}

void soundManagerCallbacks()
{
    std::vector<Row> log;
    RetailAudio audio(names(), std::make_unique<Recorder>(&log));
    auto& cb = audio.carSoundCallbacks();
    const auto& c = oracle::callbackCalls;
    size_t n = 0;
    const auto step = [&](auto&& run) {
        log.clear();
        const int ret = run();
        same(log, rows(oracle::callbackEvents, c[n].first, c[n].count), c[n].label);
        check(ret == c[n].ret || std::strncmp(c[n].label, "set", 3) == 0 || std::strncmp(c[n].label, "stop", 4) == 0,
              std::string(c[n].label) + " return");
        ++n;
    };
    step([&] { return cb.play(179, true, 80, 1.25f); });
    step([&] { return cb.play(4, false, 100, 0); });
    step([&] { cb.setVolume(179, 1, 40); return 0; });
    step([&] { cb.setVolume(179, -1, 40); return 0; });
    step([&] { cb.setPitch(179, 1, 1.5f); return 0; });
    step([&] { return static_cast<int>(cb.isSoundPlaying(179, 1)); });
    step([&] { return static_cast<int>(cb.isSoundPlaying(179, -1)); });
    step([&] { cb.stop(179, 1); return 0; });
    step([&] { cb.stop(179, -1); return 0; });
    step([&] { audio.setSfxVolume(0.5f); return 0; });
    step([&] { audio.setMusicVolume(1.5f); return 0; });
    step([&] { return cb.play(179, true, 80, 1); });
    step([&] { audio.play(4, true, 0.5f); return 1; });
    check(n == std::size(oracle::callbackCalls), "callback scenario count");
    std::cout << "SoundManager car callbacks, playEx and volume pushes matched " << n << " executed calls.\n";
}

void cutscenes()
{
    std::vector<Row> log;
    RetailAudio audio(names(), std::make_unique<Recorder>(&log));
    const auto& c = oracle::cutsceneCalls;
    size_t n = 0;
    const auto step = [&](auto&& run) {
        log.clear();
        run();
        // stop(radioTrack = -1) reaches GLMediaPlayer.stopSoundBig, which
        // returns for negative ids (if-ltz p0), so the port does not call it.
        auto expected = rows(oracle::cutsceneEvents, c[n].first, c[n].count);
        expected.erase(std::remove_if(expected.begin(), expected.end(),
                                      [](const Row& row) { return row.op == "stopBig" && row.id == -1; }),
                       expected.end());
        same(log, expected, c[n].label);
        check(audio.cutsceneActive() == ((c[n].flags & 16) != 0), std::string(c[n].label) + " flag 16");
        check(audio.cutsceneDepth() == c[n].soundsPlaying, std::string(c[n].label) + " depth");
        check(audio.inCutscene() == (c[n].inCutscene != 0), std::string(c[n].label) + " bIsInCutscene");
        ++n;
    };
    step([&] { audio.playPriority(29, true); });
    step([&] { audio.beginCutscene(); });
    step([&] { audio.endCutscene(); });
    step([&] { audio.endCutscene(); });
    step([&] { audio.endCutscene(); });
    check(n == std::size(oracle::cutsceneCalls), "cutscene scenario count");
    std::cout << "Priority audio and nested cutscene depth matched the executed SoundManager.\n";
}

struct SlotRecorder final : RetailSoundSlotHost {
    std::vector<Row> log;
    std::map<uint32_t, std::string> labels;
    uint32_t staticHandle = 0, streamingHandle = 0;
    std::string label(uint32_t handle) { return labels.count(handle) ? labels[handle] : "?"; }
    void stop(uint32_t sound, int fade) override { log.push_back({"stop", 0, 0, static_cast<uint32_t>(fade), 0, 0, label(sound)}); }
    void setVolume(uint32_t sound, float volume) override { log.push_back({"setVolume", 0, 0, bits(volume), 0, 0, label(sound)}); }
    void update(uint32_t sound, int ms) override { log.push_back({"update", 0, 0, static_cast<uint32_t>(ms), 0, 0, label(sound)}); }
    void destroy(uint32_t sound) override
    {
        // CSound::~CSound D0 receives r1 = the deleting size argument in the
        // oracle record; the port logs the retail value recorded for plain slots.
        log.push_back({"destroy", 0, 0, 0, 0, 0, label(sound)});
    }
    void resume(uint32_t sound) override { log.push_back({"resume", 0, 0, 0, 0, 0, label(sound)}); }
    uint32_t staticSound(int) override { log.push_back({"staticSound"}); return staticHandle; }
    uint32_t streamingSound(int) override { log.push_back({"streamingSound"}); return streamingHandle; }
    void releaseStatic(uint32_t sound) override { log.push_back({"releaseStatic", 0, 0, 0, 0, 0, label(sound)}); }
    void releaseStreaming(uint32_t sound) override { log.push_back({"releaseStreaming", 0, 0, 0, 0, 0, label(sound)}); }
    void playerVolume(int id, float volume) override { log.push_back({"playerVolume", id, 0, bits(volume), 0, 0, ""}); }
};

std::vector<Row> withoutDestroySize(std::vector<Row> values)
{
    for (auto& row : values)
        if (row.op == "destroy") row.value = 0;
    return values;
}

void slotTable()
{
    std::vector<uint32_t> types(oracle::ctorTypes, oracle::ctorTypes + oracle::ctorFacts.soundCount);
    RetailSoundSlots slots(types);
    SlotRecorder host;
    const auto install = [&](int id, int channel, uint32_t handle, const char* name, int status, bool ready) {
        host.labels[handle] = name;
        auto& slot = slots.slot(id, channel);
        slot.handle = handle;
        slot.status = status;
        slot.ready = ready;
    };
    // Populated cutscene passes (beginCutscene 0x3533b9 / endCutscene 0x352a55).
    install(4, 2, 0x104, "music4", 0, false);
    install(179, 0, 0x179, "sfx179", 0, false);
    install(22, 1, 0x122, "sfx22", 0, false);
    install(46, 3, 0x146, "radio46", 0, false);
    slots.setEntryChannel(46, 3);
    struct Pass { bool begin, radioOn, musicDisabled; };
    const Pass passes[] = {{true, false, false}, {false, false, false}, {true, true, false},
                           {false, true, false}, {true, true, true}, {false, true, true}};
    for (size_t i = 0; i < std::size(passes); ++i) {
        const auto& call = oracle::populatedCalls[i];
        host.log.clear();
        if (passes[i].begin) slots.muteForCutscene(host);
        else slots.restoreAfterCutscene(host, 46, passes[i].radioOn, passes[i].musicDisabled, 0.8f, 0.8f);
        auto expected = rows(oracle::populatedEvents, call.first, call.count);
        expected.erase(std::remove_if(expected.begin(), expected.end(), [](const Row& row) { return row.op == "stopBig"; }),
                       expected.end());
        same(host.log, expected, call.label);
    }
    for (int id : {4, 179, 22, 46})
        for (int channel = 0; channel < 4; ++channel) slots.slot(id, channel) = {};
    slots.setEntryChannel(46, -1);

    // _getReadySound 0x353095.
    const auto ready = [&](int id, size_t index) {
        const auto& call = oracle::readyCalls[index];
        host.log.clear();
        const int channel = slots.readySound(id, host);
        same(withoutDestroySize(host.log), withoutDestroySize(rows(oracle::readyEvents, call.first, call.count)), call.label);
        check(channel == call.ret, std::string(call.label) + " channel");
        check(slots.entryChannel(id) == call.extra, std::string(call.label) + " entry channel");
    };
    host.streamingHandle = 0;
    ready(22, 0);
    slots.setType(22, 0x300001);
    host.staticHandle = 0x5f0000;
    ready(22, 1);
    ready(22, 2);
    check(slots.slot(22, 1).handle == 0x5f0000 && slots.slot(22, 2).handle == 0x5f0000, "static sounds installed");
    for (int channel = 0; channel < 4; ++channel)
        install(23, channel, 0x230 + channel, ("busy" + std::to_string(channel)).c_str(), 0, false);
    host.labels[0x233] = "busy3";
    slots.setEntryChannel(23, 1);
    ready(23, 3);
    slots.slot(23, 3).ready = true;
    ready(23, 4);
    slots.setType(24, 0x40000);
    install(24, 0, 0x240, "plain24", 0, true);
    ready(24, 5);
    check(!slots.slot(24, 0).handle, "plain slot cleared");
    check(std::size(oracle::readyCalls) == 6, "ready scenario count");

    // Slot pass of SoundManager::update 0x353175 (16.75 ms -> 16).
    for (int id : {22, 23, 24})
        for (int channel = 0; channel < 4; ++channel) slots.slot(id, channel) = {};
    install(5, 0, 0x500, "stream5", 0, false);
    install(6, 2, 0x600, "stream6", 4, false);
    slots.setType(7, 0x300001);
    install(7, 1, 0x700, "mem7", 4, false);
    slots.setType(8, 0x40000);
    install(8, 3, 0x800, "plain8", 4, false);
    host.log.clear();
    slots.update(static_cast<int>(16.75), host);
    same(withoutDestroySize(host.log),
         withoutDestroySize(rows(oracle::updateEvents, oracle::updateCalls[0].first, oracle::updateCalls[0].count)),
         oracle::updateCalls[0].label);
    check(slots.slot(5, 0).handle && !slots.slot(6, 2).handle && !slots.slot(7, 1).handle && !slots.slot(8, 3).handle,
          "finished slots released");
    check(slots.allocated() == 1 && slots.active() == 1 && slots.playing(5) && slots.playing(5, 0) && !slots.playing(5, 1),
          "slot counters");
    std::cout << "SoundManager channel table: cutscene passes, _getReadySound and update matched.\n";
}

void fadeAndEngines()
{
    const auto& gains = RetailCarSounds::fadeGains();
    check(gains.size() == std::size(oracle::fadeGains), "fade table size");
    for (size_t i = 0; i < gains.size(); ++i)
        check(bits(gains[i]) == oracle::fadeGains[i], "fade gain " + std::to_string(i) + " is " + hex(bits(gains[i])));
    const RetailEngineSound kinds[] = {RetailEngineSound::fourCylinderNa, RetailEngineSound::v6Na,
                                       RetailEngineSound::v6Turbo, RetailEngineSound::v8Z06};
    for (size_t k = 0; k < 4; ++k) {
        const auto& e = oracle::engines[k];
        const auto s = retailEngineSoundSettings(kinds[k], 0);
        const std::string name = e.name;
        check(s.maximumRpm == e.maximumRpm && s.initialRpm == e.initialRpm && s.initialLoad == e.initialLoad &&
                  static_cast<int>(s.initialGear) == e.initialGear && static_cast<int>(s.neutralGear) == e.gear16 &&
                  static_cast<int>(s.firstGear) == e.gear20,
              name + " scalars");
        check(bits(s.onEngineGain) == e.onGain && bits(s.offEngineGain) == e.offGain && bits(s.startupGain) == e.startupGain &&
                  s.startupEnabled && s.startupSound == e.startupSound && s.filterRpm == e.filterRpm &&
                  bits(s.filterFrequency) == e.filterFrequency && !s.rumbleEnabled && !s.clutchEnabled && !s.turboEnabled,
              name + " gains and options");
        check(s.onEngine.size() == e.onIds.size() && s.offEngine.size() == e.offIds.size(), name + " sample counts");
        for (size_t i = 0; i < s.onEngine.size(); ++i)
            check(s.onEngine[i].id == e.onIds[i] && s.onEngine[i].referenceRpm == e.onRef[i] &&
                      s.onEngine[i].lowerRpm == e.onLower[i] && s.onEngine[i].upperRpm == e.onUpper[i],
                  name + " on sample " + std::to_string(i));
        for (size_t i = 0; i < s.offEngine.size(); ++i)
            check(s.offEngine[i].id == e.offIds[i] && s.offEngine[i].referenceRpm == e.offRef[i] &&
                      s.offEngine[i].lowerRpm == e.offLower[i] && s.offEngine[i].upperRpm == e.offUpper[i],
                  name + " off sample " + std::to_string(i));
        RetailVehicleSoundFeed feed;
        feed.configure(kinds[k], 0, 40);
        check(feed.soundMinimumRpm == e.soundMinimumRpm && feed.soundRpmRange == e.soundRpmRange &&
                  feed.previousRpm == e.previousSoundRpm && feed.previousLoad == 0 && feed.previousGear == 0,
              name + " vehicle sound fields");
    }
    std::cout << "SoundFade gains and four Vehicle::Init*Sounds producers matched.\n";
}

CarSoundParameters input(const oracle::CarInput& in)
{
    CarSoundParameters p;
    p.mode = in.mode;
    p.trigger = in.trigger != 0;
    p.rpm = in.rpm;
    p.load = in.load;
    p.gear = in.gear;
    p.scale = in.scale;
    p.rpmCopyA = in.rpmA;
    p.rpmCopyB = in.rpmB;
    return p;
}

void stateMatches(const RetailCarSounds& sounds, const oracle::CarStep& step, const std::string& what)
{
    if (step.in.mode != 1) return;
    check(sounds.filteredRpmValue() == step.rpm, what + " rpm " + std::to_string(sounds.filteredRpmValue()));
    check(bits(sounds.filterState()) == step.filtered, what + " filter state " + hex(bits(sounds.filterState())));
    check(sounds.onBank().active == step.onActive && sounds.offBank().active == step.offActive, what + " bank activity");
    const auto fade = [&](const RetailCarSounds::Fade& f, const oracle::FadeFacts& e, const char* bank) {
        check(bits(f.gain) == e.gain && f.remaining == e.remaining && f.state == e.state,
              what + " " + bank + " fade " + hex(bits(f.gain)) + "/" + std::to_string(f.remaining) + "/" +
                  std::to_string(f.state));
    };
    fade(sounds.onBank().fade, step.onFade, "on");
    fade(sounds.offBank().fade, step.offFade, "off");
    check(sounds.clutch() == (step.clutch != 0), what + " clutch");
}

void androidV6()
{
    // InitV6naSounds settings, SoundManager callbacks and JNI endpoints, all
    // executed: the retail Android engine never sees a playing sound and never
    // changes pitch.
    std::vector<Row> log;
    RetailAudio audio(names(), std::make_unique<Recorder>(&log));
    audio.initCarSounds(RetailEngineSound::v6Na, 0);
    for (size_t i = 0; i < oracle::v6AndroidStepCount; ++i) {
        const auto& step = oracle::v6AndroidSteps[i];
        log.clear();
        audio.updateCarSounds(input(step.in));
        const auto what = "Android V6 step " + std::to_string(i);
        same(log, rows(oracle::v6AndroidEvents, step.first, step.count), what);
        stateMatches(*audio.carSoundState(), step, what);
    }
    std::cout << "Android V6 engine over the SoundManager callbacks matched " << oracle::v6AndroidStepCount << " frames.\n";
}

// The OG-129 oracle's tracking callback model: playing after play() until
// stop() on the returned channel; play hands out channels 0..3 round-robin.
struct Tracking final : CarSoundCallbacks {
    std::vector<Row> log;
    std::map<int, int> playingChannel;
    int next = 0;
    bool isSoundPlaying(int id, int channel) override
    {
        const bool value = playingChannel.count(id) && playingChannel[id] == channel && channel >= 0;
        log.push_back({"isSoundPlaying", id, channel, 0, 0, value});
        return value;
    }
    int play(int id, bool loop, float volume, float pitch) override
    {
        const int channel = next++ % 4;
        playingChannel[id] = channel;
        log.push_back({"play", id, channel, bits(volume), bits(pitch), loop});
        return channel;
    }
    void stop(int id, int channel) override
    {
        if (playingChannel.count(id) && playingChannel[id] == channel) playingChannel.erase(id);
        log.push_back({"stop", id, channel});
    }
    void setPitch(int id, int channel, float pitch) override { log.push_back({"setPitch", id, channel, bits(pitch)}); }
    void setVolume(int id, int channel, float volume) override { log.push_back({"setVolume", id, channel, bits(volume)}); }
};

void driveTracking(const CarSoundSettings& settings, const oracle::CarStep* steps, size_t count,
                   const oracle::Event* events, const char* name, Tracking& callbacks)
{
    RetailCarSounds sounds(callbacks);
    sounds.init(settings);
    for (size_t i = 0; i < count; ++i) {
        callbacks.log.clear();
        sounds.update(input(steps[i].in));
        const auto what = std::string(name) + " step " + std::to_string(i);
        same(callbacks.log, rows(events, steps[i].first, steps[i].count), what);
        stateMatches(sounds, steps[i], what);
    }
}

CarSoundSettings synthetic(bool custom)
{
    // The oracle's SYNTH / SYNTH_CUSTOM CarSoundSettings.
    CarSoundSettings s;
    s.maximumRpm = 6000;
    s.initialRpm = 800;
    s.initialGear = 1;
    s.neutralGear = static_cast<uint32_t>(-1);
    s.firstGear = 1;
    s.onEngine = {{10, 1500, 0, 2600}, {11, 3000, 2000, 4400}, {12, 4500, 3800, 6000}};
    s.onEngineGain = 100;
    s.offEngine = {{20, 1000, 0, 3100}, {21, 3500, 2500, 6000}};
    s.offEngineGain = 80;
    s.rumbleEnabled = true;
    s.rumbleOffThrottleOnly = true;
    s.rumbleVariablePitch = true;
    s.rumbleSoundId = 30;
    s.rumbleVolume = 60;
    s.rumbleReferenceRpm = 1200;
    s.rumbleRampEndRpm = 1800;
    s.rumbleMinimumRpm = 900;
    s.rumbleMaximumRpm = 3500;
    s.startupEnabled = true;
    s.startupSound = 31;
    s.startupGain = 100;
    s.clutchEnabled = true;
    s.clutchSoundId = 32;
    s.clutchVolume = 70;
    s.turboEnabled = true;
    s.turboSoundId = 33;
    s.turboBasePitch = 0.25f;
    s.turboGain = 50;
    s.secondaryTurboSoundId = 34;
    s.secondaryTurboGain = 40;
    s.auxiliaryTurboIds = {35, 36, 37};
    s.auxiliaryTurboGain = 90;
    s.filterRpm = false;
    s.filterFrequency = 0.1f;
    if (custom) {
        s.filterRpm = true;
        s.filterFrequency = 0.25f;
        s.useRpmCopyB = true;
        s.turboInitialRpm = 1111;
        s.useRpmCopyA = true;
        s.secondaryTurboInitialRpm = 2222;
        s.turboReferenceRpm = 2500;
        s.turboMaximumRpm = 5000;
        s.turboMinimumRpm = 1000;
        s.secondaryTurboMaximumRpm = 5500;
        s.secondaryTurboMinimumRpm = 2000;
        s.auxiliaryTurboThresholds = {500, 2000, 4000, 5800};
    }
    return s;
}

void trackingModels()
{
    {
        Tracking callbacks;
        driveTracking(retailEngineSoundSettings(RetailEngineSound::v6Na, 0), oracle::v6TrackingSteps,
                      oracle::v6TrackingStepCount, oracle::v6TrackingEvents, "tracking V6", callbacks);
    }
    const struct { bool custom; const oracle::CarStep* steps; size_t count; const oracle::Event* events;
                   const oracle::TurboInit* init; const char* name; } runs[] = {
        {false, oracle::synthTrackingSteps, oracle::synthTrackingStepCount, oracle::synthTrackingEvents,
         &oracle::synthTrackingInit, "synthetic"},
        {true, oracle::synthCustomTrackingSteps, oracle::synthCustomTrackingStepCount, oracle::synthCustomTrackingEvents,
         &oracle::synthCustomTrackingInit, "synthetic custom"}};
    for (const auto& run : runs) {
        Tracking probe;
        RetailCarSounds sounds(probe);
        sounds.init(synthetic(run.custom));
        const auto& e = *run.init;
        check(sounds.turboRpmValue() == e.turboRpm && sounds.secondaryTurboRpmValue() == e.secondaryTurboRpm &&
                  sounds.turboReference() == e.turboRef && sounds.turboMaximum() == e.turboMax &&
                  sounds.turboMinimum() == e.turboMin && sounds.secondaryTurboMaximum() == e.secMax &&
                  sounds.secondaryTurboMinimum() == e.secMin && bits(sounds.turboPitchBlend()) == e.pitchMix,
              std::string(run.name) + " turbo init");
        for (int i = 0; i < 4; ++i)
            check(sounds.auxiliaryThresholds()[i] == e.thresholds[i], std::string(run.name) + " threshold " + std::to_string(i));
        if (run.custom)
            check(bits(sounds.filterInput()) == e.inputCoef && bits(sounds.filterFeedback()) == e.feedbackCoef,
                  std::string(run.name) + " filter coefficients " + hex(bits(sounds.filterInput())) + " " +
                      hex(bits(sounds.filterFeedback())));
        Tracking callbacks;
        callbacks.next = 0;
        driveTracking(synthetic(run.custom), run.steps, run.count, run.events, run.name, callbacks);
    }
    std::cout << "CarSounds on/off banks, fades, rumble, startup, clutch and turbo matched the executed tracking runs.\n";
}

void vehicleFeed()
{
    // Vehicle::UpdateCarSounds 0x30822d with CarSounds::Update captured.
    struct Capture final : CarSoundCallbacks {
        bool isSoundPlaying(int, int) override { return false; }
        int play(int, bool, float, float) override { return -1; }
        void stop(int, int) override {}
        void setPitch(int, int, float) override {}
        void setVolume(int, int, float) override {}
    } callbacks;
    RetailCarSounds sounds(callbacks);
    sounds.init(retailEngineSoundSettings(RetailEngineSound::v6Na, 0));
    RetailVehicleSoundFeed feed;
    feed.soundMaximumSpeed = 40;
    feed.soundMinimumRpm = 1000;
    feed.soundRpmRange = 4000;
    feed.previousRpm = 1000;
    for (size_t i = 0; i < oracle::feedRowCount; ++i) {
        const auto& row = oracle::feedRows[i];
        const std::string event = row.event;
        if (event == "start") feed.startDriving();
        if (event == "stop") feed.stopDriving();
        const int before = feed.mode;
        feed.update(real(row.speed), row.gear, sounds);
        const auto what = "vehicle feed row " + std::to_string(i);
        check((before == 1 || before == 2) == row.updated, what + " update call");
        if (row.updated) {
            const auto& p = feed.parameters;
            const auto& e = row.params;
            check(p.mode == e.mode && p.trigger == (e.trigger != 0) && p.rpm == e.rpm && p.load == e.load &&
                      p.gear == e.gear && bits(p.scale) == e.scale && p.rpmCopyA == e.rpmA && p.rpmCopyB == e.rpmB,
                  what + " parameters rpm " + std::to_string(p.rpm) + " load " + std::to_string(p.load));
        }
        check(feed.mode == row.mode && feed.trigger == (row.trigger != 0) && feed.loadCountdown == row.countdown &&
                  feed.previousLoad == row.previousLoad && feed.previousRpm == row.previousRpm &&
                  bits(feed.previousGear) == row.previousGear,
              what + " vehicle state");
    }
    std::cout << "Vehicle::UpdateCarSounds RPM and load derivation matched " << oracle::feedRowCount << " rows.\n";
}

void interpolation()
{
    // Disassembly-cited curve shapes (CarSounds::InterpolateLinear 0x34f361,
    // InterpolateFlatEnded 0x34fb61); executed values are covered above.
    check(RetailCarSounds::interpolateLinear(1000, 2000, 1500, 0, 80) == 40, "linear midpoint");
    check(RetailCarSounds::interpolateFlatEnded(1000, 3000, 2000, 0, 50) == 25, "flat-ended midpoint");
    check(RetailCarSounds::interpolateFlatEnded(1000, 3000, 1000, 7, 7) == 7, "flat-ended equal ends");
    check(retailRestrictedSfx(241) && retailRestrictedSfx(176) && !retailRestrictedSfx(175) && !retailRestrictedSfx(200),
          "isRestrictedSfx set");
}
}

int main()
try {
    soundManagerConstructor();
    soundManagerCallbacks();
    cutscenes();
    slotTable();
    fadeAndEngines();
    androidV6();
    trackingModels();
    vehicleFeed();
    interpolation();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
