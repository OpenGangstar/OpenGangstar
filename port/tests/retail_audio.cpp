#include "filesystem.h"
#include "script_program.h"
#include "retail_audio.h"
#include "retail_radio.h"
#include "retail_randomizer.h"
#include "vorbis_audio.h"

#include "IFileStream.h"

#include <chrono>
#include <iostream>
#include <map>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>

namespace {
// The sounds the session's vehicle doors play: Vehicle::openDoor plays 122 and Vehicle::closeDoor 0x313940 plays 113
// (retail_vehicle.cpp; the calls themselves are proved by tests/retail_vehicle.cpp).
constexpr int doorOpenSound = 122, doorCloseSound = 113;

void check(bool ok, const char* what)
{
    if (!ok) throw std::runtime_error(what);
}

void inventory(ResourceFileSystem& assets)
{
    // Every Res.array entry streams raw_NNN.ogg (GLMediaPlayer.loadSoundBig).
    const auto names = readRetailSoundIndex(assets);
    size_t vorbis = 0, empty = 0;
    for (unsigned id = 0; id < names.size(); ++id) {
        const std::unique_ptr<IFileStream> file(assets.openResource(retailSoundPath(id).c_str()));
        if (!file) throw std::runtime_error("Missing " + retailSoundPath(id));
        if (!file->size()) {
            ++empty;
            continue;
        }
        VorbisStream stream(*file);
        if (stream.channels() != 1 || stream.sampleRate() != 22050 || !stream.frameCount())
            throw std::runtime_error(retailSoundPath(id) + " is not mono 22050 Hz Vorbis.");
        ++vorbis;
    }
    check(names.size() == 274 && vorbis == 249 && empty == 25, "Retail audio inventory changed.");
    std::cout << "Retail audio: " << vorbis << " mono 22050 Hz Ogg Vorbis, " << empty << " empty slots.\n";
}

// OG-679: the calls that reach GLMediaPlayer, in order, and which players sound.
struct Recorder final : RetailMediaBackend {
    struct Player { float volume; bool loop; };
    explicit Recorder(std::string& log) : log(log) {}
    void playBig(unsigned id, float volume, bool loop) override
    {
        players[id] = {volume, loop};
        log += "play " + std::to_string(id) + (loop ? " loop" : "") + " " + std::to_string(int(volume * 100 + .5f)) + "; ";
    }
    void setVolumeBig(unsigned id, float volume) override
    {
        if (const auto player = players.find(id); player != players.end()) player->second.volume = volume;
    }
    void stopBig(unsigned id) override { players.erase(id); }
    void stopAll() override
    {
        players.clear();
        log += "stop all; ";
    }
    void setPitch(unsigned, float) override {}
    bool mediaPlaying(int id) const override { return id >= 0 && playing(unsigned(id)); }
    bool playing(unsigned id) const override { return players.count(id) != 0; }
    float volume(unsigned id) const override
    {
        const auto player = players.find(id);
        return player == players.end() ? 0.f : player->second.volume;
    }
    void pump() override {}
    std::string& log;
    std::map<unsigned, Player> players;
};

// The main menu, a game, its pause and the quit to the main menu on one SoundManager, as the original's calls reach it:
// GSMainMenu::ctor 0x2e302c, GSMainMenu::dtor 0x2e2fd2, GSInGameMenu 0x2e27a8, GS3DStuff::unload 0x2deaf2..0x2deb2e.
void menuAndGame(ResourceFileSystem& assets)
{
    std::string log;
    const auto expect = [&](const char* calls, const char* what) {
        if (log != calls) throw std::runtime_error(std::string(what) + ": \"" + log + "\", not \"" + calls + "\".");
        log.clear();
    };
    RetailAudio audio(readRetailSoundIndex(assets), std::make_unique<Recorder>(log));
    audio.setBusVolumes(0.5f, 0.25f);
    audio.stopSoundThread();
    expect("", "Application::stopSoundThread before the first start");
    audio.startSoundThread();
    audio.startSoundThread();
    expect("play 29 loop 25; ", "The main menu's music starts once, at the music volume");
    audio.play(214, false);
    log.clear();
    audio.stopSoundThread();
    expect("stop all; ", "Leaving the main menu stops every sound");
    check(!audio.playing(214) && !audio.playing(29) && !audio.soundThreadStarted(),
          "The New Game sound or the menu music outlived the main menu.");
    // stopLowFpsMusic of the splash has no such word.
    audio.playLowFpsMusic(29, true);
    audio.stopLowFpsMusic();
    expect("play 29 loop 25; stop all; ", "The splash music");

    // The game: a paused radio and a cutscene, then the quit to the main menu with the button's sound still playing.
    RetailIrrlichtRandomizer random;
    audio.attachRadio(loadRetailRadio(assets), random);
    audio.playRadio(2);
    audio.beginCutscene();
    audio.initCarSounds(RetailEngineSound::v6Na, 0);
    audio.setUnknown140(true);
    audio.pauseAllSounds();
    audio.setBusVolumes(0.75f, 0.6f);
    audio.play(214, false, 0.5f);
    log.clear();
    audio.recreate();
    expect("", "SoundManager::clear and init make no player call");
    check(audio.playing(214) && audio.mixGain(214) == 0.75f,
          "A sound that plays while the SoundManager is made again goes on, at the bus volume the setters push.");
    check(audio.managerFlags() == 2 && !audio.radioOn() && audio.radioTrackId() == -1 && audio.radioStationIndex() == 0 &&
              !audio.radioStations() && audio.cutsceneDepth() == 0 && !audio.inCutscene() && !audio.carSoundState() &&
              !audio.unknown140(),
          "The new SoundManager kept a word of the old one.");
    check(audio.effectsVolume() == 0.75f && audio.musicVolume() == 0.6f, "GS3DStuff::unload sets the two volumes again.");
    audio.update(33.0); // no radio track is picked without a radio
    audio.startSoundThread();
    expect("play 29 loop 60; ", "The main menu's music after the quit");
    audio.recreate();
    check(audio.soundThreadStarted(), "Application +0x98 is not the SoundManager's.");
    bool refused = false;
    try {
        audio.muteOutput();
    } catch (const std::logic_error&) {
        refused = true;
    }
    check(refused, "A backend without an output answered muteOutput.");
    for (const auto call : {&RetailAudio::suspendOutput, &RetailAudio::continueOutput}) { // OG-724
        refused = false;
        try {
            (audio.*call)();
        } catch (const std::logic_error&) {
            refused = true;
        }
        check(refused, "A backend without an output answered suspendOutput or continueOutput.");
    }
    std::cout << "Main menu music, game start, pause and quit on one SoundManager passed.\n";
}
}

int wmain(int argc, wchar_t** argv)
try {
    const bool callsOnly = argc == 3 && std::wstring(argv[2]) == L"--calls"; // no output device: retail_audio_calls
    if (argc != 2 && !callsOnly) {
        std::cerr << "Usage: retail_audio_test <extracted game data directory> [--calls]\n";
        return 2;
    }
    check(retailSoundPath(4) == "raw_004.ogg" && retailSoundPath(29) == "raw_029.ogg" &&
              retailSoundPath(273) == "raw_273.ogg",
          "The retail sound ID did not map to the expected resource.");

    ResourceFileSystem assets(argv[1]);
    inventory(assets);
    menuAndGame(assets);
    if (callsOnly) return 0;
    RetailAudio audio(assets);
    audio.muteOutput(); // the whole test is silent; the volumes below stay what they are
    audio.setBusVolumes(0, 0);

    // V6 adapter: startDriving -> InitV6naSounds startup 176 and the 180 idle
    // loop on the first frame; _cleanupSounds -> CarSounds::StopAllSounds.
    audio.updateV6Engine(true, 1000, 0);
    check(audio.playing(176) && audio.playing(180), "The retail V6 starter and idle loop did not play.");
    for (int i = 0; i < 12; ++i) audio.updateV6Engine(true, 1000 + 300 * i, 0);
    check(audio.playing(170) || audio.playing(179) || audio.playing(178) || audio.playing(172),
          "The V6 banks did not follow the RPM.");
    audio.updateV6Engine(false, 1000, 0);
    check(!audio.playing(176) && !audio.playing(180) && !audio.playing(170), "V6 loops survived engine shutdown.");

    audio.setBusVolumes(0.8f, 0.8f);
    for (const auto id : {doorOpenSound, doorCloseSound}) {
        audio.play(id, false, 0);
        check(audio.playing(id), "Retail door cue did not start muted playback.");
        audio.stop(id);
    }

    // GLMediaPlayer.playSoundBig on a started player keeps it and only takes
    // the new volume and loop flag.
    audio.play(225, true, 0);
    audio.play(225, false, 0.5f);
    check(audio.playing(225) && audio.mixGain(225) == 0.4f, "Replaying a started sound did not update its volume.");
    audio.setBusVolumes(0.5f, 0.25f);
    check(audio.mixGain(225) == 0.5f, "setSfxVolume did not push the effects volume to the player.");
    audio.play(4, true, 1);
    check(audio.mixGain(4) == 0.25f, "Music did not use the music volume.");
    audio.stopAll();

    // Priority audio: cutscene state without muting (the Android slot table is empty).
    audio.setBusVolumes(0, 0);
    audio.play(25, true);
    audio.play(14, true);
    audio.play(119, true);
    audio.playScriptCue({0, 29, CityAudioAction::playPriorityLoop});
    check(!audio.playing(25) && !audio.playing(14) && audio.playing(29) && audio.playing(119),
          "Scripted priority loop did not replace the ambient voices.");
    check(audio.cutsceneActive() && audio.cutsceneDepth() == 1, "Priority audio did not begin the cutscene.");
    audio.playScriptCue({0, 29, CityAudioAction::stop});
    check(!audio.playing(29) && audio.cutsceneActive(), "Stopping priority audio ended the cutscene.");
    audio.endCutscene();
    check(!audio.cutsceneActive() && audio.cutsceneDepth() == 0, "endCutscene did not close the cutscene.");
    audio.stopAll();

    audio.setBusVolumes(0.8f, 0.8f);
    RetailAudio slowAudio(assets);
    slowAudio.muteOutput();
    audio.play(doorCloseSound, false, 0, 2);
    slowAudio.play(doorCloseSound, false, 0, 0.5f);
    for (int i = 0; i < 200 && audio.playing(doorCloseSound); ++i) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        audio.update(10.0);
        slowAudio.update(10.0);
    }
    check(!audio.playing(doorCloseSound) && slowAudio.playing(doorCloseSound),
          "Port pitch did not change one-shot duration.");
    slowAudio.stop(doorCloseSound);
    audio.play(doorCloseSound, false, 0);
    check(audio.playing(doorCloseSound), "A completed one-shot did not reload.");
    audio.stopAll();
    std::cout << "Muted playback, player reuse, bus pushes and priority cutscene passed.\n";

    audio.setBusVolumes(0, 0);
    audio.play(14, true);
    audio.playMissionCompletion(0);
    check(!audio.playing(14) && audio.playing(25) && audio.playing(101) && !audio.playing(100),
          "Mission completion did not replace the old music and start street ambience.");
    audio.stop(25);
    audio.update();
    check(audio.playing(101), "Street ambience did not outlast the priority cue.");
    audio.stopAll();
    audio.playMissionCompletion(1);
    check(audio.playing(25) && audio.playing(100) && !audio.playing(101),
          "Mission completion did not select prison ambience in context 1.");
    audio.stopAll();
    audio.play(131, false, 0);
    check(!audio.playing(131), "An empty retail audio slot started playback.");
    audio.play(4, false, 0);
    audio.play(29, true, 0);
    for (int i = 0; i < 35; ++i) {
        audio.update();
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    check(audio.playing(4) && audio.playing(29), "A queued retail stream stopped prematurely.");
    audio.stop(4);
    check(!audio.playing(4) && audio.playing(29), "Stop affected the wrong stream.");
    audio.stop(29);
    check(!audio.playing(29), "The loop did not stop.");
    std::cout << "Muted WaveOut playback, concurrent voices, and stop passed.\n";

    // SoundManager radio over the wall-clock GLMediaPlayer.isMediaPlaying model.
    RetailIrrlichtRandomizer random;
    audio.attachRadio(loadRetailRadio(assets), random);
    audio.playRadio(2);
    check(audio.radioTrackId() == 46 && audio.playing(46), "The default retail station did not start its expected track.");
    audio.nextRadioStation();
    check(audio.radioStationIndex() == 3 && audio.radioTrackId() == 124 && !audio.playing(46) && audio.playing(124),
          "Changing station did not replace the previous track with tuning audio.");
    for (int i = 0; i < 600 && audio.radioTrackId() == 124; ++i) {
        audio.update(10.0);
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    const auto first = audio.radioTrackId();
    check(first != 124 && audio.playing(static_cast<unsigned>(first)), "The station did not advance after tuning audio finished.");
    audio.nextRadioStation();
    audio.nextRadioStation();
    check(audio.radioStationIndex() == 0, "Radio station did not wrap.");
    audio.stopRadio();
    check(!audio.playing(124) && !audio.radioOn(), "Radio did not stop.");
    audio.playRadio(-1);
    check(audio.radioStationIndex() == 0, "Radio did not retain the selected station.");
    audio.stopRadio();
    std::cout << "Muted radio start, tuning completion, wrap, stop, and station retention passed.\n";
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
