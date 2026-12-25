#pragma once

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

#include "retail_radio.h"

class FileSystemBase;
class RetailScenePoolTimer;
struct CityAudioCue;

std::string retailSoundPath(unsigned id);
std::vector<std::string> readRetailSoundIndex(FileSystemBase& assets);

// SoundManager::SoundManager 0x353525 classifies every Res.array resource name.
namespace RetailSoundType {
constexpr uint32_t memory = 0x1;            // StaticSound pool
constexpr uint32_t streaming = 0x2;         // StreamingSound pool
constexpr uint32_t swav = 0x20000;          // "_swav" suffix: CSoundDataPool raw entry
constexpr uint32_t wav = 0x40000;           // "_wav" suffix: CSoundDecoderMSWAV
constexpr uint32_t preload = 0x100000;      // allocBuffers 0x353051 decodes these up front
constexpr uint32_t music = 0x400000;        // "m_" prefix: music volume, cutscene muting
constexpr uint32_t memoryPrefix = 0x300001; // "mem_" prefix
constexpr uint32_t musicPrefix = 0x400002;  // "m_" prefix
constexpr uint32_t effect = 0x2;            // every other name
}
uint32_t retailSoundEntryType(std::string_view resourceName);
// SoundManager::isRestrictedSfx 0x352979.
bool retailRestrictedSfx(int id);

// SoundManager's per-sound channel table (soundSlots[id][4], soundEntries[id]).
// Only SoundManager::_getReadySound 0x353095 installs a CSound and it has no
// caller in the Android library, so the retail table stays empty; the
// algorithms are ported for parity and run against an explicit host.
struct RetailSoundSlot {
    enum class Kind { staticSound, streamingSound, other };
    uint32_t handle = 0;  // host-owned CSound identity; 0 means empty
    Kind kind = Kind::other;
    int status = 0;       // CSound+0x10: 0 playing, 1 paused, 4 finished
    bool ready = false;   // CSound+9, tested by _getReadySound
};

class RetailSoundSlotHost {
public:
    virtual ~RetailSoundSlotHost() = default;
    virtual void stop(uint32_t sound, int fadeMs) = 0;           // CSound vtable +0x0c
    virtual void setVolume(uint32_t sound, float volume) = 0;    // CSound vtable +0x20
    virtual void update(uint32_t sound, int elapsedMs) = 0;      // CSound vtable +0x1c
    virtual void destroy(uint32_t sound) = 0;                    // CSound vtable +0x04
    virtual void resume(uint32_t sound) = 0;                     // CSound vtable +0x14 (Resume)
    virtual uint32_t staticSound(int id) = 0;                    // CStaticSoundsPool::GetStaticSound
    virtual uint32_t streamingSound(int id) = 0;                 // _getSoundData + GetStreamingSound, 0 on failure
    virtual void releaseStatic(uint32_t sound) = 0;              // CStaticSoundsPool::ReleaseStaticSound
    virtual void releaseStreaming(uint32_t sound) = 0;           // ReleaseSoundData + ReleaseStreamingSound
    virtual void playerVolume(int id, float volume) = 0;         // nativeSetVolumeBig
};

class RetailSoundSlots {
public:
    explicit RetailSoundSlots(std::vector<uint32_t> types);
    size_t size() const { return types.size(); }
    uint32_t type(int id) const { return types.at(id); }
    void setType(int id, uint32_t value) { types.at(id) = value; }
    int entryChannel(int id) const { return channels.at(id); }
    void setEntryChannel(int id, int channel) { channels.at(id) = channel; }
    RetailSoundSlot& slot(int id, int channel) { return rows.at(id).at(channel); }
    const RetailSoundSlot& slot(int id, int channel) const { return rows.at(id).at(channel); }

    int readySound(int id, RetailSoundSlotHost& host);                      // 0x353095
    void update(int elapsedMs, RetailSoundSlotHost& host);                  // slot pass of 0x353175
    void updateRow(int id, int elapsedMs, RetailSoundSlotHost& host);       // one sound index of that pass
    void resumeAll(RetailSoundSlotHost& host, int radioTrack, bool musicDisabled);  // slot pass of 0x352dc9
    void muteForCutscene(RetailSoundSlotHost& host) const;                  // slot pass of 0x3533b9
    void restoreAfterCutscene(RetailSoundSlotHost& host, int radioTrack, bool radioOn, bool musicDisabled,
                              float musicVolume, float effectsVolume) const; // slot pass of 0x352a55
    bool playing(int id, int channel) const;                                // 0x352c71
    bool playing(int id) const;                                             // 0x352c3d
    int allocated() const;                                                  // 0x352845
    int active() const;                                                     // 0x352cad

private:
    std::vector<uint32_t> types;
    std::vector<int> channels;
    std::vector<std::array<RetailSoundSlot, 4>> rows;
};

// CarSounds data (CarSoundCallbacks.h). Gains are 0..100 as in retail.
struct CarSoundParameters {
    int mode = 0;          // 1 driving, 2 stop everything
    bool trigger = false;  // Vehicle::startDriving engine start request
    int rpm = 0;
    int load = 0;
    uint32_t gear = 0;
    float scale = 1;
    int rpmCopyA = 0;      // secondary/auxiliary turbo RPM when useRpmCopyA
    int rpmCopyB = 0;      // primary turbo RPM
};

struct CarSoundSample {
    int id;
    int referenceRpm;
    int lowerRpm;
    int upperRpm;
};

struct CarSoundSettings {
    int maximumRpm = 0;
    int initialRpm = 0;
    int initialLoad = 0;
    uint32_t initialGear = 0;
    uint32_t neutralGear = 0;   // unknownGear16
    uint32_t firstGear = 0;     // unknownGear20
    std::vector<CarSoundSample> onEngine;
    float onEngineGain = 0;
    std::vector<CarSoundSample> offEngine;
    float offEngineGain = 0;
    bool rumbleEnabled = false;
    bool rumbleOffThrottleOnly = false;
    bool rumbleVariablePitch = false;
    int rumbleSoundId = 0;
    float rumbleVolume = 0;
    int rumbleReferenceRpm = 0;
    int rumbleRampEndRpm = 0;
    int rumbleMinimumRpm = 0;
    int rumbleMaximumRpm = 0;
    bool startupEnabled = false;
    int startupSound = 0;
    float startupGain = 0;
    bool clutchEnabled = false;
    int clutchSoundId = 0;
    float clutchVolume = 0;
    bool turboEnabled = false;
    bool useRpmCopyB = false;
    int turboInitialRpm = 0;
    bool useRpmCopyA = false;
    int secondaryTurboInitialRpm = 0;
    int turboSoundId = 0;
    float turboBasePitch = 0;
    int turboReferenceRpm = 0;
    float turboGain = 0;
    int turboMaximumRpm = 0;
    int turboMinimumRpm = 0;
    int secondaryTurboSoundId = 0;
    float secondaryTurboGain = 0;
    int secondaryTurboMaximumRpm = 0;
    int secondaryTurboMinimumRpm = 0;
    std::vector<int> auxiliaryTurboIds;
    std::vector<int> auxiliaryTurboThresholds;  // auxiliaryTurboIds.size() + 1 entries when useRpmCopyA
    float auxiliaryTurboGain = 0;
    bool filterRpm = false;
    float filterFrequency = 0;
};

// The four retail producers selected by vehicle data byte 176 in Vehicle's
// loader: 0 Init4CylNaSounds 0x308bb1, 1 InitV6naSounds 0x308999,
// 2 InitV6TurboSounds 0x308701, 3 InitV8Z06Sounds 0x30840d.
enum class RetailEngineSound { fourCylinderNa = 0, v6Na = 1, v6Turbo = 2, v8Z06 = 3 };
CarSoundSettings retailEngineSoundSettings(RetailEngineSound engine, uint32_t gear);

class CarSoundCallbacks {
public:
    virtual ~CarSoundCallbacks() = default;
    virtual bool isSoundPlaying(int id, int channel) = 0;
    virtual int play(int id, bool loop, float volume, float pitch) = 0;
    virtual void stop(int id, int channel) = 0;
    virtual void setPitch(int id, int channel, float pitch) = 0;
    virtual void setVolume(int id, int channel, float volume) = 0;
};

class RetailCarSounds {
public:
    explicit RetailCarSounds(CarSoundCallbacks& callbacks) : callbacks(&callbacks) {}
    void init(const CarSoundSettings& settings);   // 0x35047d
    void update(const CarSoundParameters& input);  // 0x34fdf5
    void stopAllSounds();                          // 0x34f3a5
    void removeTurboSounds() { turboEnabled = false; }
    bool initialized() const { return engineSoundsEnabled; }

    struct Fade {
        float gain = 0;
        int remaining = 0;
        int state = 0;
    };
    struct Bank {
        std::vector<CarSoundSample> samples;
        std::vector<int> channels;
        float gain = 0;
        Fade fade;
        int active = 0;
    };
    // Init-written words (Vehicle::Init*Sounds binding, OG-157).
    int maximum() const { return maximumRpm; }
    int loadValue() const { return load; }
    int previousLoadValue() const { return previousLoad; }
    int margin() const { return rpmMargin; }
    uint32_t gear() const { return soundGear; }
    uint32_t previousGearValue() const { return previousGear; }
    uint32_t neutral() const { return neutralGear; }
    uint32_t first() const { return firstGear; }
    bool filtering() const { return filterRpm; }
    float frequency() const { return filterFrequency; }
    bool rumble() const { return rumbleEnabled; }
    bool startup() const { return startupEnabled; }
    bool startupPlayed() const { return startupTriggered; }
    int startupId() const { return startupSound; }
    int startupChannelValue() const { return startupChannel; }
    float startupVolume() const { return startupGain; }
    bool clutchSound() const { return clutchEnabled; }
    bool turbo() const { return turboEnabled; }
    int mode() const { return soundMode; }
    int filteredRpmValue() const { return rpm; }
    float filterState() const { return filteredRpm; }
    float filterInput() const { return rpmInputCoefficient; }
    float filterFeedback() const { return rpmFeedbackCoefficient; }
    bool clutch() const { return clutchTriggered; }
    const Bank& onBank() const { return on; }
    const Bank& offBank() const { return off; }
    int turboRpmValue() const { return turboRpm; }
    int secondaryTurboRpmValue() const { return secondaryTurboRpm; }
    int turboReference() const { return turboReferenceRpm; }
    int turboMaximum() const { return turboMaximumRpm; }
    int turboMinimum() const { return turboMinimumRpm; }
    int secondaryTurboMaximum() const { return secondaryTurboMaximumRpm; }
    int secondaryTurboMinimum() const { return secondaryTurboMinimumRpm; }
    float turboPitchBlend() const { return turboPitchMix; }
    const std::vector<int>& auxiliaryThresholds() const { return auxiliaryTurboThresholds; }

    // SoundFade::InitFadeGains 0x350381 for CarSounds::s_onOffCrossFadeDuration (4).
    static const std::vector<float>& fadeGains();
    static constexpr int crossFadeFrames = 4;
    static float interpolateLinear(int minimum, int maximum, int value, float lower, float upper);  // 0x34f361
    static float interpolateFlatEnded(int begin, int end, int value, float from, float to);        // 0x34fb61

private:
    static void startFade(Fade& fade, int state);  // 0x34f205
    static void updateFade(Fade& fade);            // 0x34f251
    int filterRpmValue(int value);                 // 0x34f2dd
    void setRpmFilterCoefficients(float frequency);  // 0x34ff89
    void updateEngineBank(Bank& bank);             // 0x34f555 / 0x34f785
    void updateRumble();                           // 0x34f9a5
    void updateStartup();                          // 0x34fa8d
    void updateClutch();                           // 0x34f515
    void updateTurbo();                            // 0x34fbf9

    CarSoundCallbacks* callbacks;
    int soundMode = 0;
    bool engineSoundsEnabled = false;
    int load = 0, previousLoad = 0, rpmMargin = 0;
    float masterVolume = 0;
    int maximumRpm = 0, rpm = 0;
    uint32_t soundGear = 0, previousGear = 0, neutralGear = 0, firstGear = 0;
    bool clutchTriggered = false, filterRpm = false;
    float filterFrequency = 0, filteredRpm = 0, rpmInputCoefficient = 0, rpmFeedbackCoefficient = 0;
    Bank on, off;
    bool rumbleEnabled = false, rumbleOffThrottleOnly = false, rumbleVariablePitch = false;
    int rumbleSoundId = 0, rumbleChannel = -1;
    float rumbleVolume = 0;
    int rumbleReferenceRpm = 0, rumbleRampEndRpm = 0, rumbleMinimumRpm = 0, rumbleMaximumRpm = 0;
    bool startupEnabled = false, startupTriggered = false;
    int startupSound = 0, startupChannel = -1;
    float startupGain = 0;
    bool clutchEnabled = false;
    int clutchSoundId = 0, clutchChannel = -1;
    float clutchVolume = 0;
    bool turboEnabled = false, useRpmCopyB = false, useRpmCopyA = false;
    int turboRpm = 0, secondaryTurboRpm = 0, turboSoundId = 0, turboChannel = -1;
    float turboPitchMix = 0;
    int turboReferenceRpm = 0;
    float turboGain = 0;
    int turboMaximumRpm = 0, turboMinimumRpm = 0;
    int secondaryTurboSoundId = 0, secondaryTurboChannel = -1;
    float secondaryTurboGain = 0;
    int secondaryTurboMaximumRpm = 0, secondaryTurboMinimumRpm = 0;
    std::vector<int> auxiliaryTurboIds, auxiliaryTurboChannels, auxiliaryTurboThresholds;
    float auxiliaryTurboGain = 0;
};

// Vehicle::UpdateCarSounds 0x30822d: derives CarSoundParameters from the
// vehicle's engine pitch speed. The vehicle simulation that produces
// enginePitchSpeed is not ported; callers pass it explicitly.
struct RetailVehicleSoundFeed {
    int mode = 0;                 // Vehicle+0x1c0: startDriving sets 1, _cleanupSounds sets 2
    bool trigger = false;         // Vehicle+0x1c4: startDriving sets true
    float soundMaximumSpeed = 0;  // Vehicle+0x1d8: vehicle data +160
    int soundMinimumRpm = 0;      // Vehicle+0x1c8
    int soundRpmRange = 0;        // Vehicle+0x1cc
    int loadCountdown = 0;        // Vehicle+0x1e4
    int loadDuration = 10;        // Vehicle+0x1e0, Vehicle constructor
    int previousLoad = 0;         // Vehicle+0x1dc
    int previousRpm = 0;          // Vehicle+0x1bc
    float previousGear = 0;       // Vehicle+0x1e8
    CarSoundParameters parameters;

    void configure(RetailEngineSound engine, uint32_t gear, float maximumSpeed);
    void startDriving() { mode = 1; trigger = true; }  // Vehicle::startDriving tail
    void stopDriving() { mode = 2; }                    // Vehicle::_cleanupSounds
    // Runs CarSounds::Update on `sounds` when mode is 1 or 2.
    void update(float enginePitchSpeed, uint32_t gear, RetailCarSounds& sounds);
    // The same load derivation for callers that already computed the sound RPM.
    void updateRpm(int rpm, uint32_t gear, RetailCarSounds& sounds);
};

// The JNI GLMediaPlayer bridge (jni_GLMediaPlayer.c): one Android
// MediaPlayer per sound id. The WaveOut backend implements the Java
// playSoundBig/setVolumeBig/stopSoundBig/stopAllBig semantics.
class RetailMediaBackend {
public:
    virtual ~RetailMediaBackend() = default;
    virtual void playBig(unsigned id, float volume, bool loop) = 0;  // nativePlaySoundBig
    virtual void setVolumeBig(unsigned id, float volume) = 0;        // nativeSetVolumeBig
    virtual void stopBig(unsigned id) = 0;                           // nativeStopSoundBig
    virtual void stopAll() = 0;                                      // nativeStopAllSounds
    virtual void setPitch(unsigned id, float pitch) = 0;             // port-only
    // nativeIsMediaPlaying -> GLMediaPlayer.isMediaPlaying: 0 <= id < total and
    // now - beginPlay[id] < durationPlay[id]. playSoundBig stamps beginPlay on
    // every start and durationPlay (getDuration) when it is -1; stopSoundBig of a
    // live player resets durationPlay to -1. A completed player is released, so
    // a later stop keeps the duration.
    virtual bool mediaPlaying(int id) const = 0;
    virtual bool playing(unsigned id) const = 0;
    virtual float volume(unsigned id) const = 0;
    virtual void pump() = 0;
    // Port-only: from now on every player's output is silence. Volumes, positions and the clock are not affected.
    virtual void muteOutput() { throw std::logic_error("This media backend has no output to mute."); }
    // Port-only (OG-724, CityRender without the focus): every player stands still where it is, and goes on from there. The
    // time between is no time of isMediaPlaying. Both throw std::runtime_error for a player whose device is gone, after
    // the others were handled; that player is dropped.
    virtual void suspendOutput() { throw std::logic_error("This media backend has no output to suspend."); }
    virtual void continueOutput() { throw std::logic_error("This media backend has no output to continue."); }
};

// SoundManager (Android build) over the GLMediaPlayer backend.
class RetailAudio {
public:
    // The WaveOut GLMediaPlayer backend. Its isMediaPlaying clock is System.currentTimeMillis, the process's
    // wall clock (the steady_clock); OG-411: a non-NULL mediaClock replaces it (a smoke's simulated clock, so
    // the radio's track ends, and SoundManager::update's Randomizer draws for the next track, are
    // reproducible). It must outlive the RetailAudio.
    explicit RetailAudio(FileSystemBase& assets, RetailScenePoolTimer* mediaClock = nullptr);
    // Res.array resource names in id order and an explicit media backend.
    RetailAudio(std::vector<std::string> resourceNames, std::unique_ptr<RetailMediaBackend> backend);
    ~RetailAudio();

    // SoundManager::playEx 0x352b69: gain = volume * music or effects volume.
    void play(unsigned id, bool loop, float volume = 1, float pitch = 1);
    // SoundManager::setSfxVolume 0x352bbd and setMusicVolume 0x352d29.
    void setBusVolumes(float effects, float music);
    void setSfxVolume(float volume);
    void setMusicVolume(float volume);
    // SoundManager::playPriorityAudio 0x3537cd: beginCutscene then playEx(id, loop, 1).
    void playPriority(unsigned id, bool loop);
    void beginCutscene();  // 0x3533b9
    void endCutscene();    // 0x352a55; retail callers GSFailure::update, Menus::Map::Update
    int cutsceneDepth() const { return soundsPlaying; }
    bool cutsceneActive() const { return (flags & 16) != 0; }
    bool inCutscene() const { return cutsceneFlag; }
    void disableMusic() { flags |= 256; }
    void enableMusic() { flags &= ~256u; }
    void playScriptCue(const CityAudioCue& cue);
    void playMissionCompletion(int playerContext);
    // SoundManager::stop 0x353375 -> nativeStopSoundBig.
    void stop(unsigned id);
    // SoundManager +0x8c (`unknown140`, cleared by the constructor 0x353590). The callers of playEx
    // set it to 1 for the call and back to 0 after it (OG-199: Weapon::playDrySound 0x330a05 and the
    // other world callers; changeRadioStation 0x3539dd and update 0x353175's radio pick do too). No
    // instruction of the Android library reads it.
    bool unknown140() const { return playBracket; }
    void setUnknown140(bool value) { playBracket = value; }
    // SoundManager::isSoundPlaying(int) 0x352c3d: flag 2, then any of the id's four channel slots with
    // CSound::GetStatus 0x3508f0 <= 1; isSoundPlaying(int, int) 0x352c71: that one channel.
    bool isSoundPlaying(int id) const;
    bool isSoundPlaying(int id, int channel) const;
    // SoundManager::setSourcePos 0x35294d: flag 2, then the slot's CSound vt+0x18 SetPosition 0x350905,
    // the empty Android stub (CSound has no 3D position on Android, AUDIO.md "3D attenuation").
    void setSourcePos(int id, int channel, const std::array<float, 3>& position) const;
    // SoundManager::setListenerPos 0x352841: `bx lr` on Android.
    void setListenerPos(const std::array<float, 3>& position, const std::array<float, 3>& lookAt,
                        const std::array<float, 3>& up) const;
    void stopAll();
    // ---- OG-679: the one SoundManager outlives the main menu and every game (AUDIO.md "Main menu, game and quit").
    // SoundManager::playLowFpsMusic 0x352ba9 (flag 2, nativePlaySoundBig at the music volume whatever the id's type) and
    // stopLowFpsMusic 0x353361 (flag 2, nativeStopAllSounds: every player stops, not the music alone).
    void playLowFpsMusic(unsigned id, bool loop);
    void stopLowFpsMusic();
    // Application::startSoundThread 0x2d446c (GSMainMenu::ctor) and stopSoundThread 0x2d4440 (GSMainMenu::dtor and
    // Application::Quit) over Application +0x98: the main menu's looped music 29, once per start.
    static constexpr unsigned mainMenuMusic = 0x1d;
    void startSoundThread();
    void stopSoundThread();
    bool soundThreadStarted() const { return soundThread; }
    // GS3DStuff::unload 0x2deaf2..0x2deb2e: SoundManager::clear 0x352750 deletes the SoundManager, init 0x352775 makes a
    // new one, and the two volumes read before are set again. The Java players are not the SoundManager's: what sounds
    // goes on. The radio catalog ends with it (attachRadio again), as do the car sounds and every flag.
    void recreate();
    // Port-only, for automated runs: this SoundManager's output is silent from now on, with every volume as it is.
    void muteOutput() { media->muteOutput(); }
    void suspendOutput() { media->suspendOutput(); }   // OG-724
    void continueOutput() { media->continueOutput(); } // OG-724
    // GLMediaPlayer.setVolumeBig: absolute player volume.
    void setGain(unsigned id, float gain);
    // Port-only backend capability; the Android SoundManager never changes pitch.
    void setPitch(unsigned id, float pitch);
    float mixGain(unsigned id) const;
    bool playing(unsigned id) const;
    // Pumps the WaveOut voices.
    void update();
    // SoundManager::update 0x353175 (slot pass and radio branch) plus voice pumping.
    void update(double elapsedMs);
    // SoundManager::pauseAllSounds 0x353349 (in-game menu) and resumeAllSounds 0x352dc9.
    void pauseAllSounds();
    void resumeAllSounds();

    // ---- radio (retail_radio.h). The SoundManager constructor builds the
    // RadioStationController member; attachRadio is that step, borrowing the
    // application's irr::os::Randomizer.
    void attachRadio(RadioCatalog catalog, RetailIrrlichtRandomizer& random);
    void playRadio(int32_t station);           // 0x352f21 (-1 keeps radioStation)
    void stopRadio();                          // 0x353389
    void changeRadioStation(int32_t station);  // 0x3539dd: stop, tuning cue 124
    void lastRadioStation();                   // 0x353a35
    void nextRadioStation();                   // 0x353a55
    int32_t getNumRadioStations() const;       // 0x35349d
    int32_t radioTrackId() const { return radioTrack; }          // SoundManager +48
    int32_t radioStationIndex() const { return radioStation; }   // SoundManager +52
    bool radioOn() const { return (flags & 1) != 0; }
    uint32_t managerFlags() const { return flags; }               // SoundManager +56
    const RetailRadioStationController* radioStations() const { return radio.get(); }
    const RetailRadioSchedule& radioSchedule() const { return schedule; }
    // iPod (Android build): 0x352801..0x35283d. Only useBuiltInRadio has an
    // effect (clears flag 32, the "iPod radio" bit Radio::show tests); nothing
    // on Android sets that bit. useIPodRadio 0x352801, initIPod 0x352815,
    // cleanupIPod 0x352819, getPlaylistName 0x352829 and setPlaylist 0x35283d
    // are `bx lr`: the build has no media library, canUseIPod 0x352811 and
    // iPodIsInitialized 0x35281d answer 0, the playlist queries -1. These
    // bodies are that no-media-library behaviour (tests/retail_radio.cpp ops
    // 15..26 compare them with the original's execution).
    void useIPodRadio() {}
    void useBuiltInRadio() { flags &= ~32u; }
    bool canUseIPod() const { return false; }
    void initIPod() {}
    void cleanupIPod() {}
    bool iPodIsInitialized() const { return false; }
    int32_t getPlaylistCount() const { return -1; }
    void getPlaylistName(int32_t, char*) const {}
    int32_t getPlaylistIndexFromString(const char*) const { return -1; }
    int32_t getCurPlaylist() const { return -1; }
    void setPlaylist(int32_t) {}
    // OG-395: SoundManager::isLowFpsMusicPlaying 0x352cfd reads the low-FPS music player at +0x28, which the
    // constructor 0x353552 and _cleanupLowFpsMusic 0x3527e0 only ever store NULL (the player is never created on
    // Android, see setMusicVolume): always false.
    bool isLowFpsMusicPlaying() const { return false; }

    uint32_t soundType(unsigned id) const { return slots.type(static_cast<int>(id)); }
    float musicVolume() const { return playbackVolume; }
    float effectsVolume() const { return effectsPlaybackVolume; }
    RetailSoundSlots& soundSlots() { return slots; }

    // SoundManager::*Callback statics installed by
    // Vehicle::RegisterCarSoundsCallbacks 0x3083a5.
    CarSoundCallbacks& carSoundCallbacks();
    // Explicit vehicle input: Vehicle's loader runs Init*Sounds once, then
    // CarSounds::Update runs over the retail callbacks.
    void initCarSounds(RetailEngineSound engine, uint32_t gear);
    void updateCarSounds(const CarSoundParameters& input);
    RetailCarSounds* carSoundState() { return carSounds.get(); }
    // V6 adapter for the city driver: maps running edges to startDriving and
    // _cleanupSounds and derives load from the RPM like Vehicle::UpdateCarSounds.
    // The `load` argument is not a retail input and is ignored.
    void updateV6Engine(bool running, int rpm, float load);

private:
    struct Callbacks;
    struct SlotHost;
    void setVolumeBig(unsigned id, float volume) { if (flags & 2) media->setVolumeBig(id, volume); }
    std::vector<std::string> soundNames;
    std::unique_ptr<RetailMediaBackend> media;
    RetailSoundSlots slots;
    uint32_t flags = 2;  // SoundManager::init 0x352775 sets bit 2
    float sfxVolume = 1;
    float playbackVolume = 0.8f;
    float effectsPlaybackVolume = 0.8f;
    int soundsPlaying = 0;
    bool cutsceneFlag = false;
    bool playBracket = false;  // SoundManager +0x8c
    bool soundThread = false;  // Application +0x98; not the SoundManager's: recreate keeps it
    std::unique_ptr<Callbacks> callbacks;
    std::unique_ptr<SlotHost> slotHost;
    std::unique_ptr<RetailCarSounds> carSounds;
    RetailVehicleSoundFeed v6Feed;
    bool v6Running = false;
    RetailRadioStationController& radioController();
    void stopRadioTrack();  // stop(radioTrack); GLMediaPlayer ignores the constructor's -1
    int32_t radioTrack = -1;
    int32_t radioStation = 0;
    RetailRadioSchedule schedule;
    std::unique_ptr<RetailRadioStationController> radio;
};
