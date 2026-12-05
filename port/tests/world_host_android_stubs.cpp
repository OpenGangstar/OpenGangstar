// OG-299: the host methods whose original callee is an Android stub, checked on their production owner
// (RetailAudio, the application SoundManager) against the original code:
//
//   CarSoundCallbacks::setPitch   setPitchCallback 0x35384d: `cmp r1, #0; blt` (channel < 0 returns before
//                                 SoundManager::getInstance), then SoundManager::setPitch 0x352921: flag 2
//                                 (+0x38 `lsls r2, r3, #0x1e; bmi`), soundSlots[id - base][channel], and a
//                                 populated slot's CSound vt+0x24 (CSound vtable 0x4ad6f8: CSound::SetPitch
//                                 0x35091d, `bx lr`). No GLMediaPlayer call and no SoundManager write.
//   RetailWorldLoadHost::initIPod / useIPodRadio / setPlaylist (RetailSessionHost forwards to RetailAudio):
//                                 SoundManager::initIPod 0x352815, useIPodRadio 0x352801, setPlaylist 0x35283d
//                                 are `bx lr`; canUseIPod 0x352811 / iPodIsInitialized 0x35281d answer 0 and
//                                 getPlaylistCount 0x352821 / getCurPlaylist 0x352835 answer -1 (`movs r0, #1;
//                                 rsbs r0, r0, #0`). Only useBuiltInRadio 0x352805 writes (+0x38 &= ~0x20).
//
// The executed-original rows of these callees are in tests/world_host_sound_original.inc (the "callbacks"
// sections: setPitchCallback over a populated slot writes nothing) and tests/retail_radio_original.inc
// (radio ops 15..26); this test adds the boundaries those traces do not reach: the channel gate before the
// slot read, the slot table's bounds, every slot status, and the iPod calls with the radio playing.
#include "retail_audio.h"
#include "retail_radio.h"
#include "retail_randomizer.h"

#include <cstdint>
#include <cstdio>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}

struct Media final : RetailMediaBackend {
    std::vector<std::string> rows;
    void playBig(unsigned id, float, bool) override { rows.push_back("playBig " + std::to_string(id)); }
    void setVolumeBig(unsigned id, float) override { rows.push_back("setVolumeBig " + std::to_string(id)); }
    void stopBig(unsigned id) override { rows.push_back("stopBig " + std::to_string(id)); }
    void stopAll() override { rows.push_back("stopAll"); }
    void setPitch(unsigned id, float) override { rows.push_back("setPitch " + std::to_string(id)); }
    bool mediaPlaying(int) const override { return false; }
    bool playing(unsigned) const override { return false; }
    float volume(unsigned) const override { return 0; }
    void pump() override {}
};

// The world_host_sound oracle's table: 274 entries, ids 0..52 music, the rest effects.
std::vector<std::string> names() {
    std::vector<std::string> result;
    char text[32];
    for (int id = 0; id < 274; ++id) {
        std::snprintf(text, sizeof text, id < 53 ? "m_track_%03d_wav" : "sfx_%03d_wav", id);
        result.push_back(text);
    }
    return result;
}
RadioCatalog radio17() {
    RadioCatalog catalog;
    for (int station = 0; station < 5; ++station)
        catalog.stations.push_back(RadioStationTracks{{17}, {17}, 0});
    catalog.ads = {17};
    return catalog;
}

struct World {
    Media *media;
    RetailAudio audio;
    RetailIrrlichtRandomizer random;
    World() : World(std::make_unique<Media>()) {}
    explicit World(std::unique_ptr<Media> backend) : media(backend.get()), audio(names(), std::move(backend)) {
        audio.attachRadio(radio17(), random);
    }
    struct State {
        std::uint32_t flags;
        std::int32_t track, station;
        bool operator==(const State &o) const { return flags == o.flags && track == o.track && station == o.station; }
    };
    State state() const { return {audio.managerFlags(), audio.radioTrackId(), audio.radioStationIndex()}; }
};

bool sameSlot(const RetailSoundSlot &a, const RetailSoundSlot &b) {
    return a.handle == b.handle && a.kind == b.kind && a.status == b.status && a.ready == b.ready;
}

std::size_t checks = 0;
void check(bool value, const std::string &message) {
    require(value, message);
    ++checks;
}

// CarSoundCallbacks::setPitch (RetailAudio::Callbacks, the callbacks Vehicle::RegisterCarSoundsCallbacks installs).
void setPitch() {
    // A populated slot of each CSound status (0 playing, 1 paused, 4 finished) and an empty one.
    for (int status : {-1, 0, 1, 4})
        for (int channel = 0; channel < 4; ++channel) {
            World w;
            check(w.audio.managerFlags() & 2, "SoundManager::init 0x352775 sets flag 2");
            auto &slot = w.audio.soundSlots().slot(160, channel);
            if (status >= 0) {
                slot.handle = 0x1000u + static_cast<std::uint32_t>(channel);
                slot.kind = RetailSoundSlot::Kind::streamingSound;
                slot.status = status;
            }
            const RetailSoundSlot before = slot;
            const auto state = w.state();
            for (float pitch : {0.5f, 1.0f, 1.5f})
                w.audio.carSoundCallbacks().setPitch(160, channel, pitch);
            const std::string what = "setPitch status " + std::to_string(status) + " channel " + std::to_string(channel);
            check(w.media->rows.empty(), what + ": CSound::SetPitch 0x35091d is `bx lr` (no GLMediaPlayer call)");
            check(sameSlot(slot, before), what + ": the slot is only read");
            check(w.state() == state, what + ": no SoundManager write");
        }
    // setPitchCallback 0x35385a: a negative channel returns before SoundManager::getInstance, so no slot is
    // read (an id past the table does not reach soundSlots).
    {
        World w;
        w.audio.carSoundCallbacks().setPitch(100000, -1, 1.5f);
        check(w.media->rows.empty(), "setPitchCallback channel -1 makes no call");
    }
    // SoundManager::setPitch 0x352934..0x35293c reads soundSlots[id - base][channel]: past the 274-entry
    // table or the 4 channels the original reads outside the arrays; the port's checked read throws there.
    for (const auto &[id, channel] : {std::pair{274, 0}, std::pair{160, 4}}) {
        World w;
        bool threw = false;
        try {
            w.audio.carSoundCallbacks().setPitch(id, channel, 1.5f);
        } catch (const std::out_of_range &) {
            threw = true;
        }
        check(threw, "setPitch(" + std::to_string(id) + ", " + std::to_string(channel) + ") reads past soundSlots");
    }
}

// RetailWorldLoadHost::initIPod / useIPodRadio / setPlaylist: RetailSessionHost forwards to these RetailAudio
// calls (GS3DStuff::load step 13 when MenuManager::getPlaylist 0x2e3ef1 > -2).
void iPod() {
    for (bool radio : {false, true})
        for (std::int32_t list : {-1, 0, 3}) {
            World w;
            if (radio)
                w.audio.playRadio(2);
            w.media->rows.clear();
            const auto state = w.state();
            w.audio.initIPod();
            w.audio.useIPodRadio();
            w.audio.setPlaylist(list);
            const std::string what = std::string(radio ? "radio" : "no radio") + " playlist " + std::to_string(list);
            check(w.media->rows.empty(), what + ": the Android iPod calls reach no GLMediaPlayer call");
            check(w.state() == state, what + ": the Android iPod calls write nothing (flag 32 stays clear)");
            check(!(w.audio.managerFlags() & 32), what + ": useIPodRadio 0x352801 does not set the iPod radio bit");
            check(!w.audio.canUseIPod() && !w.audio.iPodIsInitialized(), what + ": canUseIPod / iPodIsInitialized 0");
            check(w.audio.getPlaylistCount() == -1 && w.audio.getCurPlaylist() == -1,
                  what + ": getPlaylistCount / getCurPlaylist -1 (setPlaylist selected nothing)");
        }
}
} // namespace

int main() {
    try {
        setPitch();
        iPod();
    } catch (const std::exception &error) {
        std::cerr << "world_host_android_stubs: " << error.what() << '\n';
        return 1;
    }
    std::cout << "world_host_android_stubs: " << checks << " checks\n";
    return 0;
}
