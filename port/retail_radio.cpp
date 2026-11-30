#include "retail_radio.h"
#include "retail_audio.h"
#include "retail_randomizer.h"

#include "FileSystemBase.h"
#include "IFileStream.h"

#include <array>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
class RadioReader {
public:
    RadioReader(FileSystemBase& assets, const char* name)
        : file(assets.openResource(name)), name(name)
    {
        if (!file || file->size() > 64 * 1024) fail();
        limit = file->size();
    }

    uint32_t word()
    {
        std::array<unsigned char, 4> bytes{};
        if (file->tell() > limit || limit - file->tell() < bytes.size() ||
            file->read(bytes.data(), bytes.size()) != bytes.size()) fail();
        uint32_t value = 0;
        for (auto byte : bytes) value = value << 8 | byte;
        return value;
    }

    std::vector<uint32_t> tracks()
    {
        const auto count = word();
        if (!count || count > (limit - file->tell()) / 4) fail();
        std::vector<uint32_t> ids;
        ids.reserve(count);
        for (uint32_t i = 0; i < count; ++i) ids.push_back(word());
        return ids;
    }

    unsigned long long startRecord()
    {
        const auto size = word();
        const auto outer = limit;
        if (size > outer - file->tell()) fail();
        limit = file->tell() + size;
        return outer;
    }

    void finishRecord(unsigned long long outer)
    {
        if (file->tell() != limit) fail();
        limit = outer;
    }

    void finish()
    {
        const auto remaining = limit - file->tell();
        if (!remaining) return;
        std::array<unsigned char, 2> padding{};
        if (remaining != padding.size() || file->read(padding.data(), padding.size()) != padding.size() ||
            padding[0] != 0 || padding[1] != 0) fail();
    }

    [[noreturn]] void fail() const { throw std::runtime_error("Invalid retail radio resource " + name); }

private:
    std::unique_ptr<IFileStream> file;
    std::string name;
    unsigned long long limit = 0;
};

// The shared remove-at-index tail of the three select functions: the pick is
// rand() % remaining (__aeabi_idivmod, C remainder), then the later entries
// shift down by one and the capacity keeps the stale last word.
uint32_t take(std::vector<uint32_t>& queue, int32_t& remaining, const std::vector<uint32_t>& source,
              RetailIrrlichtRandomizer& random)
{
    if (!remaining) {
        // Refill from the station/ad list; the count comes from that list.
        for (size_t i = 0; i < source.size(); ++i) queue[i] = source[i];
        remaining = static_cast<int32_t>(source.size());
    }
    int32_t index = random.rand() % remaining;
    const auto picked = queue[static_cast<size_t>(index)];
    --remaining;
    for (; index < remaining; ++index) queue[static_cast<size_t>(index)] = queue[static_cast<size_t>(index) + 1];
    return picked;
}
}

RadioCatalog loadRetailRadio(FileSystemBase& assets)
{
    // RadioStationController::RadioStationController 0x352335: "./RadioStation.gmap"
    // (count, then per station a size-prefixed Structs::RadioStation: jingles,
    // songs, one more word) and "./RadioAds.array" (count, ids), big endian.
    RadioReader stations(assets, "RadioStation.gmap");
    const auto count = stations.word();
    if (!count || count > 256) stations.fail();
    RadioCatalog catalog;
    for (uint32_t i = 0; i < count; ++i) {
        const auto outer = stations.startRecord();
        auto jingles = stations.tracks();
        auto songs = stations.tracks();
        catalog.stations.push_back({std::move(jingles), std::move(songs), stations.word()});
        stations.finishRecord(outer);
    }
    stations.finish();
    RadioReader ads(assets, "RadioAds.array");
    catalog.ads = ads.tracks();
    ads.finish();
    return catalog;
}

RetailRadioStationController::RetailRadioStationController(RadioCatalog catalog, RetailIrrlichtRandomizer& randomizer)
    : source(std::move(catalog)), random(randomizer)
{
    if (source.stations.empty() || source.ads.empty())
        throw std::runtime_error("Radio catalog has no stations or advertisements.");
    for (const auto& station : source.stations) {
        if (station.songs.empty() || station.jingles.empty())
            throw std::runtime_error("Radio station has no songs or jingles.");
        queues.push_back({station.songs, static_cast<int32_t>(station.songs.size()), station.jingles,
                          static_cast<int32_t>(station.jingles.size())});
    }
    available = source.ads;
    remainingAds = static_cast<int32_t>(source.ads.size());
}

uint32_t RetailRadioStationController::selectRandomAd()
{
    return take(available, remainingAds, source.ads, random);
}

uint32_t RetailRadioStationController::selectRandomSong(int32_t station)
{
    auto& queue = queues.at(static_cast<size_t>(station));
    return take(queue.songs, queue.songsRemaining, source.stations[static_cast<size_t>(station)].songs, random);
}

uint32_t RetailRadioStationController::selectRandomJingle(int32_t station)
{
    auto& queue = queues.at(static_cast<size_t>(station));
    return take(queue.jingles, queue.jinglesRemaining, source.stations[static_cast<size_t>(station)].jingles, random);
}

void RetailRadioSchedule::resetFrequencies()
{
    // 0x3528ad: three song slots (0), one advertisement (1), two jingles (2).
    size_t index = 0;
    for (int32_t type = 0; type < 3; ++type)
        for (int32_t i = 0; i < playFrequencies[type]; ++i) frequencies[index++] = type;
    remaining = frequencyCount();
}

uint32_t RetailRadioSchedule::nextTrack(int32_t station, RetailRadioStationController& radio)
{
    // 0x352e61.
    if (!remaining) resetFrequencies();
    int32_t index = radio.randomizer().rand() % remaining;
    int32_t type = frequencies[static_cast<size_t>(index)];
    if (type == 2) {
        if (jingleBefore) {
            // No two jingles in a row: the last slot redraws from a full table,
            // and a jingle draw takes the next slot (wrapping) instead.
            if (remaining == 1) {
                resetFrequencies();
                index = radio.randomizer().rand() % remaining;
                type = frequencies[static_cast<size_t>(index)];
            }
            if (type == 2) {
                if (++index >= remaining) index = 0;
                type = frequencies[static_cast<size_t>(index)];
            }
            jingleBefore = false;
        } else {
            jingleBefore = true;
        }
    }
    --remaining;
    for (; index < remaining; ++index) frequencies[static_cast<size_t>(index)] = frequencies[static_cast<size_t>(index) + 1];
    switch (type) {
    case 0: return radio.selectRandomSong(station);
    case 1: return radio.selectRandomAd();
    default: return radio.selectRandomJingle(station);
    }
}

void RetailVehicleRadio::onCameraEnter(RetailAudio& audio, RetailVehicleRadioHost& host)
{
    // 0x30a379: nothing unless the radio is enabled (flags344 bit 23).
    if (!enabled) return;
    if (!started) {
        audio.playRadio(defaultStation);
        started = true;
    } else {
        audio.playRadio(savedStation);
    }
    host.hudHide();
    if (!host.inCinematic()) host.hudShow();
}

void RetailVehicleRadio::saveAndStopRadio(RetailVehicleRadioAudio& audio)
{
    // 0x309124: getInstance, +0xc4 = SoundManager +0x34; getInstance, stopRadio 0x353389.
    savedStation = audio.radioStationIndex();
    audio.stopRadio();
}

void RetailVehicleRadio::cleanupSounds(RetailAudio& audio, RetailVehicleRadioHost& host, bool playerDriving)
{
    // 0x3090e9.
    if (playerDriving) {
        struct Radio final : RetailVehicleRadioAudio {
            RetailAudio& audio;
            explicit Radio(RetailAudio& a) : audio(a) {}
            int32_t radioStationIndex() override { return audio.radioStationIndex(); }
            void stopRadio() override { audio.stopRadio(); }
        } radio(audio);
        saveAndStopRadio(radio);
        audio.stop(123);
        audio.stop(106);
        carSoundMode = 2;
        host.updateCarSounds();
    }
    if (sound119Playing) {
        audio.stop(119);
        sound119Playing = false;
    }
}

namespace {
struct NoVehicleHost final : RetailVehicleRadioHost {
    void hudHide() override {}
    void hudShow() override {}
    bool inCinematic() override { return false; }
    void updateCarSounds() override {}
};
NoVehicleHost noVehicleHost;
}

RadioPlayback::RadioPlayback(RetailAudio& audio, RadioCatalog catalog) : audio(audio)
{
    audio.attachRadio(std::move(catalog), retailApplicationRandomizer());
}

void RadioPlayback::start(size_t defaultStation)
{
    if (defaultStation >= static_cast<size_t>(audio.getNumRadioStations()))
        throw std::runtime_error("Invalid default vehicle radio station.");
    vehicle.enabled = true;
    vehicle.defaultStation = static_cast<int32_t>(defaultStation);
    vehicle.onCameraEnter(audio, noVehicleHost);
}

void RadioPlayback::stop()
{
    vehicle.cleanupSounds(audio, noVehicleHost, true);
}

void RadioPlayback::change(int direction)
{
    if (direction > 0) audio.nextRadioStation();
    else if (direction < 0) audio.lastRadioStation();
}

void RadioPlayback::update()
{
    audio.update(0.0);
}
