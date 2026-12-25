// OG-679 review: what the application's SoundManager really gives to the output device from the splash through the main menu,
// a game, its pause and the quit to the main menu. retail_audio.cpp is compiled here over a waveOut that plays into a
// buffer: every sample is compared with the decoded retail file, so a gap, a repeated or a cut buffer fails.
#include "windows_audio.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <memory>
#include <vector>

namespace output {
struct Device {
    std::deque<WAVEHDR*> queue;
    size_t read = 0;               // samples taken from queue.front()
    size_t start = 0;              // the output sample at which it opened
    std::vector<int16_t> samples;  // what it played, silence included
    std::vector<bool> written;     // false: the device had no buffer for that sample
    bool open = true;
    bool paused = false;
};
std::vector<std::unique_ptr<Device>> devices;
std::vector<int32_t> mix; // every open device's sum, one entry per sample
bool present = true;      // an output device exists
Device* gone = nullptr;   // its calls fail: the output device was unplugged

MMRESULT open(HWAVEOUT* handle, UINT, const WAVEFORMATEX* format, DWORD_PTR, DWORD_PTR, DWORD)
{
    if (!present) return MMSYSERR_BADDEVICEID;
    if (format->nChannels != 1 || format->nSamplesPerSec != 22050 || format->wBitsPerSample != 16) return WAVERR_BADFORMAT;
    devices.push_back(std::make_unique<Device>());
    devices.back()->start = mix.size();
    *handle = reinterpret_cast<HWAVEOUT>(devices.back().get());
    return MMSYSERR_NOERROR;
}
Device& of(HWAVEOUT handle) { return *reinterpret_cast<Device*>(handle); }
MMRESULT reset(HWAVEOUT handle)
{
    for (auto* header : of(handle).queue) header->dwFlags |= WHDR_DONE;
    of(handle).queue.clear();
    of(handle).read = 0;
    return MMSYSERR_NOERROR;
}
MMRESULT pause(HWAVEOUT handle)
{
    if (&of(handle) == gone) return MMSYSERR_NODRIVER;
    of(handle).paused = true;
    return MMSYSERR_NOERROR;
}
MMRESULT restart(HWAVEOUT handle)
{
    if (&of(handle) == gone) return MMSYSERR_NODRIVER;
    of(handle).paused = false;
    return MMSYSERR_NOERROR;
}
MMRESULT close(HWAVEOUT handle)
{
    if (!of(handle).open || !of(handle).queue.empty()) return WAVERR_STILLPLAYING;
    of(handle).open = false;
    return MMSYSERR_NOERROR;
}
MMRESULT prepare(HWAVEOUT, WAVEHDR* header, UINT)
{
    header->dwFlags = WHDR_PREPARED;
    return MMSYSERR_NOERROR;
}
MMRESULT unprepare(HWAVEOUT handle, WAVEHDR* header, UINT)
{
    const auto& queue = of(handle).queue;
    if (std::find(queue.begin(), queue.end(), header) != queue.end()) return WAVERR_STILLPLAYING;
    header->dwFlags &= ~WHDR_PREPARED;
    return MMSYSERR_NOERROR;
}
MMRESULT write(HWAVEOUT handle, WAVEHDR* header, UINT)
{
    if (!of(handle).open || !(header->dwFlags & WHDR_PREPARED)) return WAVERR_UNPREPARED;
    header->dwFlags = (header->dwFlags & ~WHDR_DONE) | WHDR_INQUEUE;
    of(handle).queue.push_back(header);
    return MMSYSERR_NOERROR;
}

void play(size_t count)
{
    const size_t first = mix.size();
    mix.resize(first + count);
    for (const auto& device : devices) {
        if (!device->open || device->paused) continue; // a paused player keeps its place
        for (size_t i = 0; i < count; ++i) {
            int16_t sample = 0;
            const bool has = !device->queue.empty();
            if (has) {
                auto* header = device->queue.front();
                sample = reinterpret_cast<const int16_t*>(header->lpData)[device->read++];
                if (device->read == header->dwBufferLength / sizeof(int16_t)) {
                    header->dwFlags = (header->dwFlags & ~WHDR_INQUEUE) | WHDR_DONE;
                    device->queue.pop_front();
                    device->read = 0;
                }
            }
            device->samples.push_back(sample);
            device->written.push_back(has);
            mix[first + i] += sample;
        }
    }
}
}

#define waveOutOpen output::open
#define waveOutReset output::reset
#define waveOutClose output::close
#define waveOutPrepareHeader output::prepare
#define waveOutUnprepareHeader output::unprepare
#define waveOutWrite output::write
#define waveOutPause output::pause
#define waveOutRestart output::restart
#include "../retail_audio.cpp"

#include "filesystem.h"
#include "menu_runtime.h"
#include "menu_swf.h"
#include "retail_menu.h"
#include "retail_random48.h"
#include "retail_randomizer.h"
#include "retail_text.h"

#include <filesystem>
#include <iostream>
#include <process.h>

namespace {
constexpr unsigned music = RetailAudio::mainMenuMusic, button = 214, ambient = 101;
constexpr size_t rate = 22050, queued = 8 * (rate / 30); // Voice::pump keeps eight buffers of 1/30 s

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

// `device` plays `file` from its first sample, without a gap, a repeat or a cut, up to `end` (output samples), at `gain`;
// from the sample `change` on at `later` (buffers that were queued before a volume change keep the old one).
void expectFile(const output::Device& device, const std::vector<int16_t>& file, bool loop, size_t end, float gain,
                const std::string& what, size_t change = SIZE_MAX, float later = 0)
{
    int loudest = 0;
    size_t changed = 0;
    for (size_t at = device.start; at < end; ++at) {
        const size_t i = at - device.start;
        require(i < device.samples.size(), what + ": the player closed after " + std::to_string(i) + " samples");
        const bool ended = !loop && i >= file.size();
        require(bool(device.written[i]) != ended, what + (ended ? ": a finished sound plays on" : ": no buffer") + " at sample " +
                                                std::to_string(i));
        if (ended) continue;
        const int16_t source = file[i % file.size()];
        const auto scaled = [&](float by) { return static_cast<int16_t>(double(source) * by); };
        const int16_t got = device.samples[i];
        const bool may = at >= change, must = change != SIZE_MAX && at >= change + queued + rate / 30;
        const bool old = got == scaled(gain), fresh = may && got == scaled(later);
        require(must ? fresh : old || fresh, what + ": sample " + std::to_string(i) + " is " + std::to_string(got) + ", not " +
                                                 std::to_string(scaled(must ? later : gain)));
        changed += must;
        loudest = std::max(loudest, std::abs(int(got)));
    }
    require(loudest > 500, what + " is silent");
    require(change == SIZE_MAX || changed > rate / 10, what + ": the volume change was not heard");
}

void menuOutput(const std::filesystem::path& root, const std::filesystem::path& saves)
{
    ResourceFileSystem files(root, saves);
    const auto theme = decode(files, music), click = decode(files, button), street = decode(files, ambient);
    RetailSimulatedClock clock;
    RetailAudio audio(files, &clock);
    audio.setBusVolumes(0.75f, 0.5f);

    size_t whole = 0; // the output is 22050 samples a second: 16 ms frames without drift
    double time = 0;
    const auto frame = [&](const auto& stream) {
        stream();
        clock.advance(16);
        time += 16;
        const auto next = size_t(time * rate / 1000);
        output::play(next - whole);
        whole = next;
    };
    const auto frames = [&](double seconds, const auto& stream) {
        for (int i = 0; i < int(seconds * 1000 / 16); ++i) frame(stream);
    };
    const auto now = [] { return output::mix.size(); };
    const auto silent = [&](size_t from, const char* what) {
        require(from < now(), std::string(what) + ": nothing was played");
        for (size_t i = from; i < now(); ++i) require(output::mix[i] == 0, std::string(what) + " is not silent");
    };
    const auto last = []() -> const output::Device& { return *output::devices.back(); };
    const auto count = [] { return output::devices.size(); };
    const auto nothing = [] {};
    const auto game = [&] { audio.update(16.0); };

    frames(1, nothing);
    silent(0, "The intro movie");

    // GSSplash::update 0x2e38d4 and 0x2e389a.
    audio.playLowFpsMusic(music, true);
    frames(3, game);
    require(count() == 1, "the splash opened one player");
    expectFile(last(), theme, true, now(), 0.5f, "The splash music");
    audio.stopLowFpsMusic();
    size_t mark = now();
    frames(0.5, nothing);
    silent(mark, "The splash after the tap");

    // GSMainMenu::ctor 0x2e302c: from the start of the file, over its loop point.
    std::map<uint16_t, std::string> exports;
    {
        const std::unique_ptr<IFileStream> stream(files.openResource("newmenu.swf"));
        require(stream != nullptr, "newmenu.swf");
        exports = readSwfSplash(*stream).exports;
    }
    RetailStringManager strings(files);
    strings.loadPack(0);
    strings.switchPack(0);
    MenuRuntime menu(files, exports, strings, false, &audio);
    const auto menuFrame = [&] { menu.advance(16); };
    require(count() == 2, "the main menu opened one player");
    const auto& theme1 = last();
    // The menu's own frames are slow to compute; the music alone streams in the same way over the loop point.
    frames(2, menuFrame);
    frames(double(theme.size()) / rate, [&] { audio.update(); });
    menu.menuHost().playSound(button);
    require(count() == 3, "the button opened its player");
    const auto& click1 = last();
    const size_t clickSeconds = click.size() / rate + 1;
    frames(double(clickSeconds), menuFrame);
    const size_t quieter = now();
    menu.soundManager().setMusicVolume(0.25f); // the volume options
    frames(1, menuFrame);
    require(now() - theme1.start > theme.size() + rate, "the music passed its loop point");
    expectFile(theme1, theme, true, now(), 0.5f, "The main menu's music", quieter, 0.25f);
    expectFile(click1, click, false, click1.start + std::min(click.size(), click1.samples.size()), 0.75f, "The button's sound");
    require(click1.samples.size() >= click.size(), "the button's sound was cut");
    require(count() == 3, "the menu opened no other player");

    // GSMainMenu::dtor 0x2e2fd2: the music and the button's sound end with the frame.
    menu.menuHost().playSound(button);
    frame(menuFrame);
    menu.enterGame();
    mark = now();
    frames(0.5, menuFrame);
    silent(mark, "The load of the game");

    // The game, GSInGameMenu's pause 0x2e27a8 with a menu sound, and the way back.
    RetailIrrlichtRandomizer random;
    audio.attachRadio(loadRetailRadio(files), random);
    audio.play(ambient, true);
    const auto& street1 = last();
    frames(2, game);
    expectFile(street1, street, true, now(), audio.mixGain(ambient), "The game's ambient sound");
    audio.playRadio(2);
    const auto& radio = last();
    const auto track = decode(files, unsigned(audio.radioTrackId()));
    frames(2, game);
    expectFile(radio, track, false, std::min(now(), radio.start + track.size()), 0.25f, "The radio");
    audio.pauseAllSounds();
    mark = now();
    frames(0.5, game);
    silent(mark, "The paused game");

    // GS3DStuff::unload's new SoundManager under the button of the quit question, then GSMainMenu::ctor.
    menu.menuHost().playSound(button);
    const auto& click2 = last();
    frame(game);
    audio.recreate();
    menu.enterMainMenu();
    const auto& theme2 = last();
    frames(double(clickSeconds) + 1, menuFrame);
    expectFile(theme2, theme, true, now(), 0.25f, "The music after the quit");
    require(click2.samples.size() >= click.size(), "the quit cut the button's sound");
    expectFile(click2, click, false, click2.start + click.size(), 0.75f, "The quit button's sound");

    // Each player is a stream of its own, compared above, so none wraps. Windows mixes them, as Android did, and limits the
    // sum where it passes 16 bits: that may happen for single samples only.
    int32_t peak = 0;
    size_t over = 0;
    for (const int32_t sample : output::mix) {
        peak = std::max(peak, std::abs(sample));
        over += std::abs(sample) > 32767;
    }
    std::cout << "Mixed " << now() / rate << " s of output, peak " << peak << ", " << over << " samples over 16 bits, "
              << output::devices.size() << " players.\n";
    require(over < rate / 100, "The players' sum is far too loud.");

    // A second game over the same SoundManager, then the automated runs' silence: the players run on, with zeros.
    menu.enterGame();
    menu.enterMainMenu();
    const auto& theme3 = last();
    audio.muteOutput();
    frames(1, menuFrame);
    for (size_t i = queued; i < theme3.samples.size(); ++i)
        require(theme3.written[i] && theme3.samples[i] == 0, "The muted output is not silence that goes on");
    require(audio.musicVolume() == 0.25f && audio.effectsVolume() == 0.75f && audio.mixGain(music) == 0.25f,
            "muting changed a volume");
    menu.enterGame();

    // OG-724: CityRender without the focus. Every player stands still and goes on at the next sample, and the time between
    // is none of isMediaPlaying's (the radio's track does not end in it).
    {
        audio.play(ambient, true);
        auto& street2 = *output::devices.back();
        audio.attachRadio(loadRetailRadio(files), random);
        audio.playRadio(2);
        auto& radio2 = *output::devices.back();
        const auto station = audio.radioTrackId();
        frames(1, game);
        const size_t heard = street2.samples.size(), heardRadio = radio2.samples.size();
        audio.suspendOutput();
        audio.suspendOutput();
        mark = now();
        frames(1, nothing);
        clock.advance(3600 * 1000);
        silent(mark, "The city without the focus");
        require(street2.samples.size() == heard && radio2.samples.size() == heardRadio, "a suspended player went on");
        require(audio.playing(ambient) && audio.playing(unsigned(station)), "a suspended player is gone");
        audio.continueOutput();
        audio.continueOutput();
        frames(1, game);
        require(audio.radioTrackId() == station && audio.playing(unsigned(station)), "the radio's track ended in the pause");
        require(street2.samples.size() > heard + rate / 2, "the ambient sound did not go on");
        for (const auto* player : {&street2, &radio2})
            for (size_t i = 0; i < player->samples.size(); ++i)
                require(player->written[i], "a gap after the pause at sample " + std::to_string(i));
        // The output device of one player is unplugged meanwhile: it is dropped with an error, the other one goes on.
        audio.suspendOutput();
        output::gone = &street2;
        bool failed = false;
        try {
            audio.continueOutput();
        } catch (const std::runtime_error&) {
            failed = true;
        }
        output::gone = nullptr;
        require(failed && !audio.playing(ambient) && audio.playing(unsigned(station)) && !radio2.paused,
                "a lost output device of one player");
        audio.stopRadio();
        audio.stopAll();
    }

    // The output device went away: the main menu opens silent, and has its music again once there is one.
    output::present = false;
    menu.enterMainMenu();
    require(!audio.soundThreadStarted() && !audio.playing(music), "music without an output device");
    menu.enterGame();
    output::present = true;
    menu.enterMainMenu();
    require(audio.soundThreadStarted() && audio.playing(music), "no music with the output device back");
}
}

int wmain(int argc, wchar_t** argv)
{
    try {
        if (argc != 3 || std::wstring(argv[1]) != L"--assets")
            throw std::runtime_error("menu_audio_output_test --assets <directory>");
        const auto saves =
            std::filesystem::temp_directory_path() / ("opengangstar_menu_output_saves_" + std::to_string(_getpid()));
        std::filesystem::remove_all(saves);
        std::filesystem::create_directories(saves);
        menuOutput(argv[2], saves);
        std::filesystem::remove_all(saves);
        require(std::none_of(output::devices.begin(), output::devices.end(), [](const auto& device) { return device->open; }),
                "a player outlived the SoundManager");
        std::cout << "Menu output checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << '\n';
        return 1;
    }
}
