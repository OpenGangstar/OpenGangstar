// OG-763: the input before the main menu (STATE_MACHINE.md "The input before the menu").
// Without arguments: the rules of the movie's skip button and of the splash's tap (startup_movie_skip.h), and what the mouse,
// the keyboard and a gamepad give them (Win32TouchInput).
// startup_input_test <gangstar-wch.exe> <game data> <scratch folder>: the same in the program, started six times without a
// smoke option on its own desktop, played by messages to its window. Each start must end with code 0 when its window is closed.
#include "../private_desktop.h"
#include "../startup_movie_skip.h"
#include "../win32_touch.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <iostream>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

void skipButtonRules()
{
    StartupMovieSkip skip;
    for (const double early : {0., 6999.9, 7000.}) {
        skip.tap(early);
        require(!skip.shown() && !skip.region(569, 320), "A finger in the first 7000 ms showed the skip button.");
    }
    skip.tap(7000.1);
    const auto at = skip.region(569, 320);
    require(skip.shown() && at && *at == std::array<float, 4>{262, 280, 307, 320}, "The skip button is not at the bottom.");
    skip.tap(30000);
    require(!skip.shown(), "The second finger did not hide the skip button.");
    skip.tap(30001);
    skip.hide();
    require(!skip.shown(), "The skip button is not hidden.");
    skip.tap(30002);
    require(skip.shown(), "After hide() the next finger does not show the button.");

    SessionUiDraws frame;
    frame.begin(1138, 640, 0xff000000u);
    frame.layer("skip button");
    skip.draw(frame, 569, 320);
    float left = 1e9f, top = 1e9f, right = -1, bottom = -1;
    for (const auto& point : frame.points()) {
        left = std::min(left, point.x);
        top = std::min(top, point.y);
        right = std::max(right, point.x);
        bottom = std::max(bottom, point.y);
    }
    require(left == 0 && right == 1138 && top == 560 && bottom == 640, "The strip is not over the whole width at the bottom.");
    const auto drawn = frame.points().size();
    skip.hide();
    skip.draw(frame, 569, 320);
    require(frame.points().size() == drawn, "A hidden skip button was drawn.");
}

void splashRules()
{
    const auto one = [](short x, short y) { return StartupSplashTap().pointer(x, y, true, false); };
    require(one(0, 0) && one(480, 320) && one(284, 160), "A finger in 480 x 320 does not end the splash.");
    require(!one(481, 160) && !one(568, 319) && !one(-1, 5) && !one(5, -1), "A finger beside 480 x 320 ends the splash.");
    StartupSplashTap tap;
    require(!tap.pointer(100, 100, false, true), "A mouse without a button ends the splash.");
    require(!tap.pointer(100, 100, true, true), "A finger from before the splash ends it.");
    require(!tap.pointer(100, 100, false, false) && !tap.pointer(500, 100, true, false), "A finger on the right strip ends it.");
    require(tap.pointer(470, 100, true, true), "The finger that moved in from the right strip does not end it.");
}

// What startup_loop.cpp asks of Win32TouchInput while the movie plays.
void windowInput()
{
    const PrivateDesktop own(L"OpenGangstar-test-" + std::to_wstring(GetCurrentProcessId()));
    const HWND window = CreateWindowExW(WS_EX_NOACTIVATE, L"STATIC", L"OG-763", WS_POPUP, 0, 0, 854, 480, nullptr, nullptr,
                                        GetModuleHandleW(nullptr), nullptr);
    require(window != nullptr, "No window.");
    Win32TouchInput touch(retailDeviceScreen(854, 480));
    touch.startAndroidKeys();
    const float width = float(touch.getRightBound() + 1), height = float(touch.getBottomBound() + 1);
    StartupMovieSkip skip;
    skip.tap(8000);
    touch.setSkipButtonRegion(skip.region(width, height));
    const auto mouse = [&](UINT type, int x, int y) {
        touch.message(window, type, type == WM_LBUTTONUP ? 0 : MK_LBUTTON, MAKELPARAM(x, y));
    };
    mouse(WM_LBUTTONDOWN, 427, 450);
    require(!touch.takePress() && touch.takeSkipButtonRelease() == 0, "The button's press is a tap or already its click.");
    mouse(WM_LBUTTONUP, 427, 450);
    require(!touch.takePress() && touch.takeSkipButtonRelease() == 1, "A click on the button is not the button's.");
    mouse(WM_LBUTTONDOWN, 427, 450);
    mouse(WM_LBUTTONUP, 427, 240);
    require(!touch.takePress() && touch.takeSkipButtonRelease() == 0, "A press that left the button is a click or a tap.");
    mouse(WM_LBUTTONDOWN, 100, 450);
    mouse(WM_LBUTTONUP, 100, 450);
    require(touch.takePress() && touch.takeSkipButtonRelease() == 0, "A press beside the button is no tap.");
    for (const WORD button : {XINPUT_GAMEPAD_A, XINPUT_GAMEPAD_B, XINPUT_GAMEPAD_START}) {
        XINPUT_GAMEPAD pad{};
        pad.wButtons = button;
        touch.updateGamepad(pad);
        touch.updateGamepad({});
        const auto keys = touch.takeAndroidKeys();
        require(touch.takeConfirmPress() == (button == XINPUT_GAMEPAD_A), "Gamepad A alone is the confirm press.");
        const int key = button == XINPUT_GAMEPAD_B ? 4 : 82;
        require(button == XINPUT_GAMEPAD_A ? keys.empty()
                                           : keys == std::vector<AndroidKeyEvent>{{key, true}, {key, false}},
                "Gamepad B is not Back, or Start not Menu.");
    }
    DestroyWindow(window);
}

constexpr const char* shows = "skip button is shown";
constexpr const char* hides = "skip button is hidden";

class Game {
public:
    Game(const std::wstring& program, const std::wstring& data, const std::wstring& saves)
    {
        SetEnvironmentVariableW(L"OPENGANGSTAR_BACKGROUND_WINDOW", L"1"); // its own desktop, no sound
        SetEnvironmentVariableW(L"OPENGANGSTAR_ERROR_DIALOG", L"0");
        SetEnvironmentVariableW(L"OPENGANGSTAR_VULKAN_FAULTS", nullptr);
        SECURITY_ATTRIBUTES inherited{sizeof inherited, nullptr, TRUE};
        HANDLE write = nullptr;
        require(CreatePipe(&output, &write, &inherited, 0) && SetHandleInformation(output, HANDLE_FLAG_INHERIT, 0), "No pipe.");
        std::wstring command = L"\"" + program + L"\" \"" + data + L"\" --save-dir \"" + saves + L"\"";
        STARTUPINFOW start{sizeof start};
        start.dwFlags = STARTF_USESTDHANDLES;
        start.hStdOutput = start.hStdError = write;
        const bool started = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr,
                                            &start, &process);
        CloseHandle(write);
        require(started, "Could not start the game.");
        reader = std::thread([this] {
            char bytes[4096];
            for (DWORD count = 0; ReadFile(output, bytes, sizeof bytes, &count, nullptr) && count;) {
                const std::lock_guard<std::mutex> lock(mutex);
                said.append(bytes, count);
            }
        });
    }
    ~Game()
    {
        TerminateProcess(process.hProcess, 9); // nothing when it has ended
        reader.join();
        for (const HANDLE handle : {process.hProcess, process.hThread, output}) CloseHandle(handle);
    }
    std::string text()
    {
        const std::lock_guard<std::mutex> lock(mutex);
        return said;
    }
    int count(const std::string& words)
    {
        const auto all = text();
        int found = 0;
        for (size_t at = all.find(words); at != std::string::npos; at = all.find(words, at + 1)) ++found;
        return found;
    }
    void runs(const std::string& what)
    {
        require(WaitForSingleObject(process.hProcess, 0) == WAIT_TIMEOUT, "The game ended " + what + ":\n" + text());
    }
    // `words` are said for the `times`th time.
    void until(const std::string& words, int times = 1, int seconds = 60)
    {
        for (const auto limit = GetTickCount64() + 1000ull * seconds; count(words) < times; Sleep(10)) {
            runs("before \"" + words + '"');
            require(GetTickCount64() < limit, "The game did not say \"" + words + "\" " + std::to_string(times) + " times:\n" + text());
        }
        require(count(words) == times, "The game said \"" + words + "\" too often:\n" + text());
    }
    void wait(int milliseconds)
    {
        Sleep(milliseconds);
        runs("in a wait");
    }
    HWND window()
    {
        for (const auto limit = GetTickCount64() + 30000; !found; Sleep(10)) {
            runs("before its window");
            require(GetTickCount64() < limit, "The game has no window.");
            const std::wstring name = privateDesktopPrefix + std::to_wstring(process.dwProcessId);
            const HDESK desktop = OpenDesktopW(name.c_str(), 0, FALSE, GENERIC_ALL);
            if (!desktop || !SetThreadDesktop(desktop)) continue;
            EnumDesktopWindows(desktop, [](HWND each, LPARAM data) -> BOOL {
                wchar_t type[64]{};
                GetClassNameW(each, type, 64);
                if (std::wstring(type) != L"OpenGangstar") return TRUE;
                *reinterpret_cast<HWND*>(data) = each;
                return FALSE;
            }, reinterpret_cast<LPARAM>(&found));
        }
        return found;
    }
    // The client area gets another size and shape; the coordinates of click() stay those of 854 x 480.
    void resize(int width, int height)
    {
        RECT area{0, 0, width, height};
        AdjustWindowRect(&area, DWORD(GetWindowLongPtrW(window(), GWL_STYLE)), FALSE);
        require(SetWindowPos(window(), nullptr, 0, 0, area.right - area.left, area.bottom - area.top,
                             SWP_NOMOVE | SWP_NOZORDER | SWP_NOACTIVATE), "The game's window keeps its size.");
        RECT client{};
        require(GetClientRect(window(), &client) && client.right == width && client.bottom == height, "The window has another size.");
        size = {width, height};
    }
    void click(int x, int y) { drag(x, y, x, y); }
    // The movie's 7000 ms are those of its sound, which can start late, so `press` is repeated until the button is there.
    template <typename Press>
    void untilShown(int times, const Press& press)
    {
        for (const auto limit = GetTickCount64() + 60000; count(shows) < times;) {
            require(GetTickCount64() < limit, "The skip button does not come:\n" + text());
            press();
            for (int i = 0; i < 200 && count(shows) < times; ++i) wait(10);
        }
        require(count(shows) == times && count(hides) == times - 1, "The skip button came and went:\n" + text());
    }
    void drag(int x, int y, int toX, int toY)
    {
        const auto at = [&](int left, int top) { return MAKELPARAM(left * size.cx / 854, top * size.cy / 480); };
        PostMessageW(window(), WM_LBUTTONDOWN, MK_LBUTTON, at(x, y));
        wait(60);
        PostMessageW(window(), WM_LBUTTONUP, 0, at(toX, toY));
        wait(60);
    }
    void key(WPARAM code)
    {
        PostMessageW(window(), WM_KEYDOWN, code, 0);
        wait(60);
        PostMessageW(window(), WM_KEYUP, code, 0);
        wait(60);
    }
    void close(const std::string& where)
    {
        require(PostMessageW(window(), WM_CLOSE, 0, 0), "The game's window takes no message.");
        ends(where);
    }
    void ends(const std::string& where)
    {
        require(WaitForSingleObject(process.hProcess, 30000) == WAIT_OBJECT_0, "The game does not end " + where + ".");
        DWORD code = 0;
        GetExitCodeProcess(process.hProcess, &code);
        require(code == 0, "Closed " + where + ", the game ended with " + std::to_string(code) + ":\n" + text());
        std::cout << "Closed " << where << ": code 0.\n" << std::flush;
    }

private:
    HANDLE output = nullptr;
    PROCESS_INFORMATION process{};
    std::thread reader;
    std::mutex mutex;
    std::string said;
    HWND found = nullptr;
    SIZE size{854, 480};
};

constexpr const char* firstFrame = "Presented first intro.mp4 frame";
constexpr const char* skips = "The intro movie was skipped";
constexpr const char* splashUp = "intro video frames.";
constexpr const char* splashEnds = "Completed widgetSplash hide timeline";
constexpr const char* menuUp = "Presented the GameSWF menu";

void playStarts(const std::wstring& program, const std::wstring& data, const std::wstring& saves)
{
    {
        Game game(program, data, saves);
        game.window();
        game.until("Presented Gameloft startup sprite");
        game.click(427, 240); // the logo takes no input
        game.key(VK_ESCAPE);
        game.until(firstFrame);
        for (const auto early = GetTickCount64() + 4000; GetTickCount64() < early; game.wait(400)) { // the movie's first seconds
            game.click(427, 450);
            game.key(VK_RETURN);
            game.key(VK_ESCAPE);
            game.key(VK_APPS);
        }
        require(!game.count(shows) && !game.count(splashUp), "Input in the movie's first seconds did something:\n" + game.text());
        game.wait(2500);
        game.untilShown(1, [&] { game.click(427, 450); }); // where the button will be
        game.key(VK_APPS);
        game.drag(427, 450, 427, 200); // off the button
        game.wait(300);
        require(!game.count(hides) && !game.count(skips), "The Menu key or a cancelled press did something:\n" + game.text());
        game.click(200, 450);
        game.until(hides);
        game.click(200, 100);
        game.until(shows, 2);
        game.key(VK_ESCAPE);
        game.until(hides, 2);
        game.click(200, 100);
        game.until(shows, 3);
        game.click(427, 450);
        game.until(skips);
        game.until(splashUp);
        game.key(VK_ESCAPE);
        game.key(VK_APPS);
        game.click(780, 240); // x 520 of the device screen: outside GSSplash's 480 x 320
        game.wait(1000);
        require(!game.count(splashEnds), "Back, Menu or the right strip ended the splash:\n" + game.text());
        game.click(427, 240);
        game.until(menuUp);
        game.key(VK_ESCAPE);
        game.key(VK_APPS);
        game.key(VK_ESCAPE);
        game.wait(1000);
        // Back leaves the options, or the exit button, which only the menu's root has, would not be there. In its question
        // Back is No, and the left button Yes, which ends the program. The first arrow key only shows the focus, on No.
        game.click(435, 347);
        game.wait(1500);
        game.key(VK_ESCAPE);
        game.wait(1500);
        game.click(52, 35);
        game.wait(1500);
        game.key(VK_ESCAPE);
        game.wait(1500);
        game.click(52, 35);
        game.wait(1500);
        game.key(VK_LEFT);
        game.wait(300);
        game.key(VK_LEFT);
        game.wait(300);
        PostMessageW(game.window(), WM_KEYDOWN, VK_RETURN, 0);
        Sleep(60);
        PostMessageW(game.window(), WM_KEYUP, VK_RETURN, 0);
        game.ends("by the main menu's exit button");
    }
    { // No start is told from another: the same save folder, the same 7 seconds. By keys.
        Game game(program, data, saves);
        game.until(firstFrame);
        for (int i = 0; i < 3; ++i, game.wait(900)) game.key(VK_RETURN);
        require(!game.count(shows), "A second start shows the button in the first seconds:\n" + game.text());
        game.wait(4000);
        game.untilShown(1, [&] { game.key(VK_RETURN); });
        game.key(VK_RETURN);
        game.until(skips);
        game.until(splashUp);
        game.key(VK_SPACE);
        game.until(menuUp);
        game.wait(500);
        require(!game.count("Entered GSLoading"), "The splash's key pressed a button of the menu:\n" + game.text());
        game.close("on the main menu");
    }
    {
        Game game(program, data, saves);
        game.until("Presented Gameloft startup sprite");
        game.close("during the logo");
    }
    {
        Game game(program, data, saves);
        game.until(firstFrame);
        game.wait(1500);
        game.close("during the movie");
    }
    { // A window of another shape: the movie is letterboxed, the button stays at the bottom of the window.
        Game game(program, data, saves);
        game.until(firstFrame);
        game.resize(500, 660);
        game.wait(6500);
        game.untilShown(1, [&] { game.click(200, 100); });
        game.click(427, 410); // above the button
        game.until(hides);
        game.click(200, 100);
        game.until(shows, 2);
        game.resize(1100, 400); // while it is shown
        game.click(427, 450);
        game.until(splashUp);
        game.click(730, 240); // x 486 of the device screen
        game.wait(700);
        require(!game.count(splashEnds), "The right strip ended the splash:\n" + game.text());
        game.close("during the splash");
    }
    {
        Game game(program, data, saves);
        game.until(firstFrame);
        game.wait(6500);
        game.untilShown(1, [&] { game.click(200, 100); });
        game.close("during the movie with its skip button");
    }
}
}

int wmain(int argc, wchar_t** argv)
try {
    if (argc == 1) {
        skipButtonRules();
        splashRules();
        windowInput();
        std::cout << "The rules of the intro movie's skip button and of the splash's tap hold.\n";
        return 0;
    }
    require(argc == 4, "startup_input_test [<gangstar-wch.exe> <game data> <scratch folder>]");
    const auto saves = std::filesystem::path(argv[3]) / "saves";
    std::filesystem::remove_all(saves);
    std::filesystem::create_directories(saves);
    std::string error;
    // In a thread without windows, which can move to the game's desktop.
    std::thread([&] {
        try {
            playStarts(argv[1], argv[2], saves.wstring());
        } catch (const std::exception& exception) {
            error = exception.what();
        }
    }).join();
    require(error.empty(), error);
    std::filesystem::remove_all(saves);
    std::cout << "The logo, the intro movie and the splash take the original's input, on every start alike.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
