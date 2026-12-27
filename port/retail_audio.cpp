#include "wave_output.h"
#include "retail_audio.h"
#include "script_program.h"
#include "vorbis_audio.h"

#include "FileSystemBase.h"
#include "IFileStream.h"
#include "retail_libgcc.h"
#include "retail_scene_pool.h" // RetailScenePoolTimer (OG-411: the media clock seam)


#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <optional>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

std::string retailSoundPath(unsigned id)
{
    const auto digits = std::to_string(id);
    return "raw_" + std::string(digits.size() < 3 ? 3 - digits.size() : 0, '0') + digits + ".ogg";
}

std::vector<std::string> readRetailSoundIndex(FileSystemBase& assets)
{
    const std::unique_ptr<IFileStream> file(assets.openResource("Res.array"));
    if (!file || file->size() < 4 || file->size() > 16 * 1024 * 1024)
        throw std::runtime_error("Missing or invalid retail sound index Res.array.");
    std::vector<uint8_t> bytes(static_cast<size_t>(file->size()));
    if (file->read(bytes.data(), bytes.size()) != bytes.size())
        throw std::runtime_error("Could not read retail sound index Res.array.");
    size_t offset = 0;
    const auto word = [&] {
        if (bytes.size() - offset < 4) throw std::runtime_error("Truncated retail sound index.");
        uint32_t value = 0;
        for (unsigned i = 0; i < 4; ++i)
            value = (value << 8) | static_cast<uint8_t>(bytes[offset++]);
        return value;
    };
    const auto text = [&] {
        const auto length = word();
        if (!length || length > bytes.size() - offset)
            throw std::runtime_error("Invalid name in retail sound index.");
        const std::string_view name(reinterpret_cast<const char*>(bytes.data() + offset), length);
        offset += length;
        return name;
    };

    const auto count = word();
    if (count > (bytes.size() - offset) / 10) throw std::runtime_error("Invalid retail sound count.");
    std::vector<std::string> names;
    names.reserve(count);
    for (uint32_t id = 0; id < count; ++id) {
        text();  // DVD name. Android streams its numbered Ogg resource instead.
        names.emplace_back(text());
    }
    if (offset != bytes.size()) throw std::runtime_error("Unexpected bytes after retail sound index.");
    return names;
}

uint32_t retailSoundEntryType(std::string_view name)
{
    // SoundManager::SoundManager 0x353525: prefix "mem_" (strncmp 4) or "m_"
    // (strncmp 2), then strrchr(name, '_') compared with "_swav" and "_wav".
    uint32_t type = RetailSoundType::effect;
    if (name.compare(0, 4, "mem_") == 0) type = RetailSoundType::memoryPrefix;
    else if (name.compare(0, 2, "m_") == 0) type = RetailSoundType::musicPrefix;
    const auto underscore = name.rfind('_');
    if (underscore == std::string_view::npos)
        throw std::runtime_error("Retail sound name has no '_' suffix: SoundManager would dereference null.");
    const auto suffix = name.substr(underscore);
    if (suffix == "_swav") type |= RetailSoundType::swav;
    else if (suffix == "_wav") type |= RetailSoundType::wav;
    return type;
}

bool retailRestrictedSfx(int id)
{
    // SoundManager::isRestrictedSfx 0x352979.
    constexpr std::array ids{
        103, 106, 111, 119, 123, 157, 158, 159, 160, 161, 162, 163, 164, 165, 166, 167, 168,
        169, 170, 171, 172, 173, 174, 176, 177, 178, 179, 180, 181, 182, 183, 184, 185, 186,
        187, 188, 189, 190, 191, 192, 193, 194, 195, 197, 198, 199, 202, 203, 205, 206, 208,
        209, 241};
    return std::binary_search(ids.begin(), ids.end(), id);
}

// ---------------------------------------------------------------- slots

RetailSoundSlots::RetailSoundSlots(std::vector<uint32_t> values)
    : types(std::move(values)), channels(types.size(), -1), rows(types.size())
{
}

int RetailSoundSlots::readySound(int id, RetailSoundSlotHost& host)
{
    // SoundManager::_getReadySound 0x353095: three round-robin attempts from
    // the entry's last channel for an empty slot or one whose CSound+9 is set.
    auto& channel = channels.at(id);
    auto& row = rows.at(id);
    int attempts = 3;
    for (;;) {
        if (++channel > 3) channel = 0;
        const auto& candidate = row[channel];
        if (!candidate.handle || candidate.ready) break;
        if (!--attempts) return -1;
    }
    auto& ready = row[channel];
    if (ready.handle) {
        host.stop(ready.handle, 0);
        if (types[id] & RetailSoundType::streaming) return channel;
        if (types[id] & RetailSoundType::memory) return channel;
        host.destroy(ready.handle);
        ready = {};
    }
    const auto type = types[id];
    RetailSoundSlot sound;
    if (type & RetailSoundType::memory) {
        sound.handle = host.staticSound(id);
        sound.kind = RetailSoundSlot::Kind::staticSound;
    } else if (type & RetailSoundType::streaming) {
        sound.handle = host.streamingSound(id);
        if (!sound.handle) return -1;
        sound.kind = RetailSoundSlot::Kind::streamingSound;
    }
    ready = sound;
    return channel;
}

void RetailSoundSlots::update(int elapsedMs, RetailSoundSlotHost& host)
{
    for (size_t id = 0; id < rows.size(); ++id) updateRow(static_cast<int>(id), elapsedMs, host);
}

void RetailSoundSlots::updateRow(int id, int elapsedMs, RetailSoundSlotHost& host)
{
    // Slot pass of SoundManager::update 0x353175 for one sound index: update
    // every CSound, then release the finished ones (status 4) by the entry's
    // pool type.
    for (auto& sound : rows.at(id)) {
        if (!sound.handle) continue;
        host.update(sound.handle, elapsedMs);
        if (sound.status != 4) continue;
        const auto type = types[id];
        if (type & RetailSoundType::streaming) host.releaseStreaming(sound.handle);
        else if (type & RetailSoundType::memory) host.releaseStatic(sound.handle);
        else host.destroy(sound.handle);
        sound = {};
    }
}

void RetailSoundSlots::resumeAll(RetailSoundSlotHost& host, int radioTrack, bool musicDisabled)
{
    // SoundManager::resumeAllSounds 0x352dc9: every populated slot except the
    // radio track's; music with music disabled gets Stop(0) (vtable +0x0c),
    // otherwise a paused (status 1) sound gets Resume (vtable +0x14).
    for (size_t id = 0; id < rows.size(); ++id) {
        if (static_cast<int>(id) == radioTrack) continue;
        for (const auto& sound : rows[id]) {
            if (!sound.handle) continue;
            if ((types[id] & RetailSoundType::music) && musicDisabled) host.stop(sound.handle, 0);
            else if (sound.status == 1) host.resume(sound.handle);
        }
    }
}

void RetailSoundSlots::muteForCutscene(RetailSoundSlotHost& host) const
{
    // SoundManager::beginCutscene 0x3533b9: nativeSetVolumeBig(id, 0) once per
    // populated channel of music and restricted effects.
    for (size_t id = 0; id < rows.size(); ++id) {
        if (!(types[id] & RetailSoundType::music) && !retailRestrictedSfx(static_cast<int>(id))) continue;
        for (const auto& sound : rows[id])
            if (sound.handle) host.playerVolume(static_cast<int>(id), 0);
    }
}

void RetailSoundSlots::restoreAfterCutscene(RetailSoundSlotHost& host, int radioTrack, bool radioOn,
                                            bool musicDisabled, float musicVolume, float effectsVolume) const
{
    // SoundManager::endCutscene 0x352a55 once the cutscene depth reaches zero.
    for (size_t id = 0; id < rows.size(); ++id) {
        const auto& row = rows[id];
        if ((types[id] & RetailSoundType::music) && !musicDisabled) {
            if (static_cast<int>(id) == radioTrack) {
                const int channel = channels[id];
                if (!radioOn && channel >= 0) {
                    if (row[channel].handle) host.stop(row[channel].handle, 0);
                } else if (channel != -1) {
                    if (row[channel].handle) host.setVolume(row[channel].handle, musicVolume);
                }
            } else {
                for (const auto& sound : row)
                    if (sound.handle) host.setVolume(sound.handle, musicVolume);
            }
        } else if (retailRestrictedSfx(static_cast<int>(id))) {
            for (const auto& sound : row)
                if (sound.handle) host.setVolume(sound.handle, effectsVolume);
        }
    }
}

bool RetailSoundSlots::playing(int id, int channel) const
{
    // 0x352c71: status 0 or 1 counts as playing.
    const auto& sound = rows.at(id).at(channel);
    return sound.handle && (sound.status == 0 || sound.status == 1);
}

bool RetailSoundSlots::playing(int id) const
{
    for (int channel = 0; channel < 4; ++channel)
        if (rows.at(id)[channel].handle && static_cast<unsigned>(rows.at(id)[channel].status) <= 1) return true;
    return false;
}

int RetailSoundSlots::allocated() const
{
    int count = 0;
    for (const auto& row : rows)
        for (const auto& sound : row) count += sound.handle != 0;
    return count;
}

int RetailSoundSlots::active() const
{
    int count = 0;
    for (const auto& row : rows)
        for (const auto& sound : row) count += sound.handle && sound.status != 4;
    return count;
}

// ---------------------------------------------------------------- CarSounds

namespace {
constexpr float pi = 3.14159265358979323846f;

std::vector<CarSoundSample> samples(std::initializer_list<CarSoundSample> values) { return values; }
}

CarSoundSettings retailEngineSoundSettings(RetailEngineSound engine, uint32_t gear)
{
    // Executed Vehicle::Init*Sounds results (OG-129 oracle); all four share
    // initial load 0, gears (-1, 1), gains 100, RPM filter 0.1 and no rumble,
    // clutch or turbo.
    CarSoundSettings s;
    s.initialRpm = 1000;
    s.initialLoad = 0;
    s.initialGear = gear;
    s.neutralGear = static_cast<uint32_t>(-1);
    s.firstGear = 1;
    s.onEngineGain = 100;
    s.offEngineGain = 100;
    s.startupEnabled = true;
    s.startupGain = 100;
    s.filterRpm = true;
    s.filterFrequency = 0.1f;
    switch (engine) {
    case RetailEngineSound::fourCylinderNa:  // 0x308bb1
        s.maximumRpm = 4000;
        s.onEngine = samples({{158, 2000, 0, 2803}, {161, 3000, 2183, 4135}, {164, 4500, 3486, 5700},
                              {162, 6500, 4960, 6985}, {160, 8018, 6428, 7817}, {159, 8725, 7657, 4000}});
        s.offEngine = samples({{167, 1000, 0, 1908}, {165, 3000, 1309, 3456}, {168, 4500, 2966, 4269},
                               {163, 6500, 3847, 5859}, {157, 8000, 5119, 7755}, {159, 8725, 7321, 4000}});
        s.startupSound = 166;
        break;
    case RetailEngineSound::v6Na:  // 0x308999
        s.maximumRpm = 5000;
        s.onEngine = samples({{179, 1070, 0, 2226}, {178, 2000, 1566, 3352}, {172, 3000, 2777, 4813},
                              {171, 4500, 4080, 5000}});
        s.offEngine = samples({{180, 900, 0, 1633}, {170, 2400, 1144, 2954}, {181, 3000, 2385, 4116},
                               {169, 4500, 3407, 5000}});
        s.startupSound = 176;
        break;
    case RetailEngineSound::v6Turbo:  // 0x308701
        s.maximumRpm = 5000;
        s.onEngine = samples({{192, 2000, 0, 2662}, {185, 3000, 2060, 3787}, {193, 3944, 3132, 4981},
                              {184, 5000, 4311, 6703}, {189, 6500, 5775, 7343}, {182, 6580, 7153, 5000}});
        s.offEngine = samples({{190, 800, 0, 1600}, {187, 1455, 852, 2600}, {183, 3000, 2000, 4400},
                               {191, 5000, 3400, 6172}, {186, 6500, 5363, 7276}, {182, 6580, 7026, 5000}});
        s.startupSound = 188;
        break;
    case RetailEngineSound::v8Z06:  // 0x30840d
        s.maximumRpm = 5000;
        s.onEngine = samples({{194, 1500, 0, 2264}, {206, 2314, 1686, 3263}, {198, 3360, 2684, 4321},
                              {204, 5168, 3701, 5248}, {195, 5868, 4845, 6233}, {205, 6208, 5770, 7200},
                              {200, 6210, 7000, 5000}});
        s.offEngine = samples({{197, 780, 0, 1759}, {196, 3000, 1266, 3119}, {199, 3876, 2471, 4031},
                               {203, 4644, 3627, 4991}, {209, 5376, 4575, 6073}, {207, 6024, 5541, 7095},
                               {200, 6210, 6795, 5000}});
        s.startupSound = 202;
        break;
    default:
        throw std::invalid_argument("Unknown retail engine sound selector.");
    }
    return s;
}

const std::vector<float>& RetailCarSounds::fadeGains()
{
    // SoundFade::InitFadeGains 0x350381 with s_nbFadeFrames = 4.
    static const std::vector<float> gains = [] {
        int frames = crossFadeFrames + 2;
        const float step = pi / static_cast<float>(frames - 1);
        std::vector<float> values(frames);
        float angle = -pi * 0.5f;
        for (int i = 0; i < frames; ++i) {
            values[i] = static_cast<float>((std::sin(static_cast<double>(angle)) + 1.0) * 0.5);
            angle += step;
        }
        return values;
    }();
    return gains;
}

void RetailCarSounds::startFade(Fade& fade, int state)
{
    if (fade.remaining) return;
    fade.state = state;
    if (state == 1) {
        fade.gain = fadeGains()[1];
        fade.remaining = crossFadeFrames;
    } else if (state == 2) {
        fade.remaining = crossFadeFrames;
        fade.gain = fadeGains()[crossFadeFrames];
    }
}

void RetailCarSounds::updateFade(Fade& fade)
{
    if (--fade.remaining >= 0) {
        if (fade.state == 1) fade.gain = fadeGains()[crossFadeFrames - fade.remaining + 1];
        else if (fade.state == 2) fade.gain = fadeGains()[fade.remaining];
    } else {
        fade.remaining = 0;
        fade.state = 0;
    }
}

int RetailCarSounds::filterRpmValue(int value)
{
    const float input = static_cast<float>(value) * rpmInputCoefficient;
    const float feedback = rpmFeedbackCoefficient * filteredRpm;
    filteredRpm = input - feedback;
    return static_cast<int>(filteredRpm);
}

float RetailCarSounds::interpolateLinear(int minimum, int maximum, int value, float lower, float upper)
{
    const float slope = (upper - lower) / static_cast<float>(maximum - minimum);
    const float offset = static_cast<float>(value - minimum) * slope;
    return offset + lower;
}

float RetailCarSounds::interpolateFlatEnded(int begin, int end, int value, float from, float to)
{
    if (to != from) {
        const float difference = to - from;
        const float ratio = static_cast<float>(value - begin) / static_cast<float>(end - begin);
        const float angle = ratio * pi;
        const float weight = static_cast<float>((1.0 - std::cos(static_cast<double>(angle))) * 0.5);
        const float step = difference * weight;
        from += step;
    }
    return from;
}

void RetailCarSounds::setRpmFilterCoefficients(float frequency)
{
    const float angle = frequency * pi;
    const float factor = static_cast<float>(2.0 - std::cos(static_cast<double>(angle)));
    const float square = factor * factor - 1.0f;
    rpmFeedbackCoefficient = static_cast<float>(std::sqrt(static_cast<double>(square)) - factor);
    rpmInputCoefficient = rpmFeedbackCoefficient + 1.0f;
    filteredRpm = 0.0f;
}

void RetailCarSounds::init(const CarSoundSettings& s)
{
    maximumRpm = s.maximumRpm;
    rpm = s.initialRpm;
    load = s.initialLoad;
    previousLoad = 1 - load;
    rpmMargin = 20;
    neutralGear = s.neutralGear;
    firstGear = s.firstGear;
    previousGear = soundGear = s.initialGear;
    clutchTriggered = false;
    filterRpm = s.filterRpm;
    filterFrequency = s.filterFrequency;
    if (filterRpm) setRpmFilterCoefficients(filterFrequency);
    const auto bank = [](Bank& b, const std::vector<CarSoundSample>& values, float gain) {
        b.samples = values;
        b.channels.assign(values.size(), -1);
        b.gain = gain;
        b.fade = {};
        b.active = 0;
    };
    bank(on, s.onEngine, s.onEngineGain);
    bank(off, s.offEngine, s.offEngineGain);

    rumbleEnabled = s.rumbleEnabled;
    if (rumbleEnabled) {
        rumbleOffThrottleOnly = s.rumbleOffThrottleOnly;
        rumbleVariablePitch = s.rumbleVariablePitch;
        rumbleSoundId = s.rumbleSoundId;
        rumbleChannel = -1;
        rumbleVolume = s.rumbleVolume;
        rumbleReferenceRpm = s.rumbleReferenceRpm;
        rumbleRampEndRpm = s.rumbleRampEndRpm;
        rumbleMinimumRpm = s.rumbleMinimumRpm;
        rumbleMaximumRpm = s.rumbleMaximumRpm;
    }
    startupEnabled = s.startupEnabled;
    if (startupEnabled) {
        startupTriggered = false;
        startupSound = s.startupSound;
        startupChannel = -1;
        startupGain = s.startupGain;
    }
    clutchEnabled = s.clutchEnabled;
    if (clutchEnabled) {
        clutchSoundId = s.clutchSoundId;
        clutchChannel = -1;
        clutchVolume = s.clutchVolume;
    }
    turboEnabled = s.turboEnabled;
    if (turboEnabled) {
        useRpmCopyB = s.useRpmCopyB;
        if (useRpmCopyB) {
            turboRpm = s.turboInitialRpm;
            turboMaximumRpm = s.turboMaximumRpm;
            turboMinimumRpm = s.turboMinimumRpm;
            turboReferenceRpm = s.turboReferenceRpm;
            secondaryTurboMaximumRpm = s.secondaryTurboMaximumRpm;
            secondaryTurboMinimumRpm = s.secondaryTurboMinimumRpm;
        } else {
            turboRpm = rpm;
            turboReferenceRpm = static_cast<int>(static_cast<float>(maximumRpm) * 0.3f);
            turboMaximumRpm = static_cast<int>(static_cast<float>(maximumRpm) * 0.6f);
            turboMinimumRpm = static_cast<int>(static_cast<float>(maximumRpm) * 0.08f);
            secondaryTurboMaximumRpm = maximumRpm;
            secondaryTurboMinimumRpm = 0;
        }
        turboSoundId = s.turboSoundId;
        turboChannel = -1;
        turboPitchMix = 1.0f - s.turboBasePitch;
        turboGain = s.turboGain;
        secondaryTurboSoundId = s.secondaryTurboSoundId;
        secondaryTurboChannel = -1;
        secondaryTurboGain = s.secondaryTurboGain;
        auxiliaryTurboIds = s.auxiliaryTurboIds;
        const int count = static_cast<int>(auxiliaryTurboIds.size());
        if (!count) throw std::invalid_argument("CarSounds turbo needs at least one auxiliary sound.");
        auxiliaryTurboChannels.assign(count, -1);
        auxiliaryTurboThresholds.assign(count + 1, 0);
        useRpmCopyA = s.useRpmCopyA;
        if (useRpmCopyA) {
            if (s.auxiliaryTurboThresholds.size() != auxiliaryTurboThresholds.size())
                throw std::invalid_argument("CarSounds turbo thresholds need one more entry than sounds.");
            secondaryTurboRpm = s.secondaryTurboInitialRpm;
            auxiliaryTurboThresholds = s.auxiliaryTurboThresholds;
        } else {
            secondaryTurboRpm = rpm;
            auxiliaryTurboThresholds[0] = 0;
            auxiliaryTurboThresholds[count] = maximumRpm;
            const int step = static_cast<int>(static_cast<float>(maximumRpm) / static_cast<float>(count));
            for (int i = count - 1; i != 0; --i)
                auxiliaryTurboThresholds[i] = auxiliaryTurboThresholds[i + 1] - step;
        }
        auxiliaryTurboGain = s.auxiliaryTurboGain;
    }
    engineSoundsEnabled = true;
}

void RetailCarSounds::stopAllSounds()
{
    if (engineSoundsEnabled) {
        for (auto* bank : {&on, &off})
            for (size_t i = 0; i < bank->samples.size(); ++i)
                if (bank->channels[i] >= 0) {
                    callbacks->stop(bank->samples[i].id, bank->channels[i]);
                    bank->channels[i] = -1;
                }
    }
    if (startupEnabled && startupChannel >= 0) {
        callbacks->stop(startupSound, startupChannel);
        startupChannel = -1;
    }
    if (rumbleEnabled && rumbleChannel >= 0) {
        callbacks->stop(rumbleSoundId, rumbleChannel);
        rumbleChannel = -1;
    }
    if (clutchEnabled && clutchChannel >= 0) {
        callbacks->stop(clutchSoundId, clutchChannel);
        clutchChannel = -1;
    }
    if (turboEnabled) {
        if (turboChannel >= 0) {
            callbacks->stop(turboSoundId, turboChannel);
            turboChannel = -1;
        }
        if (secondaryTurboChannel >= 0) {
            callbacks->stop(secondaryTurboSoundId, secondaryTurboChannel);
            secondaryTurboChannel = -1;
        }
        for (size_t i = 0; i < auxiliaryTurboIds.size(); ++i)
            if (auxiliaryTurboChannels[i] >= 0) {
                callbacks->stop(auxiliaryTurboIds[i], auxiliaryTurboChannels[i]);
                auxiliaryTurboChannels[i] = -1;
            }
    }
}

void RetailCarSounds::updateEngineBank(Bank& bank)
{
    // CarSounds::UpdateOffEngineSounds 0x34f555 and UpdateOnEngineSounds
    // 0x34f785 are the same routine over their own bank.
    const int state = bank.fade.state;
    const int remaining = bank.fade.remaining;
    const int count = static_cast<int>(bank.samples.size());
    if (state == 2 && remaining == 0) {
        for (int i = 0; i < count; ++i) {
            callbacks->stop(bank.samples[i].id, bank.channels[i]);
            bank.channels[i] = -1;
            bank.active = 0;
        }
    } else if (state == 1 && remaining == crossFadeFrames) {
        bank.active = 1;
    }
    if (bank.active != 1) return;

    float gain = bank.gain * masterVolume;
    if (state != 0) gain = gain * bank.fade.gain;
    int previousUpper = 0;
    for (int i = 0; i < count; ++i) {
        const auto& sample = bank.samples[i];
        const int channel = bank.channels[i];
        const int lower = sample.lowerRpm;
        const int upper = sample.upperRpm;
        const int nextLower = i < count - 1 ? bank.samples[i + 1].lowerRpm : maximumRpm;
        const int minimum = lower - rpmMargin;
        const int maximum = upper + rpmMargin;
        const bool playing = callbacks->isSoundPlaying(sample.id, channel);
        if (playing && (rpm < minimum || rpm > maximum)) {
            callbacks->stop(sample.id, channel);
            bank.channels[i] = -1;
        } else if (playing || (rpm >= lower && rpm <= upper)) {
            const float pitch = static_cast<float>(rpm) / static_cast<float>(sample.referenceRpm);
            float volume;
            if (rpm < lower) volume = 0.0f;
            else if (rpm < previousUpper) volume = interpolateLinear(lower, previousUpper, rpm, 0.0f, gain);
            else if (rpm < nextLower) volume = gain;
            else if (rpm < upper) volume = interpolateLinear(nextLower, upper, rpm, gain, 0.0f);
            else volume = 0.0f;
            if (!playing) {
                bank.channels[i] = callbacks->play(sample.id, true, volume, pitch);
            } else {
                callbacks->setVolume(sample.id, channel, volume);
                callbacks->setPitch(sample.id, channel, pitch);
            }
        }
        previousUpper = upper;
    }
}

void RetailCarSounds::updateRumble()
{
    // CarSounds::UpdateRumbleSound 0x34f9a5.
    if ((rumbleOffThrottleOnly && load > 0) || rpm <= rumbleMinimumRpm || rpm >= rumbleMaximumRpm) {
        callbacks->stop(rumbleSoundId, rumbleChannel);
        rumbleChannel = -1;
        return;
    }
    const float fullVolume = masterVolume * rumbleVolume;
    const float volume = rpm <= rumbleRampEndRpm
        ? interpolateLinear(rumbleMinimumRpm, rumbleRampEndRpm, rpm, 0.0f, fullVolume) : fullVolume;
    float pitch = 1.0f;
    if (rumbleVariablePitch) pitch = static_cast<float>(rpm) / static_cast<float>(rumbleReferenceRpm);
    if (!callbacks->isSoundPlaying(rumbleSoundId, rumbleChannel)) {
        rumbleChannel = callbacks->play(rumbleSoundId, true, volume, pitch);
    } else {
        callbacks->setVolume(rumbleSoundId, rumbleChannel, volume);
        callbacks->setPitch(rumbleSoundId, rumbleChannel, pitch);
    }
}

void RetailCarSounds::updateStartup()
{
    // CarSounds::UpdateStartupSound 0x34fa8d.
    if (!callbacks->isSoundPlaying(startupSound, startupChannel))
        startupChannel = callbacks->play(startupSound, false, masterVolume * startupGain, 1.0f);
}

void RetailCarSounds::updateClutch()
{
    // CarSounds::UpdateClutchSound 0x34f515.
    if (clutchTriggered) clutchChannel = callbacks->play(clutchSoundId, false, masterVolume * clutchVolume, 1.0f);
}

void RetailCarSounds::updateTurbo()
{
    // CarSounds::UpdateTurboSounds 0x34fbf9.
    const float primaryGain = masterVolume * turboGain;
    float volume;
    if (turboRpm > turboMaximumRpm) volume = primaryGain;
    else if (turboRpm > turboMinimumRpm)
        volume = interpolateFlatEnded(turboMinimumRpm, turboMaximumRpm, turboRpm, 0.0f, primaryGain);
    else volume = 0.0f;
    const float ratio = static_cast<float>(turboRpm) / static_cast<float>(turboReferenceRpm);
    const float pitchOffset = (1.0f - ratio) * turboPitchMix;
    const float pitch = ratio + pitchOffset;
    if (!callbacks->isSoundPlaying(turboSoundId, turboChannel)) {
        turboChannel = callbacks->play(turboSoundId, true, volume, pitch);
    } else {
        callbacks->setVolume(turboSoundId, turboChannel, volume);
        callbacks->setPitch(turboSoundId, turboChannel, pitch);
    }

    const float secondaryGain = masterVolume * secondaryTurboGain;
    if (turboRpm > secondaryTurboMaximumRpm) volume = secondaryGain;
    else if (turboRpm > secondaryTurboMinimumRpm)
        volume = interpolateFlatEnded(secondaryTurboMinimumRpm, secondaryTurboMaximumRpm, turboRpm, 0.0f, secondaryGain);
    else volume = 0.0f;
    if (!callbacks->isSoundPlaying(secondaryTurboSoundId, secondaryTurboChannel))
        secondaryTurboChannel = callbacks->play(secondaryTurboSoundId, true, volume, 1.0f);
    else
        callbacks->setVolume(secondaryTurboSoundId, secondaryTurboChannel, volume);

    if (clutchTriggered || (load == 0 && previousLoad != 0)) {
        const int count = static_cast<int>(auxiliaryTurboIds.size());
        const auto& thresholds = auxiliaryTurboThresholds;
        int index = 1;
        // Retail reads thresholds[count + 1] when the RPM is above every
        // threshold; the value is discarded because the range test fails.
        int threshold = thresholds[index];
        while (threshold < secondaryTurboRpm && index <= count) {
            ++index;
            threshold = index <= count ? thresholds[index] : threshold;
        }
        if (secondaryTurboRpm > thresholds[0] && secondaryTurboRpm < thresholds[count]) {
            const int id = auxiliaryTurboIds[index - 1];
            if (!callbacks->isSoundPlaying(id, auxiliaryTurboChannels[index - 1]))
                auxiliaryTurboChannels[index - 1] = callbacks->play(id, false, masterVolume * auxiliaryTurboGain, 1.0f);
        }
    }
}

void RetailCarSounds::update(const CarSoundParameters& p)
{
    // CarSounds::Update 0x34fdf5.
    if (!engineSoundsEnabled) throw std::logic_error("CarSounds::Update before CarSounds::Init.");
    soundMode = p.mode;
    if (soundMode == 1) {
        masterVolume = p.scale;
        clutchTriggered = false;
        soundGear = p.gear;
        if (soundGear != previousGear && soundGear != neutralGear && soundGear != firstGear &&
            previousGear != neutralGear && previousGear != firstGear)
            clutchTriggered = true;
        rpm = p.rpm;
        if (rpm < 0) rpm = 0;
        else if (rpm > maximumRpm) rpm = maximumRpm;
        if (filterRpm) rpm = filterRpmValue(rpm);
        turboRpm = useRpmCopyB ? p.rpmCopyB : rpm;
        secondaryTurboRpm = useRpmCopyA ? p.rpmCopyA : rpm;
        load = p.load;
        const int offState = off.fade.state;
        const int onState = on.fade.state;
        if (previousLoad == 0 && load > 0) {
            if (offState == 0) startFade(off.fade, 2);
            if (onState == 0) startFade(on.fade, 1);
        } else if (previousLoad > 0 && load == 0) {
            if (offState == 0) startFade(off.fade, 1);
            if (onState == 0) startFade(on.fade, 2);
        } else {
            updateFade(off.fade);
            updateFade(on.fade);
        }
        updateEngineBank(off);
        updateEngineBank(on);
        if (rumbleEnabled) updateRumble();
        startupTriggered = p.trigger;
        if (startupEnabled && startupTriggered) updateStartup();
        if (clutchEnabled) updateClutch();
        turboRpm = p.rpmCopyB;
        if (turboEnabled) updateTurbo();
        previousLoad = load;
        previousGear = p.gear;
    } else if (soundMode == 2) {
        stopAllSounds();
        soundMode = 0;
    }
}

// ---------------------------------------------------------------- vehicle feed

void RetailVehicleSoundFeed::configure(RetailEngineSound engine, uint32_t gear, float maximumSpeed)
{
    // Vehicle::Init*Sounds vehicle-side writes, executed in the OG-129 oracle.
    soundMinimumRpm = 1000;
    soundRpmRange = (engine == RetailEngineSound::fourCylinderNa ? 4000 : 5000) - soundMinimumRpm;
    previousRpm = soundMinimumRpm;
    previousLoad = 0;
    previousGear = static_cast<float>(gear);
    soundMaximumSpeed = maximumSpeed;
    mode = 0;
    trigger = false;
    loadCountdown = 0;
}

void RetailVehicleSoundFeed::update(float enginePitchSpeed, uint32_t gear, RetailCarSounds& sounds)
{
    const float ratio = enginePitchSpeed / soundMaximumSpeed;
    updateRpm(static_cast<int>(ratio * static_cast<float>(soundRpmRange)) + soundMinimumRpm, gear, sounds);
}

void RetailVehicleSoundFeed::updateRpm(int rpm, uint32_t gear, RetailCarSounds& sounds)
{
    // Vehicle::UpdateCarSounds 0x30822d.
    parameters.mode = mode;
    if (mode == 1) {
        parameters.rpm = rpm;
        parameters.trigger = trigger;
        parameters.gear = gear;
        if (loadCountdown) {
            parameters.load = previousLoad;
        } else {
            if (previousGear == static_cast<float>(gear) && previousRpm <= parameters.rpm && parameters.rpm != 0)
                parameters.load = previousRpm < parameters.rpm ? mode : previousLoad;
            else
                parameters.load = 0;
            if (previousLoad != parameters.load) loadCountdown = loadDuration;
        }
        if (--loadCountdown < 0) loadCountdown = 0;
        parameters.scale = 1.0f;
        parameters.rpmCopyB = parameters.rpm;
        parameters.rpmCopyA = parameters.rpm;
        sounds.update(parameters);
        previousGear = static_cast<float>(gear);
        previousRpm = parameters.rpm;
        previousLoad = parameters.load;
        if (trigger) trigger = false;
    } else if (mode == 2) {
        sounds.update(parameters);
        mode = 0;
    }
}

// ---------------------------------------------------------------- playback

namespace {

float supportedPitch(float pitch)
{
    if (!std::isfinite(pitch) || pitch <= 0) throw std::invalid_argument("Invalid game audio pitch.");
    return std::clamp(pitch, 0.25f, 4.f);
}

float supportedGain(float gain)
{
    if (!std::isfinite(gain)) throw std::invalid_argument("Invalid game audio gain.");
    return std::clamp(gain, 0.f, 1.f);
}
}

namespace {
// One player. With an output device it streams into that; without one (OG-762) it only counts where it would be, so its end,
// its loops and its place are the same.
struct Voice {
    static constexpr size_t queueLength = 8;

    Voice(FileSystemBase& assets, unsigned id, bool loop, float gain, const bool& muted, long long now)
        : file(assets.openResource(retailSoundPath(id).c_str())), loop(loop), gain(supportedGain(gain)), muted(muted), heardAt(now)
    {
        if (!file) throw std::runtime_error("Missing audio resource " + retailSoundPath(id));
        decoder = std::make_unique<VorbisStream>(*file);
        if (!decoder->frameCount()) return;
        // MediaPlayer.getDuration in milliseconds.
        durationMs = static_cast<long long>(decoder->frameCount() * 1000 / decoder->sampleRate());
        capacity = std::max(1u, decoder->sampleRate() / 30);
        format.wFormatTag = WAVE_FORMAT_PCM;
        format.nChannels = static_cast<WORD>(decoder->channels());
        format.nSamplesPerSec = decoder->sampleRate();
        format.wBitsPerSample = 16;
        format.nBlockAlign = format.nChannels * sizeof(int16_t);
        format.nAvgBytesPerSec = format.nSamplesPerSec * format.nBlockAlign;
    }

    // Throws WaveDeviceError when the device fails: the owner calls lose then. `suspect`: another voice's device is lost,
    // so this one may stand still already.
    void pump(long long now, bool suspect)
    {
        if (!output) {
            count(now);
            return;
        }
        const bool started = output->buffers().empty();
        const bool played = output->collect(suspect);
        const auto channels = decoder->channels();
        while (!ended && output->buffers().size() < queueLength) {
            std::vector<BYTE> bytes(size_t(capacity) * channels * sizeof(int16_t));
            const double start = static_cast<double>(cursor) + fraction;
            const auto frames = render(reinterpret_cast<int16_t*>(bytes.data()), capacity);
            if (!frames) {
                ended = true;
                break;
            }
            bytes.resize(frames * channels * sizeof(int16_t));
            output->queue(std::move(bytes), start);
        }
        // The place is taken only from a device that works: a dying one may give all its buffers back at once. The clock
        // says how far the buffer that plays now has come.
        if ((started || played) && !output->buffers().empty()) {
            const auto& front = output->buffers().front();
            double into = heard + elapsed(now) - front.start;
            if (loop) into = std::remainder(into, static_cast<double>(decoder->frameCount()));
            heard = front.start + std::clamp(into, 0., front.bytes.size() / format.nBlockAlign * double(pitch));
            heardAt = now;
        }
        over = ended && (output->buffers().empty() ||
                         (suspect && heard + elapsed(now) >= static_cast<double>(decoder->frameCount())));
    }

    // From now on without a device.
    std::unique_ptr<WaveOutput> lose(long long now)
    {
        auto lost = std::move(output);
        count(now);
        return lost;
    }

    // A device again: the sound goes on where it would be by now. It leaves the device when it is over.
    void resume(std::unique_ptr<WaveOutput>& device, long long now)
    {
        count(now);
        if (over) return;
        cursor = std::min(static_cast<uint64_t>(heard), decoder->frameCount() - 1);
        fraction = pitch == 1 ? 0 : std::clamp(heard - static_cast<double>(cursor), 0., 0.999);
        decoder->seek(cursor);
        cacheRead = cacheFrames = 0;
        started = ended = false;
        output = std::move(device);
    }

    // Without a device: the place at `now`. A device's player has handed its last frame over (ended) before the sound is
    // over, when fewer than all its buffers are left.
    void count(long long now)
    {
        const auto frames = static_cast<double>(decoder->frameCount());
        heard += elapsed(now);
        heardAt = now;
        if (loop) heard = std::fmod(heard, frames);
        over = heard >= frames;
        ended = !loop && (frames - heard) / pitch <= double(queueLength - 1) * capacity;
    }

    // The file's frames that sound from heardAt to `now`.
    double elapsed(long long now) const
    {
        return static_cast<double>(now - heardAt) * decoder->sampleRate() / 1000 * pitch;
    }

    void setPitch(float value, long long now)
    {
        if (!output) count(now);
        pitch = value;
    }

    bool nextFrame(std::vector<int16_t>& frame)
    {
        const auto channels = decoder->channels();
        if (cacheRead == cacheFrames) {
            if (cache.empty()) cache.resize(size_t(1024) * channels);
            cacheFrames = decoder->readFrames(cache.data(), 1024);
            if (!cacheFrames && loop) {
                decoder = std::make_unique<VorbisStream>(*file);
                cacheFrames = decoder->readFrames(cache.data(), 1024);
            }
            cacheRead = 0;
            if (!cacheFrames) return false;
        }
        frame.resize(channels);
        std::copy_n(cache.data() + cacheRead * channels, channels, frame.begin());
        ++cacheRead;
        return true;
    }

    size_t render(int16_t* output, size_t capacity)
    {
        if (!started) {
            started = true;
            currentValid = nextFrame(current);
            followingValid = currentValid && nextFrame(following);
        }
        const auto channels = decoder->channels();
        const float gain = muted ? 0.f : this->gain;
        size_t rendered = 0;
        for (; rendered < capacity && currentValid; ++rendered) {
            for (size_t channel = 0; channel < channels; ++channel) {
                const auto a = current[channel];
                const auto b = followingValid ? following[channel] : a;
                *output++ = static_cast<int16_t>((a + (b - a) * fraction) * gain);
            }
            fraction += pitch;
            while (fraction >= 1 && currentValid) {
                fraction -= 1;
                current.swap(following);
                if (++cursor == decoder->frameCount()) cursor = 0;
                currentValid = followingValid;
                followingValid = currentValid && nextFrame(following);
            }
        }
        return rendered;
    }

    std::unique_ptr<IFileStream> file;
    std::unique_ptr<VorbisStream> decoder;
    long long durationMs = 0;
    bool loop;
    float gain;
    const bool& muted; // the backend's (muteOutput)
    float pitch = 1;
    WAVEFORMATEX format{};
    unsigned capacity = 0;              // frames in a buffer
    std::unique_ptr<WaveOutput> output; // none: no device
    uint64_t cursor = 0;                // the file's frame of `current`
    double heard = 0;                   // the file's frame that sounded at heardAt
    long long heardAt;
    bool ended = false;                 // the device has every frame
    bool over = false;                  // and has played it
    std::vector<int16_t> cache, current, following;
    size_t cacheRead = 0, cacheFrames = 0;
    double fraction = 0;
    bool started = false, currentValid = false, followingValid = false;
};

// GLMediaPlayer.java semantics over WaveOut voices.
class WaveOutMediaBackend final : public RetailMediaBackend {
public:
    WaveOutMediaBackend(FileSystemBase& assets, RetailScenePoolTimer* clockSource)
        : assets(assets), clockSource(clockSource) {}
    ~WaveOutMediaBackend() override { stopAll(); }
    void playBig(unsigned id, float volume, bool loop) override
    {
        // playSoundBig: a started or paused player takes the new volume and
        // looping flag and keeps its position (MediaPlayer.start on a started
        // player is a no-op); a missing, stopped or completed (released)
        // player is loaded again from raw_NNN.ogg. Empty retail slots are in
        // loadSoundBig's skip list and never play.
        const auto voice = voices.find(id);
        if (voice != voices.end() && !voice->second->output && !suspendedAt) voice->second->count(now());
        if (voice != voices.end() && !voice->second->ended) {
            voice->second->gain = supportedGain(volume);
            voice->second->loop = loop;
            stamp(id, *voice->second);
            return;
        }
        if (voice != voices.end()) erase(voice);
        auto created = std::make_unique<Voice>(assets, id, loop, volume, muted, now());
        if (!created->decoder->frameCount()) return;
        created->output = outputs.open(created->format);
        if (!pumpVoice(*created)) return;
        stamp(id, *created);
        voices.emplace(id, std::move(created));
    }
    void setVolumeBig(unsigned id, float volume) override
    {
        const auto voice = voices.find(id);
        if (voice != voices.end()) voice->second->gain = supportedGain(volume);
    }
    void stopBig(unsigned id) override
    {
        // A live player resets durationPlay; a completed one was already released.
        const auto voice = voices.find(id);
        if (voice == voices.end()) return;
        erase(voice);
        clock[id].duration = -1;
    }
    void stopAll() override
    {
        for (const auto& voice : voices) clock[voice.first].duration = -1;
        while (!voices.empty()) erase(voices.begin());
    }
    bool mediaPlaying(int id) const override
    {
        const auto entry = clock.find(id < 0 ? ~0u : static_cast<unsigned>(id));
        if (id < 0 || entry == clock.end()) return false;  // durationPlay starts at -1
        return now() - entry->second.begin < entry->second.duration;
    }
    void setPitch(unsigned id, float pitch) override
    {
        const auto voice = voices.find(id);
        if (voice != voices.end()) voice->second->setPitch(supportedPitch(pitch), suspendedAt.value_or(now()));
    }
    bool playing(unsigned id) const override { return voices.count(id) != 0; }
    float volume(unsigned id) const override
    {
        const auto voice = voices.find(id);
        return voice == voices.end() ? 0.f : voice->second->gain;
    }
    void pump() override
    {
        nextWaveOutFrame();
        if (suspendedAt) return;
        for (auto voice = voices.begin(); voice != voices.end();) {
            try {
                if (pumpVoice(*voice->second)) ++voice;
                else voice = erase(voice);
            } catch (...) {
                erase(voice);
                throw;
            }
        }
        if (outputs.lost()) findDevice();
    }
    void muteOutput() override { muted = true; }
    void suspendOutput() override
    {
        if (suspendedAt) return;
        suspendedAt = now();
        for (const auto& voice : voices) {
            if (voice.second->output) withDevice(*voice.second, [&] { voice.second->output->pause(); });
            else voice.second->count(*suspendedAt);
        }
    }
    void continueOutput() override
    {
        if (!suspendedAt) return;
        const auto away = now() - *std::exchange(suspendedAt, std::nullopt);
        for (auto& entry : clock) entry.second.begin += away;
        for (const auto& voice : voices) {
            voice.second->heardAt += away;
            if (voice.second->output) withDevice(*voice.second, [&] { voice.second->output->restart(); });
        }
    }

private:
    using Voices = std::map<unsigned, std::unique_ptr<Voice>>;
    Voices::iterator erase(Voices::iterator voice)
    {
        outputs.discard(std::move(voice->second->output));
        return voices.erase(voice);
    }
    // OG-762: a device that fails in `call` is lost, and its voice goes on without it.
    template <class Call> void withDevice(Voice& voice, const Call& call)
    {
        try {
            call();
        } catch (const WaveDeviceError& error) {
            outputs.lose(voice.lose(suspendedAt.value_or(now())), error);
        }
    }
    bool pumpVoice(Voice& voice)
    {
        withDevice(voice, [&] { voice.pump(now(), outputs.lost()); });
        return !voice.over;
    }
    // A voice a frame gets its device back; each goes on at its own place, so they stay together.
    void findDevice()
    {
        const auto waits = [](const auto& voice) { return !voice.second->output; };
        const auto waiting = std::find_if(voices.begin(), voices.end(), waits);
        auto output = outputs.poll(waiting == voices.end() ? nullptr : &waiting->second->format);
        if (!output) return;
        if (waiting != voices.end()) {
            waiting->second->resume(output, now());
            pumpVoice(*waiting->second);
        }
        outputs.discard(std::move(output));
        if (std::none_of(voices.begin(), voices.end(), waits)) outputs.returned(); // not when the new one failed at once
    }
    struct Clock {
        long long begin = -1;     // beginPlay
        long long duration = -1;  // durationPlay
    };
    // GLMediaPlayer's System.currentTimeMillis (isMediaPlaying, playSoundBig): the process's wall clock in
    // milliseconds. OG-411: a non-NULL clockSource (a smoke's simulated clock) replaces it; beginPlay and
    // durationPlay are only compared as differences, so its epoch does not matter.
    long long now() const
    {
        if (clockSource) return static_cast<long long>(clockSource->getRealTime());
        return std::chrono::duration_cast<std::chrono::milliseconds>(
            std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    void stamp(unsigned id, const Voice& voice)
    {
        auto& entry = clock[id];
        if (entry.duration == -1) entry.duration = voice.durationMs;
        entry.begin = now();
    }
    FileSystemBase& assets;
    RetailScenePoolTimer* clockSource;
    bool muted = false; // the voices read it: declared before them
    std::optional<long long> suspendedAt; // now() at suspendOutput
    WaveOutputs outputs;
    Voices voices;
    std::map<unsigned, Clock> clock;
};
}

// SoundManager::*Callback statics (0x35397d, 0x353901, 0x3538c9, 0x35384d,
// 0x35387d) as installed by Vehicle::RegisterCarSoundsCallbacks.
struct RetailAudio::Callbacks final : CarSoundCallbacks {
    explicit Callbacks(RetailAudio& audio) : audio(audio) {}
    bool isSoundPlaying(int id, int channel) override
    {
        // isSoundPlayingCallback 0x35397d: channel >= 0, then isSoundPlaying(int, int) 0x352c71
        // (soundSlots[id - base][channel]; resourceIdBase is 0 for the retail Res.array).
        return channel >= 0 && audio.isSoundPlaying(id, channel);
    }
    int play(int id, bool loop, float volume, float) override
    {
        // Volume is scaled by 0.01 and the effects volume, then playEx scales
        // again by its bus. The pitch only selects playEx's unused flag.
        const float scaled = volume * 0.01f;
        audio.play(static_cast<unsigned>(id), loop, scaled * audio.effectsPlaybackVolume);
        return 1;  // playEx returns true
    }
    void stop(int id, int channel) override
    {
        if (channel < 0) return;
        if (audio.flags & 2) audio.setVolumeBig(static_cast<unsigned>(id), 0.0f);
        audio.stop(static_cast<unsigned>(id));
    }
    void setPitch(int id, int channel, float) override
    {
        // setPitchCallback 0x35384d: channel >= 0 (0x35385a), SoundManager::getInstance, then
        // SoundManager::setPitch 0x352921: flag 2 (+0x38 bit 1, 0x35292a), soundSlots[_getSoundId(id)
        // 0x352875 = id - base (resourceIdBase +0x68 is 0 for the retail Res.array)][channel]
        // (0x352934..0x35293c); a populated slot gets CSound vt+0x24 (0x352946), which in the CSound
        // vtable 0x4ad6f8 is CSound::SetPitch 0x35091d, `bx lr`: the Android engine has no pitch, so
        // the gated slot read is the whole effect (as setSourcePos). The read keeps the original's
        // table bounds (.at throws where the original reads past the table).
        if (channel < 0) return;
        if (!(audio.flags & 2)) return;
        static_cast<void>(audio.slots.slot(id, channel));
    }
    void setVolume(int id, int channel, float volume) override
    {
        if (channel < 0) return;
        const float scaled = volume * 0.01f;
        if (audio.flags & 2) audio.setVolumeBig(static_cast<unsigned>(id), scaled * audio.effectsPlaybackVolume);
    }
    RetailAudio& audio;
};

// The Android CSound family has no backend (CSound::Play/Stop/SetVolume are
// empty stubs) and no caller allocates slots, so reaching the host means the
// slot table was populated outside the retail flow.
// OG-199 (K12): this is the production RetailSoundSlotHost of the world (the SoundManager's own).
// playerVolume is nativeSetVolumeBig. Every other row is a CSound virtual or a pool call of a slot
// _getReadySound 0x353095 installed, and that function (the only installer of a slot; the constructor
// 0x353525 builds the CSoundDataPool +0x18 / CStaticSoundsPool +0x08 / CMSWavPool +0x0c with 30
// entries each) has no caller in the Android library: no CSound exists, and RetailSoundSlots never
// reaches these rows in the retail flow. They throw, naming the call (the CSound / OpenAL pool port
// is not needed: AUDIO.md "MS-ADPCM is not needed").
struct RetailAudio::SlotHost final : RetailSoundSlotHost {
    explicit SlotHost(RetailAudio& audio) : audio(audio) {}
    [[noreturn]] static void unreachable(const char* call)
    {
        throw std::logic_error(std::string(call) + ": no CSound exists on Android (SoundManager::_getReadySound "
                               "0x353095, the only slot installer, has no caller).");
    }
    void stop(uint32_t, int) override { unreachable("CSound vt+0x0c Stop"); }
    void setVolume(uint32_t, float) override { unreachable("CSound vt+0x20 SetVolume"); }
    void update(uint32_t, int) override { unreachable("CSound vt+0x1c Update"); }
    void destroy(uint32_t) override { unreachable("CSound vt+0x04 deleting destructor"); }
    void resume(uint32_t) override { unreachable("CSound vt+0x14 Resume"); }
    uint32_t staticSound(int) override { unreachable("CStaticSoundsPool::GetStaticSound 0x353d0d"); }
    uint32_t streamingSound(int) override
    {
        unreachable("SoundManager::_getSoundData 0x352f4d + CStreamingPool::GetStreamingSound");
    }
    void releaseStatic(uint32_t) override { unreachable("CStaticSoundsPool::ReleaseStaticSound 0x353be5"); }
    void releaseStreaming(uint32_t) override
    {
        unreachable("CSoundDataPool::ReleaseSoundData 0x350ab5 + CStreamingPool::ReleaseStreamingSound");
    }
    void playerVolume(int id, float volume) override { audio.setVolumeBig(static_cast<unsigned>(id), volume); }
    RetailAudio& audio;
};

namespace {
std::vector<uint32_t> soundTypes(const std::vector<std::string>& names)
{
    std::vector<uint32_t> types;
    types.reserve(names.size());
    for (const auto& name : names) types.push_back(retailSoundEntryType(name));
    return types;
}
}

RetailAudio::RetailAudio(std::vector<std::string> resourceNames, std::unique_ptr<RetailMediaBackend> backend)
    : soundNames(std::move(resourceNames)), media(std::move(backend)), slots(soundTypes(soundNames)),
      callbacks(std::make_unique<Callbacks>(*this)), slotHost(std::make_unique<SlotHost>(*this))
{
    if (!media) throw std::invalid_argument("RetailAudio needs a media backend.");
}

RetailAudio::RetailAudio(FileSystemBase& assets, RetailScenePoolTimer* mediaClock)
    : RetailAudio(readRetailSoundIndex(assets), std::make_unique<WaveOutMediaBackend>(assets, mediaClock))
{
}

RetailAudio::~RetailAudio() = default;

void RetailAudio::play(unsigned id, bool loop, float volume, float pitch)
{
    // SoundManager::playEx 0x352b69.
    if (!(flags & 2)) return;
    if (id >= soundNames.size()) throw std::out_of_range("Retail sound id outside Res.array.");
    const float bus = (slots.type(static_cast<int>(id)) & RetailSoundType::music) ? playbackVolume : effectsPlaybackVolume;
    media->playBig(id, volume * bus, loop);
    if (pitch != 1) media->setPitch(id, pitch);
}

void RetailAudio::setSfxVolume(float volume)
{
    // 0x352bbd: clamp, then push the bare volume to every effect player.
    effectsPlaybackVolume = volume < 0.0f ? 0.0f : volume > 1.0f ? 1.0f : volume;
    if (!(flags & 2)) return;
    for (size_t id = 0; id < slots.size(); ++id)
        if (!(slots.type(static_cast<int>(id)) & RetailSoundType::music))
            setVolumeBig(static_cast<unsigned>(id), effectsPlaybackVolume);
}

void RetailAudio::setMusicVolume(float volume)
{
    // 0x352d29; the low-FPS music player is never created on Android.
    playbackVolume = volume < 0.0f ? 0.0f : volume > 1.0f ? 1.0f : volume;
    if (!(flags & 2)) return;
    for (size_t id = 0; id < slots.size(); ++id)
        if (slots.type(static_cast<int>(id)) & RetailSoundType::music)
            setVolumeBig(static_cast<unsigned>(id), playbackVolume);
}

void RetailAudio::setBusVolumes(float effects, float music)
{
    if (!std::isfinite(effects) || !std::isfinite(music)) throw std::invalid_argument("Invalid game audio volume.");
    setSfxVolume(effects);
    setMusicVolume(music);
}

void RetailAudio::beginCutscene()
{
    // 0x3533b9: the radio track is stopped before and after the mute pass; the
    // radio flag stays set, so the next update picks a new track.
    stopRadioTrack();
    cutsceneFlag = true;  // bIsInCutscene; endCutscene never clears it
    ++soundsPlaying;
    if (!(flags & 16)) {
        flags |= 16;
        slots.muteForCutscene(*slotHost);
    }
    stopRadioTrack();
}

void RetailAudio::endCutscene()
{
    // 0x352a55.
    if (!(flags & 16)) return;
    if (--soundsPlaying != 0) return;
    flags &= ~0x50u;
    slots.restoreAfterCutscene(*slotHost, radioTrack, flags & 1, flags & 256, playbackVolume, effectsPlaybackVolume);
}

void RetailAudio::playPriority(unsigned id, bool loop)
{
    // 0x3537cd: the end callback soundEndCallback 0x353821 is passed to playEx,
    // which ignores it on Android, so only explicit endCutscene calls close it.
    beginCutscene();
    play(id, loop, 1.0f);
}

void RetailAudio::playScriptCue(const CityAudioCue& cue)
{
    switch (cue.action) {
    case CityAudioAction::playOnce:
        play(cue.soundId, false);
        break;
    case CityAudioAction::playPriorityLoop:
        // The retail priority opcode stops these ambient sounds before playing its loop.
        stop(25);
        stop(14);
        playPriority(cue.soundId, true);
        break;
    case CityAudioAction::stop:
        stop(cue.soundId);
        break;
    }
}

void RetailAudio::playMissionCompletion(int playerContext)
{
    // Mission::end starts priority music and loops PlayerTest::getAmbientSound().
    stop(14);
    playPriority(25, false);
    if (playerContext == 0)
        play(101, true);
    else if (playerContext == 1)
        play(100, true);
}

float RetailAudio::mixGain(unsigned id) const
{
    return media->volume(id);
}

void RetailAudio::stop(unsigned id)
{
    if (flags & 2) media->stopBig(id);
}

bool RetailAudio::isSoundPlaying(int id) const
{
    // 0x352c3d: flag 2; any channel of soundSlots[id - base] whose GetStatus is 0 or 1.
    return (flags & 2) && slots.playing(id);
}

bool RetailAudio::isSoundPlaying(int id, int channel) const
{
    // 0x352c71: flag 2; soundSlots[id - base][channel] with GetStatus 0 or 1.
    return (flags & 2) && slots.playing(id, channel);
}

void RetailAudio::setSourcePos(int id, int channel, const std::array<float, 3>&) const
{
    // 0x35294d: flag 2, then soundSlots[id - base][channel]; a populated slot gets CSound vt+0x18
    // SetPosition 0x350905, which is `bx lr` (no CSound on Android has a position). The slot read
    // keeps the original's table bounds (.at throws where the original reads past the table).
    if (!(flags & 2)) return;
    static_cast<void>(slots.slot(id, channel));
}

void RetailAudio::setListenerPos(const std::array<float, 3>&, const std::array<float, 3>&,
                                 const std::array<float, 3>&) const
{
    // 0x352841: `bx lr`. The Android SoundManager has no listener (AUDIO.md "3D attenuation").
}

void RetailAudio::stopAll()
{
    // nativeStopAllSounds -> GLMediaPlayer.stopAllBig(-1).
    if (flags & 2) media->stopAll();
}

void RetailAudio::playLowFpsMusic(unsigned id, bool loop)
{
    // 0x352ba9.
    if (!(flags & 2)) return;
    if (id >= soundNames.size()) throw std::out_of_range("Retail sound id outside Res.array.");
    media->playBig(id, playbackVolume, loop);
}

void RetailAudio::stopLowFpsMusic()
{
    stopAll(); // 0x353361: the same flag test and nativeStopAllSounds
}

void RetailAudio::startSoundThread()
{
    // 0x2d446c. The first call also makes the SoundManager and registers it for the updates (0x2d4484..0x2d44ac), which
    // this object's owner does. The word is set last: with a missing or damaged file the music has not started.
    if (soundThread) return;
    playLowFpsMusic(mainMenuMusic, true);
    soundThread = true;
}

void RetailAudio::stopSoundThread()
{
    // 0x2d4440.
    if (!soundThread) return;
    stopLowFpsMusic();
    soundThread = false;
}

void RetailAudio::recreate()
{
    slots = RetailSoundSlots(soundTypes(soundNames));
    flags = 2;
    sfxVolume = 1;
    soundsPlaying = 0;
    cutsceneFlag = false;
    playBracket = false;
    carSounds.reset();
    v6Feed = {};
    v6Running = false;
    radioTrack = -1;
    radioStation = 0;
    schedule = {};
    radio.reset();
    // 0x2deb26 / 0x2deb2e: both setters push the bare bus volume to the players that still sound.
    setMusicVolume(playbackVolume);
    setSfxVolume(effectsPlaybackVolume);
}

void RetailAudio::setPitch(unsigned id, float pitch)
{
    media->setPitch(id, pitch);
}

void RetailAudio::setGain(unsigned id, float gain)
{
    setVolumeBig(id, gain);
}

void RetailAudio::update()
{
    media->pump();
}

void RetailAudio::update(double elapsedMs)
{
    // SoundManager::update 0x353175 converts elapsed with __aeabi_d2iz (0x3531f4, retail_libgcc.h:
    // NaN 0, saturating at +-2^31). For each sound index, a finished radio track (radio on, not paused)
    // replaces that index's slot pass with the next pick, played through playEx at volume 1.
    if (flags & 2) {
        const int elapsed = retailD2iz(elapsedMs);
        for (int id = 0; id < static_cast<int>(slots.size()); ++id) {
            if ((flags & 1) && !media->mediaPlaying(radioTrack) && !(flags & 128)) {
                radioTrack = static_cast<int32_t>(schedule.nextTrack(radioStation, radioController()));
                playBracket = true;  // 0x353282 / 0x35329e: +0x8c bracket around playEx
                play(static_cast<unsigned>(radioTrack), false, 1.0f);
                playBracket = false;
            } else {
                slots.updateRow(id, elapsed, *slotHost);
            }
        }
    }
    update();
}

void RetailAudio::pauseAllSounds()
{
    // 0x353349.
    if (!(flags & 2)) return;
    flags |= 128;
    media->stopAll();
}

void RetailAudio::resumeAllSounds()
{
    // 0x352dc9; resumeLowFpsMusic has no player on Android. Both tails of the
    // flag-64 test clear bit 64.
    if (!(flags & 2)) return;
    flags &= ~128u;
    slots.resumeAll(*slotHost, radioTrack, (flags & 256) != 0);
    flags &= ~64u;
}

void RetailAudio::attachRadio(RadioCatalog catalog, RetailIrrlichtRandomizer& random)
{
    radio = std::make_unique<RetailRadioStationController>(std::move(catalog), random);
}

RetailRadioStationController& RetailAudio::radioController()
{
    if (!radio) throw std::logic_error("The radio catalog is not attached to the SoundManager.");
    return *radio;
}

int32_t RetailAudio::getNumRadioStations() const
{
    return radio ? radio->stationCount() : 0;
}

void RetailAudio::stopRadioTrack()
{
    // stop(radioTrack, ...) 0x353375 -> nativeStopSoundBig; stopSoundBig ignores negative ids.
    if ((flags & 2) && radioTrack >= 0) media->stopBig(static_cast<unsigned>(radioTrack));
}

void RetailAudio::playRadio(int32_t station)
{
    // 0x352f21: nativePlaySoundBig(track, playbackVolume, false) directly (no
    // flag-2 gate and no bus scaling), then the radio flag.
    if (flags & 1) return;
    if (station != -1) radioStation = station;
    radioTrack = static_cast<int32_t>(schedule.nextTrack(radioStation, radioController()));
    media->playBig(static_cast<unsigned>(radioTrack), playbackVolume, false);
    flags |= 1;
}

void RetailAudio::stopRadio()
{
    // 0x353389.
    if (!(flags & 1)) return;
    stopRadioTrack();
    flags &= ~1u;
}

void RetailAudio::changeRadioStation(int32_t station)
{
    // 0x3539dd: the tuning cue becomes the radio track; the station's first
    // pick follows when the cue ends (update).
    if (!(flags & 1)) return;
    stopRadioTrack();
    radioTrack = 124;
    playBracket = true;  // 0x353a0c / 0x353a26: +0x8c bracket around playEx
    play(124, false, 1.0f);
    playBracket = false;
    radioStation = station;
}

void RetailAudio::lastRadioStation()
{
    // 0x353a35.
    if (!(flags & 1)) return;
    const int32_t station = radioStation - 1;
    changeRadioStation(station < 0 ? getNumRadioStations() - 1 : station);
}

void RetailAudio::nextRadioStation()
{
    // 0x353a55.
    if (!(flags & 1)) return;
    const int32_t station = radioStation + 1;
    changeRadioStation(station >= getNumRadioStations() ? 0 : station);
}

bool RetailAudio::playing(unsigned id) const
{
    return media->playing(id);
}

CarSoundCallbacks& RetailAudio::carSoundCallbacks()
{
    return *callbacks;
}

void RetailAudio::initCarSounds(RetailEngineSound engine, uint32_t gear)
{
    carSounds = std::make_unique<RetailCarSounds>(*callbacks);
    carSounds->init(retailEngineSoundSettings(engine, gear));
}

void RetailAudio::updateCarSounds(const CarSoundParameters& input)
{
    if (!carSounds) throw std::logic_error("Car sounds were not initialized.");
    carSounds->update(input);
}

void RetailAudio::updateV6Engine(bool running, int rpm, float)
{
    if (!carSounds) {
        initCarSounds(RetailEngineSound::v6Na, 0);
        v6Feed.configure(RetailEngineSound::v6Na, 0, 1);
    }
    if (running && !v6Running) v6Feed.startDriving();
    else if (!running && v6Running) v6Feed.stopDriving();
    v6Running = running;
    v6Feed.updateRpm(rpm, 0, *carSounds);
}
