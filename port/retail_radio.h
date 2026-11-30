#pragma once
// The original radio (OG-165), the one radio implementation of the port:
//   RadioStationController (RadioStationController.cpp): ctor 0x352335 over
//     RadioStation.gmap / RadioAds.array (Structs::RadioStation::Read 0x3521d5),
//     selectRandomAd 0x352069, selectRandomJingle 0x3520c1, selectRandomSong 0x3522b1;
//   SoundManager's track scheduler: s_playFreqs {3, 1, 2}, _resetFrequencies 0x3528ad,
//     _getRadioTrack 0x352e61;
//   the Vehicle radio fields: onCameraEnter 0x30a379 and _cleanupSounds 0x3090e9.
// The SoundManager radio entry points (playRadio, stopRadio, changeRadioStation,
// last/nextRadioStation, the radio branch of update, the iPod/playlist calls) are
// RetailAudio members (retail_audio.h); they own radioTrack/radioStation/flags.
// Every random draw borrows the shared irr::os::Randomizer (the calls at 0x35208e,
// 0x352100, 0x3522f0, 0x352e70 and 0x352f08 are bl 0x1e07ec, the same function and
// seed word SpawnPoint uses). See AUDIO.md.

#include <cstddef>
#include <cstdint>
#include <functional>
#include <vector>

class FileSystemBase;
class RetailAudio;
class RetailIrrlichtRandomizer;

struct RadioStationTracks {
    std::vector<uint32_t> jingles;
    std::vector<uint32_t> songs;
    uint32_t identifier;  // Structs::RadioStation +16, read and never used
};

struct RadioCatalog {
    std::vector<RadioStationTracks> stations;
    std::vector<uint32_t> ads;
};

// The data RadioStationController's constructor reads. Unlike the original
// (which seeks over a size mismatch and divides by zero on an empty list) the
// loader rejects malformed or empty lists.
RadioCatalog loadRetailRadio(FileSystemBase& assets);

class RetailRadioStationController {
public:
    struct Queue {                       // StationQueue
        std::vector<uint32_t> songs;     // +0, capacity songCount
        int32_t songsRemaining = 0;      // +4
        std::vector<uint32_t> jingles;   // +8, capacity jingleCount
        int32_t jinglesRemaining = 0;    // +12
    };

    RetailRadioStationController(RadioCatalog catalog, RetailIrrlichtRandomizer& random);  // 0x352335
    uint32_t selectRandomAd();                      // 0x352069
    uint32_t selectRandomSong(int32_t station);     // 0x3522b1
    uint32_t selectRandomJingle(int32_t station);   // 0x3520c1
    int32_t stationCount() const { return static_cast<int32_t>(source.stations.size()); }
    RetailIrrlichtRandomizer& randomizer() const { return random; }

    const RadioCatalog& catalog() const { return source; }
    const std::vector<uint32_t>& availableAds() const { return available; }  // +4
    int32_t adsRemaining() const { return remainingAds; }                    // +12
    const Queue& queue(int32_t station) const { return queues.at(static_cast<size_t>(station)); }

private:
    RadioCatalog source;
    RetailIrrlichtRandomizer& random;
    std::vector<uint32_t> available;
    int32_t remainingAds = 0;
    std::vector<Queue> queues;
};

// SoundManager +64..+76: frequencyCount, frequenciesRemaining, trackFrequencies,
// previousJingle.
class RetailRadioSchedule {
public:
    static constexpr int32_t playFrequencies[3] = {3, 1, 2};  // s_playFreqs: song, ad, jingle
    RetailRadioSchedule() { resetFrequencies(); }             // SoundManager ctor 0x353525
    void resetFrequencies();                                   // 0x3528ad
    uint32_t nextTrack(int32_t station, RetailRadioStationController& radio);  // _getRadioTrack 0x352e61

    int32_t frequencyCount() const { return static_cast<int32_t>(frequencies.size()); }
    int32_t frequenciesRemaining() const { return remaining; }
    const std::vector<int32_t>& trackFrequencies() const { return frequencies; }
    bool previousJingle() const { return jingleBefore; }

private:
    std::vector<int32_t> frequencies = std::vector<int32_t>(playFrequencies[0] + playFrequencies[1] + playFrequencies[2]);
    int32_t remaining = 0;
    bool jingleBefore = false;
};

// The Vehicle radio fields and the two Vehicle methods that drive the
// SoundManager radio.
class RetailVehicleRadioHost {
public:
    virtual ~RetailVehicleRadioHost() = default;
    virtual void hudHide() = 0;              // Application::GetHudManager()->hide()
    virtual void hudShow() = 0;              // CHudManager::show
    virtual bool inCinematic() = 0;          // ScriptManager::isInCinematic
    virtual void updateCarSounds() = 0;      // Vehicle::UpdateCarSounds after carSoundMode = 2
};

// The SoundManager radio calls of Vehicle::_cleanupSounds 0x309124..0x309132 (SoundManager +0x34 and
// stopRadio 0x353389). RetailAudio answers them for cleanupSounds; the K08 world host part answers them
// over its K12 SoundManager dependency (world_host_vehicle_scene.h).
class RetailVehicleRadioAudio {
public:
    virtual ~RetailVehicleRadioAudio() = default;
    virtual int32_t radioStationIndex() = 0;  // SoundManager +0x34 (radioStation)
    virtual void stopRadio() = 0;             // SoundManager::stopRadio 0x353389
};

// The Vehicle's radio words. OG-193: RetailVehicle owns one (RetailVehicle::radio()); RadioPlayback's
// copy is the production stand-in of the vulkan.cpp call sites that OG-151 retires (AUDIO.md).
struct RetailVehicleRadio {
    bool enabled = false;          // flags344 bit 23 (0x800000); the driving radio toggle sets/clears it
    bool started = false;          // flags344 bit 24 (0x1000000)
    int32_t defaultStation = 0;    // Vehicle +0x128
    int32_t savedStation = 0;      // Vehicle +0xc4
    bool sound119Playing = false;  // Vehicle +0x319 (recovered as skidSoundPlaying; id 119 is sfx_car_fire_wav)
    int32_t carSoundMode = 0;      // Vehicle +0x1c0

    // 0x30a379: the first entry plays the default station, later ones the saved one.
    void onCameraEnter(RetailAudio& audio, RetailVehicleRadioHost& host);
    // 0x3090e9: playerDriving is `driver == PlayerTest::GetPlayer()`.
    void cleanupSounds(RetailAudio& audio, RetailVehicleRadioHost& host, bool playerDriving);
    // 0x309124..0x309132, the player-driving radio statements of cleanupSounds: savedStation =
    // SoundManager +0x34, then stopRadio.
    void saveAndStopRadio(RetailVehicleRadioAudio& audio);
};

// Production adapter for the vulkan.cpp call sites (start/stop/change/update)
// until they bind RetailAudio and RetailVehicleRadio directly (AUDIO.md). It is
// no separate player: start/stop are the Vehicle methods, change is the driving
// next-station button / radio swipe, update is SoundManager::update.
class RadioPlayback {
public:
    // Attaches the catalog to `audio` over the application's Randomizer.
    RadioPlayback(RetailAudio& audio, RadioCatalog catalog);
    RadioPlayback(const RadioPlayback&) = delete;
    RadioPlayback& operator=(const RadioPlayback&) = delete;
    void start(size_t defaultStation);  // Vehicle::onCameraEnter (radio enabled)
    void stop();                        // Vehicle::_cleanupSounds (player driving)
    void change(int direction);         // nextRadioStation (> 0) / lastRadioStation (< 0)
    void update();                      // SoundManager::update(0): slot pass and radio branch

private:
    RetailAudio& audio;
    RetailVehicleRadio vehicle;
};
