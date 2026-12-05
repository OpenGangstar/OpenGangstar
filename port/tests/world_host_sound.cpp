// OG-199 (cluster K12): RetailWorldSound, the production SoundManager part of the world hosts
// (world_host_sound.h), against original execution (tests/world_host_sound_original.inc,
// port/build/og199/og199_oracle.py).
//
// The oracle runs the original SoundManager::init / playEx / stop / isSoundPlaying (both) / setSourcePos /
// setListenerPos / playPriorityAudio / stopRadio, the five CarSounds callbacks and Weapon::playDrySound
// (the +0x8c bracket as a caller writes it) over a SoundManager of 274 entries (ids 0..52 music), and
// writes the GLMediaPlayer JNI calls and the SoundManager words after each call. Here every K12 row that
// reaches that original code runs on one RetailAudio over a recording RetailMediaBackend and must give
// the same rows: each bracketed row (the K14 / K17 / K18 / K16 / K21 / K04 / K30 / K08 facade rows) is
// replayed against the same oracle section, so all of them are checked to be the one original sequence.
//
//   world_host_sound_test              the oracle replay over the oracle's sound table
//   world_host_sound_test --assets D   the retail Res.array table (its classification must be the
//                                      oracle's: ids 0..52 music), the replay over it, every retail id
//                                      through the bracket, the radio catalogue through the radio pair,
//                                      and the radio host's HUD rows over a RetailWorldHud of huds.bsprite
#include "world_host_sound.h"

#include "IFileStream.h"
#include "filesystem.h"
#include "retail_hud.h"
#include "retail_sprite.h"
#include "world_host_hud.h"

#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct OracleRow {
    const char *section, *line;
};
const OracleRow oracle[] = {
#include "world_host_sound_original.inc"
};

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
}
std::string fmt(const char *format, ...) {
    char buffer[512];
    va_list args;
    va_start(args, format);
    std::vsnprintf(buffer, sizeof buffer, format, args);
    va_end(args);
    return buffer;
}
std::uint32_t bits(float value) {
    std::uint32_t b;
    std::memcpy(&b, &value, sizeof b);
    return b;
}
// GLMediaPlayer.stopSoundBig ignores a negative id (AUDIO.md "Priorities and cutscenes"): the original's
// stop(radioTrack = -1) reaches nativeStopSoundBig(-1), RetailAudio does not make that call.
bool javaNoOp(const std::string &row) { return row == "stopBig -1"; }
std::vector<std::string> oracleRows(const std::string &section) {
    std::vector<std::string> rows;
    bool found = false;
    for (const auto &row : oracle)
        if (section == row.section) {
            found = true;
            if (!javaNoOp(row.line))
                rows.push_back(row.line);
        }
    require(found, "no oracle rows for " + section);
    return rows;
}
std::size_t compared = 0;
void compare(const std::string &section, const std::string &replay, const std::vector<std::string> &rows) {
    const auto expected = oracleRows(section);
    if (rows != expected) {
        std::cerr << section << " (" << replay << ")\n  original:\n";
        for (const auto &r : expected)
            std::cerr << "    " << r << '\n';
        std::cerr << "  port:\n";
        for (const auto &r : rows)
            std::cerr << "    " << r << '\n';
        throw std::runtime_error("K12 mismatch: " + section + " (" + replay + ")");
    }
    compared += rows.size();
}

// The GLMediaPlayer JNI endpoints in the oracle's vocabulary; u140 is SoundManager +0x8c at the call.
struct Media final : RetailMediaBackend {
    std::vector<std::string> *rows = nullptr;
    const RetailAudio *audio = nullptr;
    void log(const std::string &row) {
        if (rows)
            rows->push_back(row);
    }
    void playBig(unsigned id, float volume, bool loop) override {
        log(fmt("playBig %u %08x %d u140=%d", id, bits(volume), loop ? 1 : 0, audio && audio->unknown140() ? 1 : 0));
    }
    void setVolumeBig(unsigned id, float volume) override { log(fmt("setVolumeBig %u %08x", id, bits(volume))); }
    void stopBig(unsigned id) override { log(fmt("stopBig %u", id)); }
    void stopAll() override { log("stopAll"); }
    void setPitch(unsigned, float) override { throw std::logic_error("the Android SoundManager has no pitch"); }
    bool mediaPlaying(int) const override { return false; }
    bool playing(unsigned) const override { return false; }
    float volume(unsigned) const override { return 0; }
    void pump() override {}
};

// The oracle's table: 274 entries, ids 0..52 m_ (0x440002), the rest effects (0x40002).
std::vector<std::string> oracleNames() {
    std::vector<std::string> names;
    for (int id = 0; id < 274; ++id)
        names.push_back(fmt(id < 53 ? "m_track_%03d_wav" : "sfx_%03d_wav", id));
    return names;
}
// Every station plays track 17 (a music id of the table), so the radio rows are deterministic.
RadioCatalog radio17() {
    RadioCatalog catalog;
    for (int station = 0; station < 5; ++station)
        catalog.stations.push_back(RadioStationTracks{{17}, {17}, 0});
    catalog.ads = {17};
    return catalog;
}

// One SoundManager (RetailAudio) and the session's K12 view over it. The HUD / ScriptManager / K08 rows
// are given per test.
struct World {
    std::vector<std::string> rows;
    Media *media;
    RetailAudio audio;
    RetailIrrlichtRandomizer random;
    RetailWorldHud *hud = nullptr;
    bool cinematic = false;
    RetailWorldSound sound{RetailWorldSoundOwners{
        audio,
        [this]() -> RetailWorldHud & {
            require(hud != nullptr, "no HUD in this case");
            return *hud;
        },
        [this]() { return cinematic; },
        []() -> RetailWorldVehicleScene & { throw std::logic_error("no K08 part in this case"); }}};
    explicit World(const std::vector<std::string> &names, float music = 0.8f, float effects = 0.8f)
        : World(names, std::make_unique<Media>(), music, effects) {}
    World(const std::vector<std::string> &names, std::unique_ptr<Media> backend, float music, float effects)
        : media(backend.get()), audio(names, std::move(backend)) {
        media->audio = &audio;
        audio.attachRadio(radio17(), random);
        audio.setMusicVolume(music);
        audio.setSfxVolume(effects);
        media->rows = &rows;
    }
    void slot(int id, int channel, int status) {
        auto &s = audio.soundSlots().slot(id, channel);
        s.handle = static_cast<std::uint32_t>(0x1000 + id * 4 + channel);
        s.kind = RetailSoundSlot::Kind::streamingSound;
        s.status = status;
    }
    void radioOn(std::int32_t station) {
        audio.playRadio(station);
        rows.clear();
    }
    void state() {
        rows.push_back(fmt("= flags %u radioTrack %d radioStation %d u140 %d cutscene %d soundsPlaying %d",
                           audio.managerFlags(), audio.radioTrackId(), audio.radioStationIndex(),
                           audio.unknown140() ? 1 : 0, audio.inCutscene() ? 1 : 0, audio.cutsceneDepth()));
    }
};

std::string g(float v) { return fmt("%g", v); }

void replayOracle(const std::vector<std::string> &names) {
    // ---- init 0x352775: the RetailAudio constructor is SoundManager() + init (flag 2). init of flag
    // 0 or 2 gives 2; the oracle's 0x13 case (radio and cutscene bits before init) has no native state.
    for (int flags : {0, 2}) {
        World w(names);
        compare(fmt("init flags=%d", flags), "RetailAudio()", {fmt("= flags %u", w.audio.managerFlags())});
    }
    // ---- the bracketed playEx of every K12 row that makes it
    struct Row {
        const char *name;
        bool loops;
        std::function<std::int32_t(RetailWorldSound &, std::int32_t, bool)> call;
    };
    const std::vector<Row> bracketRows = {
        {"RetailWorldWeaponSound::playWeaponSound", false, [](auto &k, auto id, bool) { k.playWeaponSound(id); return 1; }},
        {"RetailWeaponHost::playSound", false, [](auto &k, auto id, bool) { k.weaponPlaySound(id); return 1; }},
        {"RetailCharacterHost::playSound", false, [](auto &k, auto id, bool) { k.characterPlaySound(id); return 1; }},
        {"RetailNpcSoundPart::playSound", false,
         [](auto &k, auto id, bool) { static_cast<RetailNpcSoundPart &>(k).playSound(id); return 1; }},
        {"RetailCharacterCombatHost::combatPlaySound", false, [](auto &k, auto id, bool) { k.combatPlaySound(id); return 1; }},
        {"RetailRocketHost::playSound", false, [](auto &k, auto id, bool) { k.rocketPlaySound(id); return 1; }},
        {"RetailRocketObjectHost::playSound", false, [](auto &k, auto id, bool) { k.rocketObjectPlaySound(id); return 1; }},
        {"RetailAiCombatSfxHost::playSound", false, [](auto &k, auto id, bool) { k.aiCombatPlaySound(id); return 1; }},
        {"RetailWorldAiSound::playCombatSfx", false, [](auto &k, auto id, bool) { k.playCombatSfx(id); return 1; }},
        {"RetailPlayerHost::playSound", true,
         [](auto &k, auto id, bool loop) { static_cast<RetailPlayerSoundPart &>(k).playSound(id, loop); return 1; }},
        {"RetailWorldMissionSound::play", true, [](auto &k, auto id, bool loop) { k.play(id, loop); return 1; }},
        {"RetailVehicleHost::playSound", true,
         [](auto &k, auto id, bool loop) { return k.vehiclePlaySound(id, loop, true); }},
        {"playBracketed", true, [](auto &k, auto id, bool loop) { return k.playBracketed(id, loop); }},
    };
    for (const auto &[music, effects] : {std::pair{0.8f, 0.8f}, std::pair{0.25f, 0.6f}}) {
        for (int id : {0, 52, 53, 129, 258, 273})
            for (int loop : {0, 1})
                for (const auto &row : bracketRows) {
                    if (loop && !row.loops)
                        continue;
                    World w(names, music, effects);
                    const auto result = row.call(w.sound, id, loop != 0);
                    w.rows.push_back(fmt("= ret %d", result));
                    w.state();
                    compare(fmt("bracket id=%d loop=%d music=%s effects=%s", id, loop, g(music).c_str(), g(effects).c_str()),
                            row.name, w.rows);
                }
        // Weapon::playDrySound 0x330a05 as the original caller brackets it.
        World w(names, music, effects);
        w.sound.playWeaponSound(258);
        w.state();
        compare(fmt("Weapon::playDrySound music=%s effects=%s", g(music).c_str(), g(effects).c_str()),
                "RetailWorldWeaponSound::playWeaponSound(258)", w.rows);
    }
    // ---- SoundManager::stop(id, channel, fade) 0x353375
    const std::vector<std::pair<const char *, std::function<void(RetailWorldSound &, std::int32_t)>>> stopRows = {
        {"RetailWorldMissionSound::stop", [](auto &k, auto id) { static_cast<RetailWorldMissionSound &>(k).stop(id); }},
        {"RetailPlayerHost::stopSound", [](auto &k, auto id) { k.stopSound(id); }},
        {"RetailVehicleSceneSound::stop", [](auto &k, auto id) { static_cast<RetailVehicleSceneSound &>(k).stop(id, -1, 0); }},
        {"RetailVehicleHost::stopSoundChannel", [](auto &k, auto id) { k.vehicleStopSoundChannel(id, 2, 1000); }},
    };
    for (int id : {0, 17, 241, 273})
        for (const auto &[name, call] : stopRows) {
            World w(names);
            call(w.sound, id);
            w.state();
            compare(fmt("stop id=%d", id), name, w.rows);
        }
    // ---- isSoundPlaying(int) 0x352c3d / (int, int) 0x352c71 (the CarSounds callback reads the latter)
    const std::vector<std::vector<std::array<int, 3>>> slotCases = {
        {}, {{5, 2, 0}}, {{5, 2, 1}}, {{5, 2, 4}}, {{5, 0, 4}, {5, 3, 1}}, {{5, 1, 2}}};
    auto slotText = [](const std::vector<std::array<int, 3>> &slots) {
        std::string text;
        for (const auto &s : slots)
            text += (text.empty() ? "" : ";") + fmt("%d,%d,%d", s[0], s[1], s[2]);
        return text.empty() ? std::string("-") : text;
    };
    for (const auto &slots : slotCases) {
        World w(names);
        for (const auto &s : slots)
            w.slot(s[0], s[1], s[2]);
        w.rows.push_back(fmt("any %d", w.sound.vehicleIsSoundPlaying(5) ? 1 : 0));
        for (int ch = 0; ch < 4; ++ch) {
            const bool viaCallback = w.sound.carSoundCallbacks().isSoundPlaying(5, ch);
            require(viaCallback == w.audio.isSoundPlaying(5, ch), "isSoundPlayingCallback 0x35397d is isSoundPlaying(int, int)");
            w.rows.push_back(fmt("channel %d %d", ch, w.audio.isSoundPlaying(5, ch) ? 1 : 0));
        }
        compare("isSoundPlaying slots=" + slotText(slots), "RetailVehicleHost::isSoundPlaying / CarSoundCallbacks", w.rows);
    }
    // ---- setSourcePos 0x35294d / setListenerPos 0x352841
    for (const auto &slots : std::vector<std::vector<std::array<int, 3>>>{{}, {{241, 1, 0}}, {{241, 1, 4}}})
        for (int ch : {0, 1}) {
            World w(names);
            for (const auto &s : slots)
                w.slot(s[0], s[1], s[2]);
            w.sound.vehicleSetSoundSourcePosition(241, ch, RetailVehiclePoint{100.5f, -20.25f, 3.0f});
            w.state();
            compare(fmt("setSourcePos slots=%s channel=%d", slotText(slots).c_str(), ch),
                    "RetailVehicleHost::setSoundSourcePosition", w.rows);
        }
    {
        World w(names);
        w.sound.setListener({1, 2, 3}, {4, 5, 6}, {0, 0, 1});
        w.state();
        compare("setListenerPos", "RetailCameraHost::setListener", w.rows);
    }
    // ---- playPriorityAudio(id, false) 0x3537cd (K30). The oracle's alreadyMuted case (flag 16 with
    // s_soundsPlaying 0) is no reachable state: beginCutscene sets both, endCutscene clears both.
    {
        World w(names);
        w.sound.playPriorityAudio(25);
        w.rows.push_back("= ret 1");
        w.state();
        compare("playPriorityAudio noRadio id=25", "RetailWorldMissionSound::playPriorityAudio", w.rows);
    }
    {
        World w(names);
        w.radioOn(0);
        w.sound.playPriorityAudio(25);
        w.rows.push_back("= ret 1");
        w.state();
        compare("playPriorityAudio radioTrack17 id=25", "RetailWorldMissionSound::playPriorityAudio", w.rows);
    }
    {
        World w(names);
        w.slot(7, 1, 0);
        w.slot(123, 0, 1);
        w.slot(60, 2, 0);
        w.sound.playPriorityAudio(224);
        w.rows.push_back("= ret 1");
        w.state();
        compare("playPriorityAudio mutedMusicSlot id=224", "RetailWorldMissionSound::playPriorityAudio", w.rows);
    }
    // ---- the K08 radio pair: SoundManager +0x34, stopRadio 0x353389
    for (bool on : {true, false}) {
        World w(names);
        w.radioOn(3);
        if (!on) {
            w.audio.stopRadio();
            w.rows.clear();
        }
        auto &k08 = static_cast<RetailVehicleSceneSound &>(w.sound);
        w.rows.push_back(fmt("radioStation %d", k08.radioStationIndex()));
        k08.stopRadio();
        w.state();
        compare(on ? "stopRadio on" : "stopRadio off", "RetailVehicleSceneSound radio pair", w.rows);
    }
    // ---- the CarSounds callbacks (the K08 part's carSoundCallbacks object)
    for (const auto &[music, effects] : {std::pair{0.8f, 0.8f}, std::pair{0.25f, 0.6f}}) {
        World w(names, music, effects);
        w.slot(160, 2, 1);
        auto &cb = w.sound.carSoundCallbacks();
        require(&cb == &w.audio.carSoundCallbacks(), "the K12 CarSounds callbacks are RetailAudio's");
        for (bool loop : {false, true}) {
            const int r = cb.play(160, loop, 75.0f, 1.0f);
            w.rows.push_back(fmt("= play %d", r));
        }
        w.rows.push_back(fmt("= play %d", cb.play(53, false, 100.0f, 0.0f)));
        for (int ch : {-1, 0, 2}) {
            cb.setVolume(160, ch, 50.0f);
            w.rows.push_back(fmt("= setVolume %d", ch));
            cb.setPitch(160, ch, 1.5f);
            w.rows.push_back(fmt("= setPitch %d", ch));
            w.rows.push_back(fmt("= isSoundPlaying %d %d", ch, cb.isSoundPlaying(160, ch) ? 1 : 0));
            cb.stop(160, ch);
            w.rows.push_back(fmt("= stop %d", ch));
        }
        w.state();
        compare(fmt("callbacks music=%s effects=%s", g(music).c_str(), g(effects).c_str()), "CarSoundCallbacks", w.rows);
    }
}

// nativeUnloadAllSounds 0x2d232d (a JNI call into Java, outside the library): RetailAudio::stopAll.
void unloadAll(const std::vector<std::string> &names) {
    World w(names);
    w.sound.unloadAllSounds();
    require(w.rows == std::vector<std::string>{"stopAll"}, "nativeUnloadAllSounds is GLMediaPlayer.unloadAllSounds");
}

// The RetailSoundSlotHost rows: playerVolume is nativeSetVolumeBig (the cutscene mute above); the CSound
// rows throw (no CSound exists on Android) when a populated slot reaches them.
void slotHost(const std::vector<std::string> &names) {
    World w(names);
    w.slot(9, 0, 4); // a finished slot: SoundManager::update releases it through the pool rows
    bool threw = false;
    try {
        w.audio.update(16.0);
    } catch (const std::logic_error &error) {
        threw = std::string(error.what()).find("_getReadySound 0x353095") != std::string::npos;
    }
    require(threw, "a CSound row of the Android slot host names the missing slot installer");
}

// ---- assets: the retail sound table, every id through the bracket, the radio catalogue, the HUD rows
RetailSprite hudSprite(ResourceFileSystem &files) {
    const std::unique_ptr<IFileStream> file(files.openResource("huds.bsprite"));
    require(file != nullptr, "huds.bsprite");
    return readRetailSprite(*file);
}
struct HudPlayer final : RetailWorldHudPlayer {
    std::optional<std::int32_t> vehicleMetatype() override { throw std::logic_error("walking HUD reads no vehicle"); }
};
struct HudControls final : RetailWorldHudControls {
    void analogStickMode(std::int32_t) override { throw std::logic_error("no HUD transition"); }
    void enableAccelerometer() override { throw std::logic_error("no driving HUD"); }
    void disableAccelerometer() override { throw std::logic_error("no driving HUD"); }
};

void assets(const std::filesystem::path &directory) {
    ResourceFileSystem files(directory, std::filesystem::temp_directory_path());
    const auto names = readRetailSoundIndex(files);
    require(names.size() == 274, "Res.array lists 274 sounds");
    std::size_t music = 0;
    for (std::size_t id = 0; id < names.size(); ++id) {
        const auto type = retailSoundEntryType(names[id]);
        require(type == (id < 53 ? 0x440002u : 0x40002u),
                "the retail classification is the oracle table's (ids 0..52 music): " + names[id]);
        music += (type & RetailSoundType::music) != 0;
    }
    require(music == 53, "53 retail music sounds");
    // The original executions over the retail table.
    const auto before = compared;
    replayOracle(names);
    std::cout << "retail table: " << compared - before << " original rows matched\n";
    // Every retail id through the K12 bracket: one playBig at the bus of its type, +0x8c set during it.
    for (const auto &[m, e] : {std::pair{0.8f, 0.8f}, std::pair{0.25f, 0.6f}}) {
        World w(names, m, e);
        for (int id = 0; id < 274; ++id) {
            w.rows.clear();
            w.sound.playWeaponSound(id);
            const float bus = id < 53 ? m : e;
            require(w.rows == std::vector<std::string>{fmt("playBig %d %08x 0 u140=1", id, bits(1.0f * bus))},
                    "retail id " + std::to_string(id) + " (" + names[id] + ") through the K12 bracket");
            require(!w.audio.unknown140(), "+0x8c cleared after the call");
        }
    }
    // The retail radio catalogue through the K08 pair and the K30 priority row.
    {
        World w(names);
        RetailIrrlichtRandomizer random;
        w.audio.attachRadio(loadRetailRadio(files), random);
        for (std::int32_t station = 0; station < w.audio.getNumRadioStations(); ++station) {
            w.audio.playRadio(station);
            const auto track = w.audio.radioTrackId();
            require(track >= 0 && track < 53, "a radio track is a music sound");
            auto &k08 = static_cast<RetailVehicleSceneSound &>(w.sound);
            require(k08.radioStationIndex() == station, "SoundManager +0x34 is the played station");
            w.rows.clear();
            k08.stopRadio();
            require(w.rows == std::vector<std::string>{fmt("stopBig %d", track)} && !w.audio.radioOn(),
                    "stopRadio 0x353389 stops the radio track and clears flag 1");
        }
    }
    // The radio host's HUD / ScriptManager rows over a RetailWorldHud of the retail sprite
    // (Vehicle::onCameraEnter 0x30a379 as RetailVehicleRadio runs it).
    {
        RetailSprite sprite = hudSprite(files);
        RetailHud hud{sprite};
        bool inCutscene = true;
        HudPlayer player;
        HudControls controls;
        RetailWorldHud worldHud{hud, inCutscene, player, controls};
        World w(names);
        w.hud = &worldHud;
        RetailIrrlichtRandomizer random;
        w.audio.attachRadio(loadRetailRadio(files), random);
        struct Host final : RetailVehicleRadioHost {
            RetailWorldSound &k12;
            explicit Host(RetailWorldSound &k) : k12(k) {}
            void hudHide() override { k12.radioHudHide(); }
            void hudShow() override { k12.radioHudShow(); }
            bool inCinematic() override { return k12.radioInCinematic(); }
            void updateCarSounds() override { throw std::logic_error("not reached by onCameraEnter"); }
        } host(w.sound);
        RetailVehicleRadio radio;
        radio.enabled = true;
        radio.defaultStation = 2;
        w.sound.radioHudShow();
        require(worldHud.isVisible() && !inCutscene, "CHudManager::show clears bIsInCutscene and shows");
        w.cinematic = true;
        radio.onCameraEnter(w.audio, host);
        require(!worldHud.isVisible() && w.audio.radioOn() && w.audio.radioStationIndex() == 2,
                "onCameraEnter in a cinematic: default station, the HUD stays hidden");
        w.audio.stopRadio();
        w.cinematic = false;
        radio.onCameraEnter(w.audio, host);
        require(worldHud.isVisible() && w.audio.radioOn(), "onCameraEnter outside a cinematic: hide, then show");
    }
    std::cout << "retail assets: 274 sounds (53 music), radio catalogue, HUD rows\n";
}
} // namespace

int main(int argc, char **argv) {
    try {
        const auto names = oracleNames();
        replayOracle(names);
        unloadAll(names);
        slotHost(names);
        std::cout << "world_host_sound: " << compared << " original rows matched\n";
        if (argc == 3 && std::string(argv[1]) == "--assets")
            assets(argv[2]);
        else if (argc != 1)
            throw std::runtime_error("usage: world_host_sound_test [--assets <retail data>]");
        return 0;
    } catch (const std::exception &error) {
        std::cerr << "world_host_sound: " << error.what() << '\n';
        return 1;
    }
}
