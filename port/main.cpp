#include "retail_save.h"
#include "retail_constants.h"
#include "retail_mission.h"
#include "script_program.h"
#include "error_report.h"
#include "filesystem.h"
#include "intro_movie.h"
#include "menu_swf.h"
#include "private_desktop.h"
#include "retail_device_screen.h"
#include "startup_logo.h"
#include "startup_loop.h"
#include "session_script_checks.h"
#include "session_achievement_smoke.h"
#include "session_smokes.h"
#include "win32_touch.h"
#include "window_pause.h"

#include <algorithm>
#include <cwchar>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <optional>
#include <sstream>
#include <stdexcept>
#include <type_traits>
#include <utility>

namespace {
void requireFreshSaveDirectory(const std::filesystem::path& saves, const char* flag)
{
    if (saves.empty() || (std::filesystem::exists(saves) && !emptyButForErrorLog(saves)))
        throw std::runtime_error(std::string(flag) + " writes its own save: give a fresh, empty --save-dir.");
}

// OG-476: the marker a smoke run leaves in the fresh save directory it was given, so that a later smoke can tell that
// directory from a real one (a user's save directory never holds it). Written by --opening-smoke-test
// (whose Gangstar2.sav the session Continue smoke continues) and --quit-to-menu-smoke-test, into a directory that
// was absent or empty when the run started.
constexpr char smokeSaveDirMarker[] = "OpenGangstar.smoke-save-dir";
constexpr char smokeSaveDirMarkerText[] = "OpenGangstar smoke test save directory (OG-476). Never a user save directory.\n";

bool isFreshSaveDirectory(const std::filesystem::path& saves)
{
    return !saves.empty() && (!std::filesystem::exists(saves) || emptyButForErrorLog(saves));
}

void markSmokeSaveDirectory(const std::filesystem::path& saves)
{
    std::filesystem::create_directories(saves);
    std::ofstream marker(saves / smokeSaveDirMarker, std::ios::binary | std::ios::trunc);
    marker << smokeSaveDirMarkerText;
    if (!marker) throw std::runtime_error("Could not write the smoke save directory marker.");
}

bool hasSmokeSaveDirectoryMarker(const std::filesystem::path& saves)
{
    const auto path = saves / smokeSaveDirMarker;
    if (!std::filesystem::is_regular_file(path)) return false;
    std::ifstream marker(path, std::ios::binary);
    std::ostringstream text;
    text << marker.rdbuf();
    return text.str() == smokeSaveDirMarkerText;
}

// The game data's shipped Gangstar2.sav (read only, never written).
SaveBytes readShippedRetailSave(ResourceFileSystem& assets)
{
    const std::unique_ptr<IFileStream> shipped(assets.openResource(retailSaveFilename));
    if (!shipped || !shipped->size()) throw std::runtime_error("The game data has no Gangstar2.sav to continue.");
    SaveBytes bytes(static_cast<size_t>(shipped->size()));
    shipped->seek(0);
    if (shipped->read(bytes.data(), bytes.size()) != bytes.size())
        throw std::runtime_error("Could not read the game data's Gangstar2.sav.");
    return bytes;
}

// OG-474: --continue-smoke-test takes Continue on the session over a real Gangstar2.sav. The
// --save-dir holds the save the session wrote itself in an earlier --opening-smoke-test run into a
// fresh directory (Mission::start's SaveGame::SampleAndSave). OG-476: that directory must hold exactly that
// Gangstar2.sav and the smoke marker the earlier run left (markSmokeSaveDirectory), so a user's save directory is
// never continued. A fresh, empty --save-dir gets a copy of the game data's shipped Gangstar2.sav instead (read
// only, never written). Any other directory is refused. The run writes nothing there: it loads the game and quits
// before any mission starts.
void writeSessionContinueSave(ResourceFileSystem& assets, const std::filesystem::path& saves)
{
    if (!isFreshSaveDirectory(saves)) {
        const auto entries = saves.empty() ? 0 : std::distance(std::filesystem::directory_iterator(saves), {});
        if (saves.empty() || entries != 2 || !std::filesystem::is_regular_file(saves / retailSaveFilename) ||
            !hasSmokeSaveDirectoryMarker(saves))
            throw std::runtime_error("--continue-smoke-test needs a --save-dir holding the "
                                     "Gangstar2.sav and the marker an earlier --opening-smoke-test "
                                     "run left there, or a fresh, empty one.");
        std::cout << "Continuing the retail session over the save directory's own Gangstar2.sav.\n" << std::flush;
        return;
    }
    requireFreshSaveDirectory(saves, "--continue-smoke-test");
    const auto bytes = readShippedRetailSave(assets);
    assets.replaceSaveFile(retailSaveFilename, bytes);
    std::cout << "Copied the game data's Gangstar2.sav (" << bytes.size()
              << " bytes) to the fresh save directory for the session Continue smoke test.\n" << std::flush;
}

// OG-481: --mission-start-smoke-test continues from a save that lists available missions: the game
// data's shipped Gangstar2.sav (read only) decoded with the port's save codec, its block 15 (the running root scripts,
// SaveGame::SampleAndSave's (script ID, Script +0x38 context) pairs) replaced by scripts 18 and 19 in context 0, and
// encoded again (encodeRetailSave) into the fresh, empty --save-dir. Scripts 18 / 19 start with WaitCheckpoint
// (opcode 64, "CheckpointMission_LC" / "CheckpointMission_ET") and hold MissionStart 1 / 2 (allscripts.gmap), so
// ScriptManager::getAvailableMissionScripts 0x33fc01 lists both once LoadAndApply's setState(2, context) runs them;
// script 17 (mission 0, the shipped save's one) is left out, so no cutscene hides the HUD pause button.
// OG-481 review: the result is a spliced test state, not one play reaches: script 18 becomes runnable only through
// script 17's closing UnlockScript 18 (mission 0 done) and script 19 through script 31's closing UnlockScript 19, while
// the save's other blocks (mission progress, stats) stay the shipped save's. It only feeds the original code paths
// (LoadAndApply, getAvailableMissionScripts, Widgets::Mission::OnEvent, WaitCheckpoint, MissionStart) real scripts.
void writeMissionStartSave(ResourceFileSystem& assets, const std::filesystem::path& saves)
{
    requireFreshSaveDirectory(saves, "--mission-start-smoke-test");
    auto blocks = decodeRetailSave(readShippedRetailSave(assets));
    const auto first = std::find_if(blocks.begin(), blocks.end(), [](const SaveBlock& block) { return block.id == 15; });
    if (first == blocks.end()) throw std::runtime_error("The game data's Gangstar2.sav has no block 15 (running scripts).");
    const auto at = first - blocks.begin();
    blocks.erase(std::remove_if(blocks.begin(), blocks.end(), [](const SaveBlock& block) { return block.id == 15; }),
                 blocks.end());
    blocks.insert(blocks.begin() + at, {SaveBlock{15, SavePair{19, 0}}});
    blocks.insert(blocks.begin() + at, {SaveBlock{15, SavePair{18, 0}}});
    const auto bytes = encodeRetailSave(blocks);
    assets.replaceSaveFile(retailSaveFilename, bytes);
    std::cout << "Wrote a Gangstar2.sav (" << bytes.size() << " bytes) running scripts 18 and 19 (the game data's save "
              << "with its block 15 replaced) to the fresh save directory for the mission start smoke test.\n"
              << std::flush;
}

// OG-702: --prison-smoke-test continues in the prison: the shipped save with block 12 (PlayerTest's
// context) 1 and block 15 (the running root scripts) script 48 in context 1, the story's first prison script, and scripts
// 21 and 43 in context 0, the optional races of the city. A spliced test state, as writeMissionStartSave's.
void writePrisonSave(ResourceFileSystem& assets, const std::filesystem::path& saves)
{
    requireFreshSaveDirectory(saves, "--prison-smoke-test");
    auto blocks = decodeRetailSave(readShippedRetailSave(assets));
    const auto block = [&](int32_t id) {
        const auto found = std::find_if(blocks.begin(), blocks.end(), [&](const SaveBlock& b) { return b.id == id; });
        if (found == blocks.end())
            throw std::runtime_error("The game data's Gangstar2.sav has no block " + std::to_string(id) + '.');
        return found;
    };
    block(12)->value = int32_t{1};
    const auto at = block(15) - blocks.begin();
    blocks.erase(std::remove_if(blocks.begin(), blocks.end(), [](const SaveBlock& b) { return b.id == 15; }), blocks.end());
    blocks.insert(blocks.begin() + at, {SaveBlock{15, SavePair{21, 0}}, SaveBlock{15, SavePair{43, 0}},
                                        SaveBlock{15, SavePair{48, 1}}});
    const auto bytes = encodeRetailSave(blocks);
    assets.replaceSaveFile(retailSaveFilename, bytes);
    std::cout << "Wrote a Gangstar2.sav (" << bytes.size() << " bytes) in the prison, with scripts 21, 43 and 48, to the "
              << "fresh save directory for the prison smoke test.\n" << std::flush;
}

// OG-476: --continue-fallback-smoke-test <empty|truncated> writes a Gangstar2.sav SaveGame::
// LoadAndApply 0x34425d refuses into the fresh, empty --save-dir: an empty file, or the game data's shipped save with
// its last byte cut (Persistence::ReadBlock's short read in its last block). The session's Continue is then the New
// Game ScriptManager::loadGame 0x33ef25 makes with resetGame(false, -1), over what the blocks before the cut applied.
void writeSessionContinueFallbackSave(ResourceFileSystem& assets, const std::filesystem::path& saves, bool empty)
{
    requireFreshSaveDirectory(saves, "--continue-fallback-smoke-test");
    SaveBytes bytes;
    if (!empty) {
        bytes = readShippedRetailSave(assets);
        bytes.pop_back();
    }
    assets.replaceSaveFile(retailSaveFilename, bytes);
    std::cout << "Wrote " << (empty ? "an empty" : "a truncated") << " Gangstar2.sav (" << bytes.size()
              << " bytes) to the fresh save directory for the session Continue fallback smoke test.\n" << std::flush;
}

SplashLayer readSplashLayer(FileSystemBase& assets, const SwfBitmap& shape)
{
    const std::unique_ptr<IFileStream> stream(assets.openResource(shape.texture.c_str()));
    if (!stream) throw std::runtime_error("Could not open the SWF splash texture: " + shape.texture);
    return {readTexture(*stream), shape};
}

Image splashStage(const SplashLayer& splash, uint32_t width, uint32_t height)
{
    const auto& [texture, layer] = splash;
    Image frame{width, height, std::vector<uint32_t>(size_t(width) * height, 0xff000000u)};
    const int left = std::max(0, layer.x);
    const int right = std::min(int(width), layer.right);
    const int top = std::max(0, layer.y);
    const int bottom = std::min(int(height), layer.bottom);
    if (left >= right || top >= bottom) throw std::runtime_error("The SWF splash lies outside the stage.");
    if (left < layer.textureX || right - layer.textureX > int(texture.width) ||
        top < layer.textureY || bottom - layer.textureY > int(texture.height))
        throw std::runtime_error("The SWF splash shape reads outside its texture.");
    for (int row = top; row < bottom; ++row) {
        const auto* source = texture.bgra.data() + size_t(row - layer.textureY) * texture.width + (left - layer.textureX);
        auto* destination = frame.bgra.data() + size_t(row) * frame.width + left;
        std::copy_n(source, right - left, destination);
    }
    return frame;
}

SplashFrames readSplash(FileSystemBase& assets)
{
    const std::unique_ptr<IFileStream> menu(assets.openResource("newmenu.swf"));
    if (!menu) throw std::runtime_error("Could not open newmenu.swf in the game data.");
    auto splash = readSwfSplash(*menu);
    std::cout << "Loaded widgetSplash show and hide frames from newmenu.swf.\n";
    auto show = readSplashLayer(assets, splash.show), background = readSplashLayer(assets, splash.background);
    auto showStage = splashStage(show, splash.width, splash.height);
    auto backgroundStage = splashStage(background, splash.width, splash.height);
    return {splash.width, splash.height, std::move(showStage), std::move(backgroundStage), std::move(show), std::move(background),
            readSplashLayer(assets, splash.outgoing), splash.frameMs, std::move(splash.opacities), std::move(splash.exports)};
}

Image readPreview(FileSystemBase& assets, const std::filesystem::path& path)
{
    const auto resource = path.generic_u8string();
    const std::unique_ptr<IFileStream> stream(assets.openResource(resource.c_str()));
    if (!stream) throw std::runtime_error("Could not open the requested texture in the game data: " + resource);
    return readTexture(*stream);
}

void compositePreview(Image& image)
{
    for (uint32_t y = 0; y < image.height; ++y) {
        for (uint32_t x = 0; x < image.width; ++x) {
            auto& pixel = image.bgra[size_t(y) * image.width + x];
            const uint32_t alpha = pixel >> 24;
            const uint32_t background = ((x / 8 + y / 8) % 2) ? 160 : 96;
            uint32_t composite = 0xff000000;
            for (unsigned shift = 0; shift < 24; shift += 8) {
                const uint32_t source = (pixel >> shift) & 255;
                composite |= ((source * alpha + background * (255 - alpha) + 127) / 255) << shift;
            }
            pixel = composite;
        }
    }
}

// Who reads the window's messages.
struct WindowInput {
    Win32TouchInput& touch;
    WindowPause& pause; // OG-724
};

LRESULT CALLBACK windowMessage(HWND window, UINT message, WPARAM wParam, LPARAM lParam)
{
    if (message == WM_NCCREATE) {
        const auto* creation = reinterpret_cast<const CREATESTRUCTW*>(lParam);
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(creation->lpCreateParams));
    }
    if (auto* input = reinterpret_cast<WindowInput*>(GetWindowLongPtrW(window, GWLP_USERDATA))) {
        input->pause.message(message, wParam);
        if (input->touch.message(window, message, wParam, lParam)) return 0;
    }
    // WM_QUERYENDSESSION: DefWindowProc says yes. WM_ENDSESSION TRUE (OG-750): the game is saved by now (WindowPause).
    if (message == WM_CLOSE || (message == WM_ENDSESSION && wParam)) {
        PostQuitMessage(0);
        return 0;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}

// Automated runs open the window on a desktop of their own (OG-749, private_desktop.h), so a run never takes the
// foreground or the keyboard from the user's applications. A run is automated when it passes any --*-smoke-test, sets
// OPENGANGSTAR_BACKGROUND_WINDOW=1, OPENGANGSTAR_FRAME_DUMP, OPENGANGSTAR_VULKAN_FAULTS or OPENGANGSTAR_AUDIO_FAULTS, or
// writes its standard output or error to a disk file (a log). OPENGANGSTAR_BACKGROUND_WINDOW=0 forces a normal foreground
// window, but not for a --*-smoke-test. Port-only: the original is an Android activity. presentImages shows
// the window with SW_SHOWNOACTIVATE when WS_EX_NOACTIVATE is set, and mutes the game's and the movie's sound then.
bool backgroundWindowRequested()
{
    wchar_t value[8]{};
    const DWORD length = GetEnvironmentVariableW(L"OPENGANGSTAR_BACKGROUND_WINDOW", value, 8);
    if (length == 1 && value[0] == L'0') return false;
    if (length == 1 && value[0] == L'1') return true;
    for (const wchar_t* name : {L"OPENGANGSTAR_FRAME_DUMP", L"OPENGANGSTAR_VULKAN_FAULTS", L"OPENGANGSTAR_AUDIO_FAULTS"})
        if (GetEnvironmentVariableW(name, nullptr, 0) != 0) return true;
    for (const DWORD handle : {STD_OUTPUT_HANDLE, STD_ERROR_HANDLE}) {
        const HANDLE stream = GetStdHandle(handle);
        if (stream && stream != INVALID_HANDLE_VALUE && GetFileType(stream) == FILE_TYPE_DISK) return true;
    }
    return false;
}

// The client area is width x height, scaled down to fit 1024 x 700 (OG-508: the game's is the surface, sWindowWidth x
// sWindowHeight, 854 x 480 at the .data default, so it is never scaled; the --texture preview's is the image).
HWND createWindow(uint32_t clientWidth, uint32_t clientHeight, WindowInput& input, bool background)
{
    const HINSTANCE instance = GetModuleHandleW(nullptr);
    WNDCLASSW windowClass{};
    windowClass.lpfnWndProc = windowMessage;
    windowClass.hInstance = instance;
    windowClass.hCursor = LoadCursorW(nullptr, MAKEINTRESOURCEW(32512));
    windowClass.lpszClassName = L"OpenGangstar";
    if (!RegisterClassW(&windowClass))
        throw std::runtime_error("Could not register the OpenGangstar window.");
    constexpr DWORD style = WS_CAPTION | WS_SYSMENU;
    const double scale = std::min(double(std::clamp(clientWidth, 256u, 1024u)) / clientWidth,
                                  700.0 / clientHeight);
    const auto width = std::max(1L, static_cast<LONG>(clientWidth * scale));
    const auto height = std::max(1L, static_cast<LONG>(clientHeight * scale));
    RECT area{0, 0, width, height};
    AdjustWindowRect(&area, style, FALSE);
    HWND window = CreateWindowExW(background ? WS_EX_NOACTIVATE : 0, windowClass.lpszClassName, L"OpenGangstar - West Coast Hustle",
                                 style, CW_USEDEFAULT, CW_USEDEFAULT, area.right - area.left,
                                 area.bottom - area.top, nullptr, nullptr, instance, &input);
    if (!window)
        throw std::runtime_error("Could not create the OpenGangstar window.");
    return window;
}
}

// OG-684: the error log and, for a player, the error dialog, before anything can fail.
void startErrorReport(int argc, const wchar_t* const* argv)
{
    std::filesystem::path defaultSaves;
    try {
        defaultSaves = defaultSaveDirectory();
    } catch (const std::exception& error) {
        std::cerr << "No error log: " << error.what() << '\n';
    }
    const auto variable = [](const wchar_t* name) {
        std::wstring value(GetEnvironmentVariableW(name, nullptr, 0), L'\0');
        value.resize(GetEnvironmentVariableW(name, value.data(), DWORD(value.size())));
        return value;
    };
    const auto setting = variable(L"OPENGANGSTAR_ERROR_DIALOG");
    // OG-749: a dialog on an automated run's own desktop would wait for an answer that nobody can give.
    const bool automated = backgroundWindowRequested() || !variable(L"OPENGANGSTAR_FRAME_DUMP").empty();
    const auto plan = planErrorReport(argc, argv, defaultSaves, setting.c_str(), automated, outputRedirected());
    startErrorReport(plan.log, plan.dialog == ErrorReportPlan::box     ? errorDialogBox
                               : plan.dialog == ErrorReportPlan::print ? errorDialogPrint
                                                                       : nullptr);
}

int wmain(int argc, wchar_t** argv)
{
    startErrorReport(argc, argv);
    bool smokeTest = false;
    bool openingSmokeTest = false;
    bool continueTest = false;     // OG-474: --continue-smoke-test
    std::optional<bool> continueFallbackEmpty; // OG-474: --continue-fallback-smoke-test <empty|truncated>
    bool quitToMenuTest = false;   // OG-476: --quit-to-menu-smoke-test
    bool pauseResumeTest = false;  // OG-478: --pause-resume-smoke-test
    bool missionStartTest = false; // OG-481: --mission-start-smoke-test
    bool driveRadioTest = false;   // OG-664: --drive-radio-smoke-test
    bool prisonTest = false;       // OG-702: --prison-smoke-test
    bool skipAimTest = false;      // OG-355: --skip-aim-smoke-test
    bool savedOptionsTest = false; // OG-647: --saved-options-smoke-test
    bool sessionKeysTest = false;  // OG-677: --session-keys-smoke-test
    bool menuKeysTest = false;     // OG-705: --menu-keys-smoke-test
    bool focusPauseTest = false;   // OG-724: --focus-pause-smoke-test
    bool carDamageTest = false;    // OG-536: --car-damage-smoke-test
    bool achievementTest = false;  // OG-581: --achievement-smoke-test
    SessionScriptCheckRequest scriptCheck; // OG-748: --session-script-smoke-test
    std::filesystem::path texture;
    std::filesystem::path saves;
    std::optional<RetailLanguage> language;
    if (argc < 2) {
        std::cerr << "Usage: gangstar-wch.exe <extracted game data folder> [--language <name>] [--save-dir <folder>] "
                     "[--texture <file>] [--smoke-test | --opening-smoke-test | --continue-smoke-test | "
                     "--continue-fallback-smoke-test <empty|truncated> | --quit-to-menu-smoke-test | "
                     "--pause-resume-smoke-test | --mission-start-smoke-test | --drive-radio-smoke-test | "
                     "--saved-options-smoke-test] [--error-dialog]\n";
        recordFatalError("No game data folder was given. Start the game from the Launcher, or drop the folder with the "
                         "extracted game data onto gangstar-wch.exe.");
        return 2;
    }

    try {
        static_assert(sizeof(void*) == 8, "The game target must be x86-64.");
        for (int i = 2; i < argc; ++i) {
            if (std::wcscmp(argv[i], L"--smoke-test") == 0) {
                smokeTest = true;
            } else if (std::wcscmp(argv[i], L"--opening-smoke-test") == 0) {
                smokeTest = true;
                openingSmokeTest = true;
            } else if (std::wcscmp(argv[i], L"--continue-smoke-test") == 0) {
                // OG-474: the opening smoke's Continue over a real Gangstar2.sav (writeSessionContinueSave).
                smokeTest = true;
                openingSmokeTest = true;
                continueTest = true;
            } else if (std::wcscmp(argv[i], L"--continue-fallback-smoke-test") == 0 && i + 1 < argc &&
                       (std::wcscmp(argv[i + 1], L"empty") == 0 || std::wcscmp(argv[i + 1], L"truncated") == 0)) {
                // OG-474: the opening smoke's Continue from a Gangstar2.sav LoadAndApply refuses, which is the
                // New Game (writeSessionContinueFallbackSave).
                smokeTest = true;
                openingSmokeTest = true;
                continueFallbackEmpty = std::wcscmp(argv[++i], L"empty") == 0;
            } else if (std::wcscmp(argv[i], L"--quit-to-menu-smoke-test") == 0) {
                // OG-476: the in-game menu's quit to the main menu on the retail session, then Continue, in one
                // process over a fresh --save-dir. OG-478: it starts with Continue over the game data's Gangstar2.sav,
                // and the pause, Quit and Confirm are real touches on the HUD pause button and the Menus::Map /
                // Confirm widgets.
                smokeTest = true;
                openingSmokeTest = true;
                quitToMenuTest = true;
            } else if (std::wcscmp(argv[i], L"--pause-resume-smoke-test") == 0) {
                // OG-478: Continue over the game data's Gangstar2.sav, the HUD pause button
                // (GSInGameMenu, Menus::Map), then the IGMenu btnBack back to GS3DStuff, over a fresh --save-dir.
                smokeTest = true;
                openingSmokeTest = true;
                pauseResumeTest = true;
            } else if (std::wcscmp(argv[i], L"--mission-start-smoke-test") == 0) {
                // OG-481: Continue over a save running scripts 18 and 19 (writeMissionStartSave),
                // the pause, ServiceMissions and its btnStartMission (Widgets::Mission::OnEvent 0x2ed215), then the
                // resumed world's WaitCheckpoint and MissionStart, over a fresh --save-dir.
                smokeTest = true;
                openingSmokeTest = true;
                missionStartTest = true;
            } else if (std::wcscmp(argv[i], L"--drive-radio-smoke-test") == 0) {
                // OG-664: Continue over the game data's Gangstar2.sav, then touches on the HUD: the
                // enter-car button, the pedals, two swipes on the Radio, the exit button, and the in-game menu's quit to
                // the main menu, over a fresh --save-dir.
                smokeTest = true;
                openingSmokeTest = true;
                driveRadioTest = true;
            } else if (std::wcscmp(argv[i], L"--skip-aim-smoke-test") == 0) {
                // OG-355: Continue over the game data's Gangstar2.sav, then touches on the skip
                // button of script 17's cinematic and on the sight of the sniper rifle and the camera.
                smokeTest = true;
                openingSmokeTest = true;
                skipAimTest = true;
            } else if (std::wcscmp(argv[i], L"--prison-smoke-test") == 0) {
                // OG-702: Continue in the prison while two races wait in the city, the quit to the
                // main menu, Continue again, then the story's way out of the prison and into it, over a fresh --save-dir.
                smokeTest = true;
                openingSmokeTest = true;
                prisonTest = true;
            } else if (std::wcscmp(argv[i], L"--session-keys-smoke-test") == 0) {
                // OG-677: the same start, played through the window's key messages and then through pad states
                // (application_input_smoke.cpp). OPENGANGSTAR_OG677_SOAK=<seed>:<frames> gives random input instead.
                smokeTest = true;
                openingSmokeTest = true;
                sessionKeysTest = true;
            } else if (std::wcscmp(argv[i], L"--session-script-smoke-test") == 0) {
                // OG-748: --session-script-smoke-test <script>[:<case>]: Continue from a save that runs
                // this one script, which is then taken through its stages (session_script_checks.h), over a fresh --save-dir.
                if (++i == argc) throw std::runtime_error("--session-script-smoke-test expects <script>[:<case>].");
                smokeTest = true;
                openingSmokeTest = true;
                scriptCheck = parseSessionScriptCheck(std::filesystem::path(argv[i]).u8string());
            } else if (std::wcscmp(argv[i], L"--menu-keys-smoke-test") == 0) {
                // OG-705: the menus by the window's key messages and by pad states: every menu of the running game
                // (application_input_smoke.cpp). OPENGANGSTAR_OG705_SOAK=<seed>:<frames> gives random input instead.
                smokeTest = true;
                openingSmokeTest = true;
                menuKeysTest = true;
            } else if (std::wcscmp(argv[i], L"--focus-pause-smoke-test") == 0) {
                // OG-724: the messages of a window that loses the focus, is minimised, locked or put to sleep, sent to the
                // game's own window in every state the run reaches: from the intro movie to the menus of the running
                // game. The window is never activated. OPENGANGSTAR_OG724_SOAK=<seed>:<frames> plays with random input instead.
                smokeTest = true;
                openingSmokeTest = true;
                focusPauseTest = true;
            } else if (std::wcscmp(argv[i], L"--car-damage-smoke-test") == 0) {
                // OG-536: Continue on the street, then a car is shot until it is a wreck and gone (session_damage_smoke.h).
                smokeTest = true;
                openingSmokeTest = true;
                carDamageTest = true;
            } else if (std::wcscmp(argv[i], L"--achievement-smoke-test") == 0) {
                // OG-581: the quit-to-menu smoke over a save in which one more kill completes two achievements
                // (session_achievement_smoke.h).
                smokeTest = true;
                openingSmokeTest = true;
                quitToMenuTest = true;
                achievementTest = true;
            } else if (std::wcscmp(argv[i], L"--saved-options-smoke-test") == 0) {
                // OG-647: Continue over a saved Gangstar2.preferences whose options are not the
                // defaults, over a fresh --save-dir. With --drive-radio-smoke-test, that drive uses the options' slides.
                smokeTest = true;
                openingSmokeTest = true;
                savedOptionsTest = true;
            } else if (std::wcscmp(argv[i], L"--retail-session") == 0) {
                // OG-746: the game has no other mode. The launcher still passes it, for a program older than itself.
            } else if (std::wcscmp(argv[i], L"--texture") == 0 && i + 1 < argc && texture.empty()) {
                texture = argv[++i];
            } else if (std::wcscmp(argv[i], L"--language") == 0 && i + 1 < argc) {
                const auto selected = retailLanguage(std::filesystem::path(argv[++i]).u8string());
                if (!selected) throw std::runtime_error("Unknown retail language.");
                language = *selected;
            } else if (std::wcscmp(argv[i], L"--error-dialog") == 0) {
                // OG-684: planErrorReport has read it.
            } else if (std::wcscmp(argv[i], L"--save-dir") == 0 && i + 1 < argc && saves.empty()) {
                saves = argv[++i];
            } else {
                throw std::runtime_error("Expected --language <name>, --save-dir <folder>, --smoke-test, "
                                         "--opening-smoke-test, --continue-smoke-test, --continue-fallback-smoke-test "
                                         "<empty|truncated>, --quit-to-menu-smoke-test, --pause-resume-smoke-test, "
                                         "--mission-start-smoke-test, --drive-radio-smoke-test, --saved-options-smoke-test, "
                                         "--skip-aim-smoke-test, --prison-smoke-test, --session-keys-smoke-test, "
                                         "--session-script-smoke-test <script>[:<case>], --menu-keys-smoke-test, "
                                         "--focus-pause-smoke-test, --car-damage-smoke-test, --achievement-smoke-test, --retail-session, --error-dialog, or "
                                         "--texture <file>.");
            }
        }
        if (openingSmokeTest && !texture.empty())
            throw std::runtime_error("--opening-smoke-test requires the game startup path.");
        if (continueFallbackEmpty && continueTest)
            throw std::runtime_error("--continue-fallback-smoke-test runs Continue from its own save alone.");
        if (quitToMenuTest && (continueTest || continueFallbackEmpty))
            throw std::runtime_error("--quit-to-menu-smoke-test runs Continue, quit and Continue alone.");
        if (pauseResumeTest && (quitToMenuTest || continueTest || continueFallbackEmpty))
            throw std::runtime_error("--pause-resume-smoke-test runs Continue, pause and resume alone.");
        if (missionStartTest && (quitToMenuTest || pauseResumeTest || continueTest || continueFallbackEmpty))
            throw std::runtime_error("--mission-start-smoke-test runs Continue, pause and mission start alone.");
        if (driveRadioTest && (quitToMenuTest || pauseResumeTest || missionStartTest || continueTest || continueFallbackEmpty))
            throw std::runtime_error("--drive-radio-smoke-test runs Continue, drive and quit alone.");
        if (skipAimTest && (quitToMenuTest || pauseResumeTest || missionStartTest || driveRadioTest || savedOptionsTest ||
                            continueTest || continueFallbackEmpty))
            throw std::runtime_error("--skip-aim-smoke-test runs Continue, skip and aim alone.");
        if (prisonTest && (quitToMenuTest || pauseResumeTest || missionStartTest || driveRadioTest || skipAimTest ||
                           savedOptionsTest || continueTest || continueFallbackEmpty || sessionKeysTest))
            throw std::runtime_error("--prison-smoke-test runs the prison alone.");
        if (sessionKeysTest && (quitToMenuTest || pauseResumeTest || missionStartTest || driveRadioTest || skipAimTest ||
                                savedOptionsTest || continueTest || continueFallbackEmpty))
            throw std::runtime_error("--session-keys-smoke-test runs Continue alone.");
        if (scriptCheck.script >= 0 &&
            (quitToMenuTest || pauseResumeTest || missionStartTest || driveRadioTest || skipAimTest || savedOptionsTest ||
             continueTest || continueFallbackEmpty || prisonTest || sessionKeysTest || menuKeysTest))
            throw std::runtime_error("--session-script-smoke-test runs one script alone.");
        if (menuKeysTest && (quitToMenuTest || pauseResumeTest || missionStartTest || driveRadioTest || skipAimTest ||
                             savedOptionsTest || continueTest || continueFallbackEmpty || prisonTest || sessionKeysTest))
            throw std::runtime_error("--menu-keys-smoke-test runs Continue alone.");
        if (menuKeysTest && !saves.empty()) requireFreshSaveDirectory(saves, "--menu-keys-smoke-test");
        if (focusPauseTest && (quitToMenuTest || pauseResumeTest || missionStartTest || driveRadioTest || skipAimTest ||
                               savedOptionsTest || continueTest || continueFallbackEmpty || sessionKeysTest || menuKeysTest))
            throw std::runtime_error("--focus-pause-smoke-test runs Continue alone, or with --prison-smoke-test in the "
                                     "prison.");
        if (focusPauseTest) requireFreshSaveDirectory(saves, "--focus-pause-smoke-test"); // it writes and deletes saves
        if (savedOptionsTest && (quitToMenuTest || pauseResumeTest || missionStartTest || continueTest || continueFallbackEmpty))
            throw std::runtime_error("--saved-options-smoke-test runs Continue over its own options file alone, or gives the options "
                                     "to --drive-radio-smoke-test.");
        if (carDamageTest && (quitToMenuTest || pauseResumeTest || missionStartTest || driveRadioTest || skipAimTest ||
                              savedOptionsTest || continueTest || continueFallbackEmpty || prisonTest || sessionKeysTest ||
                              menuKeysTest || focusPauseTest || scriptCheck.script >= 0))
            throw std::runtime_error("--car-damage-smoke-test runs Continue alone.");
        // OG-474: --continue-smoke-test: Continue on the session over a real Gangstar2.sav
        // (presentStartup's sessionContinueTest, writeSessionContinueSave). OG-476: with
        // --continue-fallback-smoke-test, over a Gangstar2.sav LoadAndApply refuses (writeSessionContinueFallbackSave).
        const bool sessionContinueTest = continueTest || continueFallbackEmpty;
        // OG-476: the run whose save directory a later session smoke may continue leaves the smoke marker there.
        // OG-478: the in-game menu smokes start with Continue over the copied Gangstar2.sav instead.
        const bool sessionNewGameSmoke = openingSmokeTest && !continueTest && !continueFallbackEmpty &&
                                         !quitToMenuTest && !pauseResumeTest && !missionStartTest && !driveRadioTest &&
                                         !savedOptionsTest && !skipAimTest && !prisonTest && !sessionKeysTest &&
                                         !menuKeysTest && !focusPauseTest && !carDamageTest && scriptCheck.script < 0;
        // OG-476 review: that run's New Game writes Gangstar2.sav (Mission::start's SaveGame::SampleAndSave), so a
        // given --save-dir must be fresh: a directory that already holds files (a user's saves) is refused.
        if (sessionNewGameSmoke && !saves.empty() && !isFreshSaveDirectory(saves))
            throw std::runtime_error("--opening-smoke-test starts a New Game that writes Gangstar2.sav: "
                                     "give a fresh, empty --save-dir.");
        const bool markSaves = sessionNewGameSmoke && isFreshSaveDirectory(saves);
        if (quitToMenuTest) requireFreshSaveDirectory(saves, "--quit-to-menu-smoke-test");
        if (pauseResumeTest) requireFreshSaveDirectory(saves, "--pause-resume-smoke-test");
        if (missionStartTest) requireFreshSaveDirectory(saves, "--mission-start-smoke-test");
        if (driveRadioTest) requireFreshSaveDirectory(saves, "--drive-radio-smoke-test");
        if (sessionKeysTest) requireFreshSaveDirectory(saves, "--session-keys-smoke-test");
        if (skipAimTest) requireFreshSaveDirectory(saves, "--skip-aim-smoke-test");
        if (scriptCheck.script >= 0) requireFreshSaveDirectory(saves, "--session-script-smoke-test");
        if (carDamageTest) requireFreshSaveDirectory(saves, "--car-damage-smoke-test");
        if (savedOptionsTest) requireFreshSaveDirectory(saves, "--saved-options-smoke-test");
        if (saves.empty() && !smokeTest && texture.empty()) saves = defaultSaveDirectory();
        // OG-684: a player's likely mistakes, in words that say what to do.
        const std::filesystem::path data = argv[1];
        if (!std::filesystem::is_directory(data))
            throw std::runtime_error("The game data folder does not exist. Give the folder that holds the extracted game data.");
        if (!std::filesystem::is_regular_file(data / "Version_pycst.bin"))
            throw std::runtime_error("This folder does not hold the extracted game data: it has no Version_pycst.bin.");
        if (markSaves) markSmokeSaveDirectory(saves);
        ResourceFileSystem assets(argv[1], saves);
        if (continueTest) writeSessionContinueSave(assets, saves);
        if (savedOptionsTest) {
            // The blocks Preferences::SampleAndSave writes, with the values of Menus::OptionControls' two slides, Show
            // Tutorials off and volumes 30 / 40.
            SaveBytes options;
            const std::array<int32_t, 8> values{windowsOpeningCheckpointVersion, 0x200000, 0x1c0000, 0, 0, 30, 40, 1};
            for (size_t i = 0; i < values.size(); ++i) writeRetailBlock(options, int32_t(i) - 1, values[i]);
            assets.replaceSaveFile(retailPreferencesFilename, options);
        }
        if (quitToMenuTest || pauseResumeTest || driveRadioTest || skipAimTest || sessionKeysTest ||
            savedOptionsTest || menuKeysTest || (focusPauseTest && !prisonTest)) {
            // OG-478: the in-game menu smokes Continue from the game data's Gangstar2.sav, copied into the fresh
            // --save-dir (the HUD pause button is up there; New Game's opening hides the HUD without player input).
            const auto bytes = readShippedRetailSave(assets);
            assets.replaceSaveFile(retailSaveFilename, bytes);
            std::cout << "Copied the game data's Gangstar2.sav (" << bytes.size()
                      << " bytes) to the fresh save directory for the in-game menu smoke test.\n" << std::flush;
        }
        if (missionStartTest) writeMissionStartSave(assets, saves);
        if (prisonTest) writePrisonSave(assets, saves);
        if (scriptCheck.script >= 0) writeSessionScriptSave(assets, scriptCheck.script);
        if (carDamageTest) writeSessionScriptSave(assets, 18); // it waits at a checkpoint and shows no cinematic
        if (achievementTest) writeSessionAchievementSave(assets);
        if (continueFallbackEmpty) writeSessionContinueFallbackSave(assets, saves, *continueFallbackEmpty);
        if (!language) {
            try {
                const std::unique_ptr<IFileStream> file(assets.openSavedFile(retailPreferencesFilename));
                if (file) language = readRetailLanguagePreference(*file);
            } catch (const std::runtime_error& error) {
                std::cerr << "Could not load language preference: " << error.what() << '\n';
            }
        }
        const auto version = readRetailConstants(assets, "Version_pycst.bin");
        const auto major = retailInteger(version, "VersionNumber", "Major");
        const auto minor = retailInteger(version, "VersionNumber", "Minor");
        const auto micro = retailInteger(version, "VersionNumber", "Micro");
        std::cout << "West Coast Hustle asset version " << major << '.' << minor << '.' << micro << ".\n";
        std::optional<SplashFrames> splash;
        Image preview{};
        if (texture.empty()) splash = readSplash(assets);
        else preview = readPreview(assets, texture);
        auto& image = splash ? splash->show : preview;
        if (!texture.empty()) {
            std::cout << "Decoded a texture (" << image.width << " x " << image.height << ").\n";
            compositePreview(image);
        }
        // OG-508: the game's window is the original's surface (sWindowWidth x sWindowHeight) and its touch screen the
        // device screen appInit 0x2d2758 derives from it (retail_device_screen.h); OPENGANGSTAR_OG508_LEGACY_480=1
        // keeps the pre-OG-508 480 x 320 window and touch screen (the splash image's size). The --texture preview
        // keeps the image's size.
        const RetailDeviceScreen& screen = retailProcessDeviceScreen();
        const bool game = texture.empty();
        const uint32_t clientWidth = game && !screen.legacy480 ? uint32_t(screen.windowWidth) : image.width;
        const uint32_t clientHeight = game && !screen.legacy480 ? uint32_t(screen.windowHeight) : image.height;
        if (game && screen.legacy480 && (image.width != uint32_t(screen.width) || image.height != uint32_t(screen.height)))
            throw std::runtime_error("OPENGANGSTAR_OG508_LEGACY_480: the splash stage is not 480 x 320.");
        Win32TouchInput touch = game ? Win32TouchInput(screen)
                                     : Win32TouchInput(static_cast<short>(image.width), static_cast<short>(image.height));
        const bool background = backgroundWindowRequested() || smokeTest; // every --*-smoke-test sets smokeTest
        std::optional<PrivateDesktop> desktop; // OG-749: outlives the window
        if (background) {
            if (backgroundWindowRequested() && !smokeTest)
                std::cerr << "This run counts as automated (its output goes to a file, or the environment says so): its window is "
                             "on a desktop of its own and cannot be seen, and it plays no sound. "
                             "OPENGANGSTAR_BACKGROUND_WINDOW=0 shows it, with its sound.\n";
            desktop.emplace(PrivateDesktop::processName());
        }
        WindowPause pause;
        WindowInput input{touch, pause};
        std::unique_ptr<std::remove_pointer_t<HWND>, decltype(&DestroyWindow)> window(createWindow(clientWidth, clientHeight, input, background),
                                                                                     DestroyWindow);
        // OG-724: only a game that a player started stops without the focus. An automated run's window never has it.
        std::optional<WindowPauseNotices> pauseNotices;
        if (game && !background) {
            pause.listen(true);
            pauseNotices.emplace(window.get());
        }
        if (texture.empty()) {
            // Application::LogoDraw 0x2d4a6d on the device screen, at sWindowWidth / 3 (OG-508).
            const auto logo = readStartupLogo(assets, uint32_t(screen.windowWidth));
            const auto resourceRoot = std::filesystem::u8path(assets.getResourcesPath());
            IntroMovie movie(resourceRoot / "intro.mp4");
            SessionSmokeOptions smokes;
            smokes.openingSmokeTest = openingSmokeTest;
            smokes.continueFallbackTest = continueFallbackEmpty.has_value();
            smokes.sessionContinueTest = sessionContinueTest;
            smokes.quitToMenuTest = quitToMenuTest;
            smokes.pauseResumeTest = pauseResumeTest;
            smokes.missionStartTest = missionStartTest;
            smokes.driveRadioTest = driveRadioTest;
            smokes.savedOptionsTest = savedOptionsTest;
            smokes.skipAimTest = skipAimTest;
            smokes.prisonTest = prisonTest;
            smokes.sessionKeysTest = sessionKeysTest;
            smokes.menuKeysTest = menuKeysTest;
            smokes.focusPauseTest = focusPauseTest;
            smokes.carDamageTest = carDamageTest;
            smokes.achievementTest = achievementTest;
            if (scriptCheck.script >= 0) smokes.scriptCheck = &scriptCheck;
            presentStartup(window.get(), logo, movie, *splash, touch, assets, smokeTest,
                           language.value_or(RetailLanguage::english), smokes, &pause);
        } else {
            presentImage(window.get(), image, smokeTest);
        }
        return 0;
    } catch (const std::exception& error) {
        reportFatalError(error.what());
        return 1;
    } catch (...) {
        reportFatalError("The game stopped: an exception without a message.");
        return 1;
    }
}
