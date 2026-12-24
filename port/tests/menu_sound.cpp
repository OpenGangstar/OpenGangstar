// OG-679: MenuRuntime on the application's SoundManager (its constructor's last argument), over the retail newmenu.swf and
// a recording GLMediaPlayer: GSMainMenu::ctor 0x2e302c starts the music, the menus' sounds play beside it, a game's start
// (GSMainMenu::dtor 0x2e2fd2) stops all of them at once, and the quit to the main menu starts the music again.
#include "menu_runtime.h"

#include "filesystem.h"
#include "IFileStream.h"
#include "menu_swf.h"
#include "retail_audio.h"
#include "retail_menu.h"
#include "retail_text.h"

#include <filesystem>
#include <iostream>
#include <memory>
#include <process.h>
#include <set>
#include <stdexcept>
#include <string>

namespace {
struct Recorder final : RetailMediaBackend {
    explicit Recorder(std::string& log, bool device) : log(log), device(device) {}
    void playBig(unsigned id, float, bool loop) override
    {
        if (!device) throw std::runtime_error("no output device");
        players.insert(id);
        log += "play " + std::to_string(id) + (loop ? " loop; " : "; ");
    }
    void setVolumeBig(unsigned, float) override {}
    void stopBig(unsigned id) override { players.erase(id); }
    void stopAll() override
    {
        players.clear();
        log += "stop all; ";
    }
    void setPitch(unsigned, float) override {}
    bool mediaPlaying(int id) const override { return id >= 0 && playing(unsigned(id)); }
    bool playing(unsigned id) const override { return players.count(id) != 0; }
    float volume(unsigned) const override { return 0; }
    void pump() override { log += "pump; "; }
    std::string& log;
    bool device;
    std::set<unsigned> players;
};

void menuSound(const std::filesystem::path& root, const std::filesystem::path& saves)
{
    ResourceFileSystem files(root, saves);
    std::string log;
    const auto expect = [&](const std::string& calls, const char* what) {
        if (log != calls) throw std::runtime_error(std::string(what) + ": \"" + log + "\", not \"" + calls + "\".");
        log.clear();
    };
    std::map<uint16_t, std::string> exports;
    {
        const std::unique_ptr<IFileStream> stream(files.openResource("newmenu.swf"));
        if (!stream) throw std::runtime_error("Missing newmenu.swf");
        exports = readSwfSplash(*stream).exports;
    }
    RetailStringManager strings(files);
    strings.loadPack(0);
    strings.switchPack(0);
    RetailAudio audio(readRetailSoundIndex(files), std::make_unique<Recorder>(log, true));
    {
        MenuRuntime menu(files, exports, strings, false, &audio);
        if (&menu.soundManager() != &audio) throw std::runtime_error("The menu does not play on the application's SoundManager.");
        expect("play 29 loop; ", "GSMainMenu::ctor: a silent push(\"MainMenu\", true), then the music");
        menu.advance(1000.0 / 30);
        expect("pump; ", "A main menu frame streams the SoundManager");
        menu.menuHost().playSound(214); // Menus::MainMenu::Notify's sound as New Game starts
        log.clear();
        menu.enterGame();
        expect("stop all; ", "GSMainMenu::dtor stops the music and the button's sound");
        menu.advance(1000.0 / 30);
        expect("", "In the game the world streams the SoundManager");
        menu.menuHost().playSound(214);
        expect("play 214; ", "A menu in the game plays on the same SoundManager");
        menu.enterMainMenu();
        expect("play 29 loop; ", "GSMainMenu::ctor after the quit to the main menu");
        if (!audio.playing(214)) throw std::runtime_error("The quit to the main menu stopped a sound.");
    }
    // Without an output device the main menu opens, silent.
    RetailAudio silent(readRetailSoundIndex(files), std::make_unique<Recorder>(log, false));
    MenuRuntime menu(files, exports, strings, false, &silent);
    if (menu.menuHost().currentStateName() != "MainMenu" || silent.soundThreadStarted())
        throw std::runtime_error("Without an output device the main menu must open, with no music counted as started.");
    menu.enterGame();
    expect("", "No music to stop");
}
}

int wmain(int argc, wchar_t** argv)
{
    try {
        if (argc != 3 || std::wstring(argv[1]) != L"--assets") throw std::runtime_error("menu_sound_test --assets <directory>");
        const auto saves =
            std::filesystem::temp_directory_path() / ("opengangstar_menu_sound_saves_" + std::to_string(_getpid()));
        std::filesystem::remove_all(saves);
        std::filesystem::create_directories(saves);
        menuSound(argv[2], saves);
        std::filesystem::remove_all(saves);
        std::cout << "Menu sound checks passed.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << "FAILED: " << error.what() << '\n';
        return 1;
    }
}
