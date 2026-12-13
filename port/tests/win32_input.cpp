#include "win32_touch.h"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace {
void require(bool condition, const char* message)
{
    if (!condition) throw std::runtime_error(message);
}

// OG-449: the left button's camera touch (TouchScreenWin32's finger) is reported at its release with the touch
// point in 480 x 320 units and the summed |displacement| per axis (CameraManager::processTouch's +0xa4 / +0xa8),
// which the caller tests against processTouchRelease's 9; a menu's pointer reports none.
void verifyCameraTouchReleases()
{
    const auto window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 960, 640, nullptr, nullptr, nullptr, nullptr);
    require(window != nullptr, "No test window.");
    const auto at = [](int x, int y) { return static_cast<LPARAM>(MAKELONG(x, y)); };
    Win32TouchInput input(480, 320);
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(200, 100));
    input.message(window, WM_LBUTTONUP, 0, at(204, 102));
    auto releases = input.takeCameraTouchReleases();
    require(releases.size() == 1 && releases[0].x == 102 && releases[0].y == 51 && releases[0].travel[0] == 2 &&
                releases[0].travel[1] == 1 && releases[0].releaseMs >= releases[0].touchMs &&
                releases[0].sequence == 1 && input.cameraTouchSequence() == 1,
            "A left click was not reported as one camera touch release at its 480 x 320 point.");
    require(input.takeCameraTouchReleases().empty(), "A camera touch release was reported twice.");
    // A drag: 30 units right, then back; the per-axis sum is 60 although the release is where it began.
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(200, 100));
    input.message(window, WM_MOUSEMOVE, MK_LBUTTON, at(260, 100));
    input.message(window, WM_LBUTTONUP, 0, at(200, 100));
    releases = input.takeCameraTouchReleases();
    require(releases.size() == 1 && releases[0].travel[0] == 60 && releases[0].travel[1] == 0 && releases[0].x == 100 &&
                releases[0].sequence == 2,
            "A left drag did not sum its displacement per axis.");
    input.startMenuPointer();
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(200, 100));
    input.message(window, WM_LBUTTONUP, 0, at(200, 100));
    require(input.takeCameraTouchReleases().empty(), "A menu click was reported as a camera touch.");
    input.stopMenuPointer();
    DestroyWindow(window);
}
}

int main() try {
    Win32TouchInput input(480, 320);
    XINPUT_GAMEPAD state{};
    state.sThumbLX = XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE;
    input.updateGamepad(state);
    require(input.movement() == std::array{0.f, 0.f}, "Stick drift passed the dead zone.");
    state.sThumbLX = 32767;
    state.sThumbLY = 32767;
    state.bRightTrigger = 255;
    input.updateGamepad(state);
    const auto walking = input.movement();
    require(std::abs(std::hypot(walking[0], walking[1]) - 1.f) < 0.001f,
            "Diagonal stick input was not bounded.");
    require(input.movement(true)[1] == 1.f, "Right trigger did not accelerate.");
    state.bLeftTrigger = 255;
    input.updateGamepad(state);
    require(input.movement(true)[1] == 0.f, "Opposing triggers did not cancel.");
    state.bRightTrigger = 0;
    state.sThumbRY = XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE;
    input.updateGamepad(state);
    require(input.takeCameraDrag() == std::array{0.f, 0.f}, "Camera stick drift passed the dead zone.");
    state.sThumbRY = 32767;
    state.wButtons = XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_RIGHT_THUMB;
    input.updateGamepad(state);
    require(input.movement(true)[1] == -1.f && input.takeVehiclePress() && input.takeCutsceneSkip() &&
            input.takeRadioStep() == -1, "Controller buttons or brake were not mapped.");
    require(input.takeCameraDrag() == std::array{0.f, -320.f} && input.takeCameraRecenter(),
            "Camera stick direction or recenter was not mapped.");
    input.updateGamepad(state);
    require(input.takeCameraDrag() == std::array{0.f, -320.f} && !input.takeCameraRecenter(),
            "Camera motion stopped or recenter repeated while held.");
    require(!input.takeVehiclePress() && !input.takeCutsceneSkip() && input.takeRadioStep() == 0,
            "Held buttons repeated their actions.");
    input.message(nullptr, WM_KEYDOWN, 'W', 0);
    input.message(nullptr, WM_KEYDOWN, 'Q', 0);
    require(input.takeTargetLockPress() && !input.takeTargetLockPress(), "Q did not emit one lock press.");
    input.message(nullptr, WM_KEYDOWN, 'Q', 0);
    require(!input.takeTargetLockPress(), "Held Q repeated the lock press.");
    input.message(nullptr, WM_KEYUP, 'Q', 0);
    require(input.movement(true) == std::array{0.f, 1.f}, "Keyboard input did not retain priority.");
    input.message(nullptr, WM_KILLFOCUS, 0, 0);
    require(input.movement(true) == std::array{0.f, 0.f}, "Focus loss retained movement.");
    input.startMenuPointer();
    state.wButtons = XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_A;
    input.updateGamepad(state);
    const auto navigation = input.takeMenuNavigation();
    require(navigation.step == 1 && navigation.horizontal == -1 && navigation.accept && !input.takeVehiclePress(),
            "Controller menu navigation leaked into vehicle input.");
    input.message(nullptr, WM_KEYDOWN, VK_ESCAPE, 0);
    require(input.takeMenuNavigation().back && !input.takeCutsceneSkip(),
            "Menu escape leaked into cutscene input.");
    input.message(nullptr, WM_KEYUP, VK_ESCAPE, 0);
    require(input.takeAndroidKeys().empty(), "Esc queued Android keys before startAndroidKeys.");
    // OG-479: the Android hardware keys: Esc / gamepad B are KEYCODE_BACK (4), Applications / Start KEYCODE_MENU (82).
    {
        using Keys = std::vector<AndroidKeyEvent>;
        Win32TouchInput keys(480, 320);
        keys.startMenuPointer();
        keys.startAndroidKeys();
        keys.message(nullptr, WM_KEYDOWN, VK_ESCAPE, 0);
        keys.message(nullptr, WM_KEYDOWN, VK_ESCAPE, 0); // auto-repeat
        keys.message(nullptr, WM_KEYUP, VK_ESCAPE, 0);
        keys.message(nullptr, WM_KEYDOWN, VK_APPS, 0);
        keys.message(nullptr, WM_KEYUP, VK_APPS, 0);
        require(keys.takeAndroidKeys() == Keys{{4, true}, {4, false}, {82, true}, {82, false}} &&
                    !keys.takeMenuNavigation().back && !keys.takeCutsceneSkip(),
                "Esc / Applications did not map to the Android Back / Menu keys alone.");
        XINPUT_GAMEPAD pad{};
        pad.wButtons = XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_START;
        keys.updateGamepad(pad);
        keys.updateGamepad(pad);
        pad.wButtons = XINPUT_GAMEPAD_START;
        keys.updateGamepad(pad);
        require(keys.takeAndroidKeys() == Keys{{4, true}, {82, true}, {4, false}} && !keys.takeMenuNavigation().back,
                "Gamepad B / Start did not map to the Android Back / Menu keys.");
        keys.message(nullptr, WM_KEYDOWN, VK_ESCAPE, 0);
        keys.message(nullptr, WM_KILLFOCUS, 0, 0);
        require(keys.takeAndroidKeys() == Keys{{4, true}, {4, false}, {82, false}},
                "Focus loss did not release the held Android keys.");
        keys.message(nullptr, WM_KEYDOWN, 'E', 0);
        require(keys.takeAndroidKeys().empty(), "Another key queued an Android key.");
    }
    verifyCameraTouchReleases();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
