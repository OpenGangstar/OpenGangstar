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
// point in 480 x 320 units; a menu's pointer reports none. OG-454: its displacement from the first point, the hold
// a frame takes while it is down (point and displacement since the last take), and one sequence shared by the
// left and right buttons' touches and the right stick.
void verifyCameraTouchReleases()
{
    const auto window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 960, 640, nullptr, nullptr, nullptr, nullptr);
    require(window != nullptr, "No test window.");
    const auto at = [](int x, int y) { return static_cast<LPARAM>(MAKELONG(x, y)); };
    Win32TouchInput input(480, 320);
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(200, 100));
    input.message(window, WM_LBUTTONUP, 0, at(204, 102));
    auto releases = input.takeCameraTouchReleases();
    require(releases.size() == 1 && releases[0].x == 102 && releases[0].y == 51 && releases[0].net[0] == 2 &&
                releases[0].net[1] == 1 && releases[0].releaseMs >= releases[0].touchMs &&
                releases[0].sequence == 1 && input.cameraTouchSequence() == 1 && !releases[0].held,
            "A left click was not reported as one camera touch release at its 480 x 320 point.");
    require(input.takeCameraTouchReleases().empty() && !input.takeCameraTouchHold(),
            "A camera touch release was reported twice, or a released touch as held.");
    // A drag held across frames: each take reports the point and the signed displacement since the last take.
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(200, 100));
    auto hold = input.takeCameraTouchHold();
    require(hold && hold->sequence == 2 && hold->x == 100 && hold->y == 50 && hold->displacement == std::array{0, 0},
            "A left touch down was not taken as a hold at its point.");
    input.message(window, WM_MOUSEMOVE, MK_LBUTTON, at(260, 100));
    input.message(window, WM_MOUSEMOVE, MK_LBUTTON, at(240, 120));
    hold = input.takeCameraTouchHold();
    require(hold && hold->x == 120 && hold->y == 60 && hold->displacement == std::array{20, 10},
            "A left drag's hold did not carry its signed displacement since the last take.");
    hold = input.takeCameraTouchHold();
    require(hold && hold->displacement == std::array{0, 0}, "A still hold repeated the last displacement.");
    input.message(window, WM_LBUTTONUP, 0, at(200, 100));
    releases = input.takeCameraTouchReleases();
    require(releases.size() == 1 && releases[0].net == std::array{0, 0} && releases[0].x == 100 &&
                releases[0].sequence == 2 && releases[0].held,
            "A held left drag's release did not carry its displacement from the first point and its hold.");
    // The right button's touch and its tap take the next sequence numbers; its drag reports its touch's.
    input.message(window, WM_RBUTTONDOWN, MK_RBUTTON, at(200, 100));
    input.message(window, WM_MOUSEMOVE, MK_RBUTTON, at(240, 100));
    require(input.takeCameraDrag() == std::array{20.f, 0.f} && input.cameraDragSequence() == 3 &&
                input.cameraTouchSequence() == 3,
            "The right drag did not report its touch's sequence.");
    input.message(window, WM_RBUTTONUP, 0, at(240, 100));
    input.message(window, WM_RBUTTONDOWN, MK_RBUTTON, at(200, 100));
    input.message(window, WM_RBUTTONUP, 0, at(200, 100));
    const auto taps = input.takeCameraTaps();
    require(taps.size() == 1 && taps[0].sequence == 4, "The right tap did not carry its touch's sequence.");
    // The right stick out of its dead zone is one touch until it returns.
    XINPUT_GAMEPAD pad{};
    pad.sThumbRX = 32767;
    input.updateGamepad(pad);
    input.updateGamepad(pad);
    require(input.takeCameraDrag()[0] > 0 && input.cameraDragSequence() == 5 && input.cameraTouchSequence() == 5,
            "The right stick did not take one sequence.");
    pad.sThumbRX = 0;
    input.updateGamepad(pad);
    require(input.takeCameraDrag() == std::array{0.f, 0.f} && input.cameraDragSequence() == 0,
            "The right stick in its dead zone kept its sequence.");
    input.startMenuPointer();
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(200, 100));
    require(!input.takeCameraTouchHold(), "A menu touch was taken as a camera hold.");
    input.message(window, WM_LBUTTONUP, 0, at(200, 100));
    require(input.takeCameraTouchReleases().empty(), "A menu click was reported as a camera touch.");
    input.stopMenuPointer();
    DestroyWindow(window);
}

// OG-497: the walking HUD's weapon button (CHudManager +0xbc, VirtualButton type 6). A left touch begun inside its
// region (480 x 320 units) is the button's: no camera touch; its release inside is one Released, outside none (the
// VirtualButton's Canceled). Tab and gamepad RB raise Released when they lift, outside the menus only; a hidden button
// (no region) takes no touch.
void verifyWeaponButton()
{
    const auto window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 960, 640, nullptr, nullptr, nullptr, nullptr);
    require(window != nullptr, "No test window.");
    const auto at = [](int x, int y) { return static_cast<LPARAM>(MAKELONG(x, y)); };
    Win32TouchInput input(480, 320);
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(930, 40)); // (465, 20): no region yet, a camera touch
    input.message(window, WM_LBUTTONUP, 0, at(930, 40));
    require(input.takeWeaponButtonRelease() == 0 && input.takeCameraTouchReleases().size() == 1,
            "A touch with the weapon button hidden was not a camera touch.");
    input.setWeaponButtonRegion(std::array<float, 4>{459, 0, 558, 99});
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(930, 40));
    require(input.weaponButtonTouched() && !input.takeCameraTouchHold(), "A touch on the weapon button was a camera hold.");
    input.message(window, WM_MOUSEMOVE, MK_LBUTTON, at(940, 60));
    input.message(window, WM_LBUTTONUP, 0, at(940, 60));
    require(input.takeWeaponButtonRelease() == 1 && input.takeCameraTouchReleases().empty() && !input.weaponButtonTouched(),
            "The weapon button's touch released inside its region was not one Released (or was a camera touch).");
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(930, 40));
    input.message(window, WM_LBUTTONUP, 0, at(400, 300)); // slid off the button: Canceled
    require(input.takeWeaponButtonRelease() == 0 && input.takeCameraTouchReleases().empty(),
            "The weapon button's touch released outside its region raised Released or a camera touch.");
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(400, 300)); // (200, 150): outside, a camera touch
    input.message(window, WM_LBUTTONUP, 0, at(930, 40));
    require(input.takeWeaponButtonRelease() == 0 && input.takeCameraTouchReleases().size() == 1,
            "A camera touch released on the weapon button raised Released.");
    input.message(nullptr, WM_KEYDOWN, VK_TAB, 0);
    input.message(nullptr, WM_KEYDOWN, VK_TAB, 0); // auto-repeat
    require(input.takeWeaponButtonRelease() == 0, "Tab raised Released before it lifted.");
    input.message(nullptr, WM_KEYUP, VK_TAB, 0);
    require(input.takeWeaponButtonRelease() == 1 && input.takeWeaponButtonRelease() == 0,
            "Tab's lift was not one Released.");
    XINPUT_GAMEPAD pad{};
    pad.wButtons = XINPUT_GAMEPAD_RIGHT_SHOULDER;
    input.updateGamepad(pad);
    input.updateGamepad(pad);
    require(input.takeWeaponButtonRelease() == 0, "RB raised Released before it lifted.");
    pad.wButtons = 0;
    input.updateGamepad(pad);
    require(input.takeWeaponButtonRelease() == 1, "RB's lift was not one Released.");
    // Menus: Tab steps the menu and raises nothing, even when the menu closes before it lifts; RB raises nothing.
    input.startMenuPointer();
    input.message(nullptr, WM_KEYDOWN, VK_TAB, 0);
    input.stopMenuPointer();
    input.message(nullptr, WM_KEYUP, VK_TAB, 0);
    input.startMenuPointer();
    pad.wButtons = XINPUT_GAMEPAD_RIGHT_SHOULDER;
    input.updateGamepad(pad);
    pad.wButtons = 0;
    input.updateGamepad(pad);
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(930, 40));
    input.message(window, WM_LBUTTONUP, 0, at(930, 40));
    require(input.takeWeaponButtonRelease() == 0, "A menu Tab, RB or click raised the weapon button's Released.");
    input.stopMenuPointer();
    // Focus loss drops a touch on the button and a held Tab.
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(930, 40));
    input.message(nullptr, WM_KEYDOWN, VK_TAB, 0);
    input.message(nullptr, WM_KILLFOCUS, 0, 0);
    input.message(nullptr, WM_KEYUP, VK_TAB, 0);
    input.message(window, WM_LBUTTONUP, 0, at(930, 40));
    require(input.takeWeaponButtonRelease() == 0, "A Released survived focus loss.");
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
    verifyWeaponButton();
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
