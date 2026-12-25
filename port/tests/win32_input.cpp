#include "win32_touch.h"
#include "../core/Rect.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <memory>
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

// OG-508: the device screen's touch (appOnTouch 0x2d2510): the client pixel scaled onto the 854 x 480 surface, then
// d2iz(surface * 0.6666) onto the 569 x 320 device screen; clientPoint inverts it for every device coordinate.
void verifyDeviceScreenTouch()
{
    const auto window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 854, 480, nullptr, nullptr, nullptr, nullptr);
    require(window != nullptr, "No test window.");
    RECT client{};
    require(GetClientRect(window, &client) && client.right == 854 && client.bottom == 480, "Test window client area.");
    const auto at = [](int x, int y) { return static_cast<LPARAM>(MAKELONG(x, y)); };
    auto input = std::make_unique<Win32TouchInput>(retailDeviceScreen(854, 480)); // heap fixture
    require(input->getRightBound() == 568 && input->getBottomBound() == 319, "The device screen is not 569 x 320.");
    const auto touchAt = [&](int x, int y) {
        input->message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(x, y));
        input->message(window, WM_LBUTTONUP, 0, at(x, y));
        const auto releases = input->takeCameraTouchReleases();
        require(releases.size() == 1, "A device-screen click was not one camera touch release.");
        return std::array<int, 2>{int(releases[0].x), int(releases[0].y)};
    };
    require(touchAt(853, 479) == std::array{568, 319}, "The surface's last pixel is not the device's last point.");
    require(touchAt(3, 3) == std::array{1, 1}, "appOnTouch's 0.6666 (not 2/3) does not truncate 3 to 1.");
    require(touchAt(0, 0) == std::array{0, 0}, "The surface origin is not the device origin.");
    for (int x = 0; x <= 568; ++x) {
        const auto point = input->clientPoint(float(x), float(x % 320), client);
        require(touchAt(int(point.x), int(point.y)) == std::array{x, x % 320}, "clientPoint does not invert the device touch.");
    }
    // A client area twice the surface: scaled onto the surface first.
    require(input->clientPoint(568.f, 319.f, RECT{0, 0, 1708, 960}).x >= 1704, "clientPoint at twice the surface.");
    // A client area ten times the surface (runs of about 15 client pixels per device point): clientPoint lands in the
    // middle of each run, which maps onto the point.
    for (int x = 0; x <= 568; ++x) {
        const LONG extent = 8540;
        const auto point = input->clientPoint(float(x), 0.f, RECT{0, 0, extent, 4800});
        LONG left = 0, right = 0;
        while (point.x - left - 1 >= 0 && input->touchCoordinate(point.x - left - 1, true, extent) == x) ++left;
        while (point.x + right + 1 < extent && input->touchCoordinate(point.x + right + 1, true, extent) == x) ++right;
        require(input->touchCoordinate(point.x, true, extent) == x && std::abs(left - right) <= 1,
                "clientPoint is not the middle of its run at ten times the surface.");
    }
    // OG-648: a window smaller than the device screen has no pixel for some points; the nearest one answers.
    for (const LONG extent : {320L, 200L, 1L}) {
        const LONG high = std::max(1L, extent * 9 / 16);
        int skipped = 0;
        for (int x = 0; x <= 568; ++x) {
            const auto point = input->clientPoint(float(x), float(x % 320), RECT{0, 0, extent, high});
            require(point.x >= 0 && point.x < extent && point.y >= 0 && point.y < high, "clientPoint left a small window.");
            const int off = std::abs(input->touchCoordinate(point.x, true, extent) - x);
            skipped += off != 0;
            for (const LONG other : {point.x - 1, point.x + 1})
                if (other >= 0 && other < extent)
                    require(std::abs(input->touchCoordinate(other, true, extent) - x) >= off,
                            "clientPoint is not the nearest pixel of a small window.");
        }
        require(skipped > 0, "The small window has a pixel for every point.");
    }
    bool refused = false;
    try {
        (void)Win32TouchInput(RetailDeviceScreen{0, 0, 0, 0, false});
    } catch (const std::invalid_argument&) {
        refused = true;
    }
    require(refused, "An empty device screen was accepted.");
    DestroyWindow(window);
}

// OG-525: the driving IHud's routed elements (setDrivingButtons). A left touch begun in one stays a TouchScreenBase
// touch the routing pass reads (initiated in / in the region, swipe direction) and is no camera touch; F / gamepad Y
// are fingers on the attack button (type 0) and R / D-pad up on the radio toggle (type 8) while those are shown, and
// are then not the on-foot attack key; focus loss cancels the fingers.
void verifyDrivingButtons()
{
    const auto window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 960, 640, nullptr, nullptr, nullptr, nullptr);
    require(window != nullptr, "No test window.");
    const auto at = [](int x, int y) { return static_cast<LPARAM>(MAKELONG(x, y)); };
    const auto rect = [](const std::array<float, 4>& r) { return irr::core::rect<float>(r[0], r[1], r[2], r[3]); };
    const std::array<float, 4> accelerate{400, 200, 460, 300}, attack{300, 100, 360, 160}, toggle{100, 0, 140, 40},
        radio{0, 0, 100, 40};
    auto input = std::make_unique<Win32TouchInput>(480, 320); // heap fixture (TouchScreenBase's slot table)
    input->setDrivingButtons({{4, accelerate}, {0, attack}, {8, toggle}, {-1, radio}});
    // A touch on the accelerate pedal: the routing pass's touch, no camera touch.
    input->message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(860, 500)); // (430, 250)
    const long pedal = input->getTouchIDInitiatedInRegion(rect(accelerate));
    require(pedal >= 0 && input->getTouchIDInRegion(rect(accelerate)) == pedal && input->drivingButtonTouched() &&
                !input->takeCameraTouchHold() && input->fpsTouchPoints().empty(),
            "A touch on a driving button was not the routing pass's (or was a camera touch).");
    input->message(window, WM_MOUSEMOVE, MK_LBUTTON, at(700, 500)); // slid off: initiated in, no longer in
    require(input->getTouchIDInitiatedInRegion(rect(accelerate)) == pedal &&
                input->getTouchIDInRegion(rect(accelerate)) == -1 && !input->takeCameraTouchHold(),
            "A driving button touch slid off its region was not initiated in / out of it.");
    input->message(window, WM_LBUTTONUP, 0, at(700, 500));
    require(input->getTouchIDInitiatedInRegion(rect(accelerate)) == -1 && input->takeCameraTouchReleases().empty() &&
                !input->drivingButtonTouched(),
            "A driving button touch's release left the touch or reported a camera touch.");
    // A swipe right across the Radio: getSwipeDirection 2.
    input->message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(40, 40)); // (20, 20)
    const long swipe = input->getTouchIDInitiatedInRegion(rect(radio));
    input->message(window, WM_MOUSEMOVE, MK_LBUTTON, at(80, 40)); // 20 units right
    require(swipe >= 0 && input->getSwipeDirection(swipe) == 2, "A swipe right on the Radio was not direction 2.");
    input->message(window, WM_LBUTTONUP, 0, at(80, 40));
    // Outside every region the left touch is the camera's.
    input->message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(400, 400));
    require(!input->drivingButtonTouched() && input->takeCameraTouchHold(), "A touch outside the buttons was not a camera hold.");
    input->message(window, WM_LBUTTONUP, 0, at(400, 400));
    require(input->takeCameraTouchReleases().size() == 1, "A camera touch beside the driving buttons was not released.");
    // F: a finger on the attack button from the press to the release, not the on-foot attack key.
    input->message(nullptr, WM_KEYDOWN, 'F', 0);
    const long finger = input->getTouchIDInitiatedInRegion(rect(attack));
    require(finger >= 0 && input->getTouchIDInRegion(rect(attack)) == finger && !input->takePunchPress() &&
                !input->punchHeld(),
            "F with the attack button shown was not a finger on it (or was the on-foot attack key).");
    input->message(nullptr, WM_KEYDOWN, 'F', 0); // auto-repeat: the same finger
    input->message(nullptr, WM_KEYUP, 'F', 0);
    require(input->getTouchIDInitiatedInRegion(rect(attack)) == -1 && !input->takePunchRelease(),
            "F's lift left the finger down or raised the on-foot release.");
    // R: a finger on the radio toggle; focus loss cancels it.
    input->message(nullptr, WM_KEYDOWN, 'R', 0);
    require(input->getTouchIDInitiatedInRegion(rect(toggle)) >= 0, "R was not a finger on the radio toggle.");
    input->message(nullptr, WM_KILLFOCUS, 0, 0);
    require(input->getTouchIDInitiatedInRegion(rect(toggle)) == -1, "Focus loss kept the radio toggle finger.");
    input->message(nullptr, WM_KEYUP, 'R', 0);
    // Gamepad Y / D-pad up: the same fingers.
    XINPUT_GAMEPAD pad{};
    pad.wButtons = XINPUT_GAMEPAD_Y | XINPUT_GAMEPAD_DPAD_UP;
    input->updateGamepad(pad);
    require(input->getTouchIDInitiatedInRegion(rect(attack)) >= 0 && input->getTouchIDInitiatedInRegion(rect(toggle)) >= 0 &&
                !input->takePunchPress() && !input->punchHeld(),
            "Gamepad Y / D-pad up were not fingers on the attack button and the radio toggle.");
    pad.wButtons = 0;
    input->updateGamepad(pad);
    require(input->getTouchIDInitiatedInRegion(rect(attack)) == -1 && input->getTouchIDInitiatedInRegion(rect(toggle)) == -1 &&
                !input->takePunchRelease(),
            "Gamepad Y / D-pad up's release left a finger down or raised the on-foot release.");
    // Hidden (no regions): F is the on-foot attack key again and no finger lands; a touch there is the camera's.
    input->setDrivingButtons({});
    input->message(nullptr, WM_KEYDOWN, 'F', 0);
    require(input->takePunchPress() && input->getTouchIDInitiatedInRegion(rect(attack)) == -1,
            "F with the attack button hidden was not the on-foot attack key.");
    input->message(nullptr, WM_KEYUP, 'F', 0);
    require(input->takePunchRelease(), "F's lift with the attack button hidden was not the on-foot release.");
    input->message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(860, 500));
    require(!input->drivingButtonTouched() && input->takeCameraTouchHold(),
            "A touch on a hidden driving button was not a camera touch.");
    input->message(window, WM_LBUTTONUP, 0, at(860, 500));
    DestroyWindow(window);
}

// OG-541: the ScriptManager +0x48 skip button (VirtualButton type 18) of a mission cinematic. A left touch begun inside its
// region (480 x 320 units) is the button's: no screen press (ScriptManager::update 0x33f8d6 skips checkScreenPress) and no
// camera touch; its release inside is one Released, outside none (Canceled); a touch begun outside is a press and a
// camera touch even when released on it; no region (hidden), no take; the menus and focus loss raise nothing.
void verifySkipButton()
{
    const auto window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 960, 640, nullptr, nullptr, nullptr, nullptr);
    require(window != nullptr, "No test window.");
    const auto at = [](int x, int y) { return static_cast<LPARAM>(MAKELONG(x, y)); };
    Win32TouchInput input(480, 320);
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(900, 40)); // (450, 20): no region yet, a press and a camera touch
    input.message(window, WM_LBUTTONUP, 0, at(900, 40));
    require(input.takePress() && input.takeSkipButtonRelease() == 0 && input.takeCameraTouchReleases().size() == 1,
            "A touch with the skip button hidden was not a press and a camera touch.");
    input.setSkipButtonRegion(std::array<float, 4>{390, -8, 480, 74});
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(900, 40));
    require(!input.takePress() && !input.takeCameraTouchHold(), "A touch on the skip button was a press or a camera hold.");
    input.message(window, WM_MOUSEMOVE, MK_LBUTTON, at(910, 60));
    input.message(window, WM_LBUTTONUP, 0, at(910, 60));
    require(input.takeSkipButtonRelease() == 1 && input.takeSkipButtonRelease() == 0 &&
                input.takeCameraTouchReleases().empty(),
            "The skip button's touch released inside its region was not one Released (or was a camera touch).");
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(900, 40));
    input.message(window, WM_LBUTTONUP, 0, at(400, 300)); // slid off: Canceled
    require(input.takeSkipButtonRelease() == 0 && input.takeCameraTouchReleases().empty() && !input.takePress(),
            "The skip button's touch released outside its region raised Released, a press or a camera touch.");
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(400, 300)); // outside: a press and a camera touch
    input.message(window, WM_LBUTTONUP, 0, at(900, 40));
    require(input.takePress() && input.takeSkipButtonRelease() == 0 && input.takeCameraTouchReleases().size() == 1,
            "A touch begun outside the skip button and released on it raised Released.");
    input.startMenuPointer();
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(900, 40));
    input.message(window, WM_LBUTTONUP, 0, at(900, 40));
    require(input.takeSkipButtonRelease() == 0, "A menu click raised the skip button's Released.");
    input.stopMenuPointer();
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(900, 40));
    input.message(nullptr, WM_KILLFOCUS, 0, 0);
    input.message(window, WM_LBUTTONUP, 0, at(900, 40));
    require(input.takeSkipButtonRelease() == 0, "A skip button Released survived focus loss.");
    input.setSkipButtonRegion(std::nullopt);
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(900, 40));
    input.message(window, WM_LBUTTONUP, 0, at(900, 40));
    require(input.takePress() && input.takeSkipButtonRelease() == 0,
            "A touch after the skip button was hidden was not a press.");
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

// OG-682: Win32TouchInput behind a real (hidden, never activated) window, as main.cpp's window procedure drives it: the
// capture messages that SetCapture / ReleaseCapture send reach message() inside the call.
LRESULT CALLBACK capturedMessage(HWND window, UINT type, WPARAM key, LPARAM at)
{
    auto* input = reinterpret_cast<Win32TouchInput*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (input && input->message(window, type, key, at)) return 0;
    return DefWindowProcW(window, type, key, at);
}

void verifyCapturedTouch()
{
    WNDCLASSW kind{};
    kind.lpfnWndProc = capturedMessage;
    kind.hInstance = GetModuleHandleW(nullptr);
    kind.lpszClassName = L"OpenGangstarCapturedTouch";
    require(RegisterClassW(&kind) != 0, "No test window class.");
    const auto window = CreateWindowExW(WS_EX_NOACTIVATE, kind.lpszClassName, L"", WS_POPUP, 0, 0, 960, 640, nullptr, nullptr,
                                        kind.hInstance, nullptr);
    require(window != nullptr, "No test window.");
    const auto owned = std::make_unique<Win32TouchInput>(short(480), short(320));
    auto& input = *owned;
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&input));
    // The object's words before points[0], the vtable pointer and TouchScreenBase::unknown4 (which nothing writes):
    // getID's points[-1].externalId is unknown4.
    std::array<unsigned char, sizeof(void*) + 4> head{};
    std::memcpy(head.data(), &input, head.size());
    const auto intact = [&](const char* when) {
        if (std::memcmp(head.data(), &input, head.size()) == 0) return;
        std::memcpy(&input, head.data(), head.size()); // so that the failure can be reported
        throw std::runtime_error(when);
    };
    const auto at = [](int x, int y) { return static_cast<LPARAM>(MAKELONG(x, y)); };
    const auto send = [&](UINT type, WPARAM key, int x, int y) { SendMessageW(window, type, key, at(x, y)); };
    const auto idle = [&](const char* what) {
        require(input.getTouchIDList().count == 0 && !input.takeCameraTouchHold() && !input.weaponButtonTouched() &&
                    !input.drivingButtonTouched() && !input.punchHeld() && GetCapture() != window, what);
    };
    // A second press while one is held: SetCapture sends WM_CAPTURECHANGED inside the call.
    send(WM_LBUTTONDOWN, MK_LBUTTON, 200, 100);
    require(GetCapture() == window && input.getTouchIDList().count == 1, "A press did not begin one captured touch.");
    send(WM_LBUTTONDOWN, MK_LBUTTON, 400, 300);
    intact("A second press while one was held wrote before the touch slots.");
    {
        const auto ids = input.getTouchIDList();
        require(GetCapture() == window && ids.count == 1, "A second press while one was held did not leave one captured touch.");
        const auto* first = input.getFirstTouchPoint(ids.ids[0]);
        const auto* point = input.getTouchPoint(ids.ids[0]);
        require(first && point && first->x == 200 && first->y == 150 && point->x == 200 && point->y == 150 &&
                    input.getNumPoints(ids.ids[0]) == 1,
                "The second press continued the first touch instead of beginning its own.");
    }
    require(input.takeCameraTouchHold() && input.cameraTouchSequence() == 2, "The second press was no camera touch of its own.");
    send(WM_MOUSEMOVE, MK_LBUTTON, 420, 300);
    send(WM_LBUTTONUP, 0, 420, 300);
    require(input.takeCameraTouchReleases().size() == 1, "The second press's release was not the only release.");
    idle("The second press's release left a touch or the capture.");
    send(WM_LBUTTONUP, 0, 420, 300); // the first press's late button-up
    require(input.takeCameraTouchReleases().empty(), "A button-up without a touch raised a release.");
    // The first touch was a HUD button's: the new one is judged by its own point.
    input.setWeaponButtonRegion(std::array<float, 4>{0, 0, 100, 100});
    input.setDrivingButtons({{-1, {300, 200, 400, 300}}});
    send(WM_LBUTTONDOWN, MK_LBUTTON, 100, 100);
    require(input.weaponButtonTouched(), "A press on the weapon button was not the button's.");
    send(WM_LBUTTONDOWN, MK_LBUTTON, 700, 500);
    require(!input.weaponButtonTouched() && input.drivingButtonTouched() && input.takeWeaponButtonRelease() == 0,
            "A press on a pedal during the weapon button's touch kept that touch or raised its Released.");
    send(WM_LBUTTONUP, 0, 700, 500);
    idle("The pedal's release left a touch or the capture.");
    // A lost button-up: the next move comes without MK_LBUTTON. The touch is cancelled, not released.
    send(WM_LBUTTONDOWN, MK_LBUTTON, 700, 500);
    send(WM_MOUSEMOVE, 0, 710, 500);
    idle("A lost button-up left the pedal pressed.");
    send(WM_LBUTTONDOWN, MK_LBUTTON, 100, 100);
    send(WM_MOUSEMOVE, 0, 100, 100);
    require(input.takeWeaponButtonRelease() == 0, "A lost button-up raised the weapon button's Released.");
    idle("A lost button-up left the weapon button touched.");
    input.setWeaponButtonRegion(std::nullopt);
    input.setDrivingButtons({});
    // The capture taken during a press (another window, WM_CANCELMODE), then the late moves and button-up.
    for (const bool cancelMode : {false, true}) {
        send(WM_LBUTTONDOWN, MK_LBUTTON, 200, 100);
        if (cancelMode) SendMessageW(window, WM_CANCELMODE, 0, 0);
        else ReleaseCapture();
        idle("A press survived the loss of the capture.");
        send(WM_MOUSEMOVE, MK_LBUTTON, 220, 100);
        send(WM_LBUTTONUP, 0, 220, 100);
        require(input.takeCameraTouchReleases().empty(), "A press whose capture was lost raised a release.");
        idle("A move after the loss of the capture began a touch.");
    }
    // A focus change during a press; a new press works.
    send(WM_LBUTTONDOWN, MK_LBUTTON, 200, 100);
    SendMessageW(window, WM_KILLFOCUS, 0, 0);
    idle("A press survived a focus change.");
    send(WM_LBUTTONUP, 0, 200, 100);
    send(WM_LBUTTONDOWN, MK_LBUTTON, 200, 100);
    require(input.getTouchIDList().count == 1 && GetCapture() == window, "No press after a focus change.");
    // A touch screen's contact during the mouse's press: Windows sends it as a second left press and button-up; the
    // mouse's own button-up comes last. A key finger keeps its own slot through all of it.
    input.setDrivingButtons({{0, {0, 0, 60, 60}}});
    send(WM_KEYDOWN, 'F', 0, 0);
    require(input.getTouchIDList().count == 2, "F was no finger beside the mouse's touch.");
    send(WM_LBUTTONDOWN, MK_LBUTTON, 600, 400);
    require(input.getTouchIDList().count == 2, "A contact during the mouse's press left other than one mouse touch and F.");
    send(WM_LBUTTONUP, 0, 600, 400);
    send(WM_LBUTTONUP, 0, 200, 100);
    require(input.getTouchIDList().count == 1 && input.takeCameraTouchReleases().size() == 1,
            "The contact's release did not leave F's finger alone or was not the one release.");
    send(WM_KEYUP, 'F', 0, 0);
    input.setDrivingButtons({});
    idle("The key's finger stayed.");
    // The menus see the cancelled press lift outside before the new one.
    input.startMenuPointer();
    send(WM_LBUTTONDOWN, MK_LBUTTON, 200, 100);
    send(WM_LBUTTONDOWN, MK_LBUTTON, 400, 300);
    {
        const auto& events = input.menuPointerEvents();
        require(events.size() == 3 && events[0].down && !events[1].down && events[1].x == -1 && events[2].down &&
                    events[2].x == 200 && events[2].y == 150,
                "The menu pointer did not see press, cancel, press.");
    }
    // A lost button-up in a menu: the press lifts outside every control, and the move that shows it is a hover.
    input.clearMenuPointerEvents();
    send(WM_MOUSEMOVE, 0, 300, 200);
    {
        const auto& events = input.menuPointerEvents();
        require(events.size() == 2 && !events[0].down && !events[0].motion && events[0].x == -1 && !events[1].down &&
                    events[1].motion && events[1].x == 150 && events[1].y == 100,
                "A lost button-up in a menu was no cancel and hover.");
    }
    idle("A lost button-up in a menu left a touch or the capture.");
    input.stopMenuPointer();
    // The camera drag: a second right press after a lost button-up still drags; a move without the button ends it.
    send(WM_RBUTTONDOWN, MK_RBUTTON, 200, 100);
    send(WM_RBUTTONDOWN, MK_RBUTTON, 300, 100);
    send(WM_MOUSEMOVE, MK_RBUTTON, 320, 100);
    require(input.takeCameraDrag()[0] == 10, "A second right press while one was held did not drag from its own point.");
    send(WM_MOUSEMOVE, 0, 400, 100);
    require(input.takeCameraDrag()[0] == 0 && GetCapture() != window, "A lost right button-up kept the drag.");
    send(WM_RBUTTONUP, 0, 400, 100);
    require(input.takeCameraTaps().empty(), "A lost right button-up's drag became a tap.");
    // No slot is ever indexed out of range.
    for (const long slot : {-1L, 8L})
        for (int operation = 0; operation < 4; ++operation) {
            bool rejected = false;
            try {
                if (operation == 0) input.touchBegan({}, slot);
                if (operation == 1) input.touchMoved({}, slot);
                if (operation == 2) input.touchEnded({}, slot);
                if (operation == 3) input.touchCancelled({}, slot);
            } catch (const std::out_of_range&) {
                rejected = true;
            }
            require(rejected, "A touch id outside the eight slots was indexed.");
        }
    intact("A rejected touch id wrote before the touch slots.");
    // All eight slots taken: a press begins nothing and keeps no capture.
    for (long slot = 0; slot < 8; ++slot) input.touchBegan({1, 1}, slot);
    send(WM_LBUTTONDOWN, MK_LBUTTON, 200, 100);
    require(GetCapture() != window && !input.takeCameraTouchHold() && input.getTouchIDList().count == 8,
            "A press without a free slot began a touch or kept the capture.");
    intact("A press without a free slot wrote before the slots.");
    require(!IsWindowVisible(window) && GetForegroundWindow() != window, "The test window was shown.");
    SetWindowLongPtrW(window, GWLP_USERDATA, 0);
    DestroyWindow(window);
    UnregisterClassW(kind.lpszClassName, kind.hInstance);
}
}

// OG-705: what the menus outside the retail session's play input get: the keys, and who has a finger on the screen.
void verifyMenuKeys()
{
    const auto window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 960, 640, nullptr, nullptr, nullptr, nullptr);
    require(window != nullptr, "No test window.");
    const auto at = [](int x, int y) { return static_cast<LPARAM>(MAKELONG(x, y)); };
    Win32TouchInput input(480, 320);
    input.message(window, WM_KEYDOWN, VK_RETURN, 0);
    input.message(window, WM_KEYUP, VK_RETURN, 0);
    require(input.takeMenuKeys().empty(), "Keys outside a menu were queued for it.");
    require(input.takeConfirmPress() && !input.takeConfirmPress(), "Enter outside a menu is not one press of the screen.");
    input.message(window, WM_KEYDOWN, VK_SPACE, 0);
    input.startMenuPointer();
    require(!input.takeConfirmPress(), "A press from before a menu is one after it.");
    input.message(window, WM_KEYUP, VK_SPACE, 0);
    (void)input.takeMenuKeys();
    input.message(window, WM_KEYDOWN, VK_DOWN, 0);
    input.message(window, WM_KEYDOWN, VK_DOWN, 0); // Windows' repeat
    input.message(window, WM_KEYUP, VK_DOWN, 0);
    input.message(window, WM_KEYDOWN, VK_RETURN, 0);
    input.message(window, WM_KILLFOCUS, 0, 0);
    const auto keys = input.takeMenuKeys();
    require(keys.size() == 4 && keys[0].kind == PlayKeyEvent::down && keys[0].key == VK_DOWN && keys[1].kind == PlayKeyEvent::up &&
                keys[2].kind == PlayKeyEvent::down && keys[2].key == VK_RETURN && keys[3].kind == PlayKeyEvent::focusLost &&
                input.takeMenuKeys().empty() && !input.takeConfirmPress(),
            "A menu's keys were not queued once each, with the loss of the focus.");
    input.message(window, WM_KEYDOWN, VK_UP, 0);
    input.stopMenuPointer();
    require(input.takeMenuKeys().empty(), "Keys of a closed menu were kept for the next one.");

    require(!input.pointerDown() && !input.keyTouchDown(), "A finger before any.");
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(100, 100));
    require(input.pointerDown() && !input.keyTouchDown(), "The mouse button is not a finger of the player's.");
    input.message(window, WM_LBUTTONUP, 0, at(100, 100));
    require(!input.pointerDown(), "The mouse's finger stayed.");
    input.startPlayInput();
    input.message(window, WM_KEYDOWN, VK_DOWN, 0);
    require(input.takeMenuKeys().empty() && input.takePlayKeys().size() == 1, "The play input's keys went to the menu queue.");
    input.keyTouch(window, at(66, 66), true);
    require(!input.pointerDown() && input.keyTouchDown(), "The Android key's touch counts as the mouse.");
    input.keyTouch(window, at(66, 66), false);
    input.message(window, WM_RBUTTONDOWN, MK_RBUTTON, at(200, 100));
    require(input.pointerDown(), "The right button is not a finger of the player's.");
    input.message(window, WM_RBUTTONUP, 0, at(200, 100));
    require(!input.pointerDown() && !input.keyTouchDown(), "A finger stayed.");
    DestroyWindow(window);

    XINPUT_GAMEPAD pad{};
    Win32TouchInput game(480, 320);
    pad.wButtons = XINPUT_GAMEPAD_A;
    game.updateGamepad(pad);
    require(game.takeConfirmPress(), "Gamepad A outside a menu is not a press of the screen.");
}

// OG-677: the retail session's input: queued keys, the right button as a second finger, the fingers of the keys, and the
// gamepads merged into one.
void verifyPlayInput()
{
    const auto window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 960, 640, nullptr, nullptr, nullptr, nullptr);
    require(window != nullptr, "No test window.");
    const auto at = [](int x, int y) { return static_cast<LPARAM>(MAKELONG(x, y)); };
    Win32TouchInput input(480, 320);
    input.message(window, WM_KEYDOWN, 'W', 0);
    require(input.takePlayKeys().empty(), "Keys were queued before startPlayInput.");
    input.startPlayInput();
    input.message(window, WM_KEYDOWN, 'W', 0);
    input.message(window, WM_KEYDOWN, 'W', 0);
    input.message(window, WM_KEYUP, 'W', 0);
    input.message(window, WM_KILLFOCUS, 0, 0);
    const auto keys = input.takePlayKeys();
    require(keys.size() == 4 && keys[0].kind == PlayKeyEvent::down && keys[0].key == 'W' && keys[1].kind == PlayKeyEvent::down &&
                keys[2].kind == PlayKeyEvent::up && keys[3].kind == PlayKeyEvent::focusLost && input.takePlayKeys().empty(),
            "The game window's keys were not queued in order, repeats and focus loss included.");

    // A key that is let go while Alt is down, and the window menu, which reads the keyboard itself: nothing stays held.
    input.message(window, WM_KEYDOWN, 'W', 0);
    input.message(window, WM_SYSKEYUP, 'W', 0);
    input.message(window, WM_KEYDOWN, 'D', 0);
    input.message(window, WM_ENTERMENULOOP, 0, 0);
    const auto alt = input.takePlayKeys();
    require(alt.size() == 4 && alt[1].kind == PlayKeyEvent::up && alt[1].key == 'W' && alt[3].kind == PlayKeyEvent::focusLost &&
                input.movement() == std::array{0.f, 0.f},
            "A key stayed held after Alt or the window menu.");

    // The touch of an Android key stays where it is while the mouse moves, and goes with the key.
    input.keyTouch(window, at(66, 66), true);
    input.message(window, WM_MOUSEMOVE, 0, at(300, 300));
    input.message(window, WM_LBUTTONUP, 0, at(300, 300));
    input.stepPlayMouse();
    auto held = input.getTouchIDList();
    require(held.count == 1 && input.getTouchPoint(held.ids[0])->x == 33, "The mouse moved or ended an Android key's touch.");
    input.keyTouch(window, at(66, 66), false);
    require(input.getTouchIDList().count == 0 && GetCapture() != window, "An Android key's touch stayed after its release.");
    input.keyTouch(window, at(66, 66), true);
    input.cancelKeyTouch(window);
    require(input.getTouchIDList().count == 0 && GetCapture() != window, "An Android key's touch was not cancelled.");
    input.keyTouch(window, at(66, 66), true); // the mouse button takes over
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(100, 100));
    input.cancelKeyTouch(window);
    input.message(window, WM_MOUSEMOVE, MK_LBUTTON, at(120, 100));
    input.stepPlayMouse();
    held = input.getTouchIDList();
    require(held.count == 1 && input.getTouchPoint(held.ids[0])->x == 60, "The mouse did not take over an Android key's touch.");
    input.message(window, WM_LBUTTONUP, 0, at(120, 100));
    require(input.getTouchIDList().count == 0, "The mouse's touch stayed after an Android key's.");

    // Both buttons are fingers, and each moves once per frame however many moves Windows sent.
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(100, 100));
    input.message(window, WM_RBUTTONDOWN, MK_LBUTTON | MK_RBUTTON, at(200, 100));
    auto ids = input.getTouchIDList();
    require(ids.count == 2 && input.takeCameraDrag() == std::array{0.f, 0.f}, "The right button is not a second finger.");
    const auto right = ids.ids[1];
    input.message(window, WM_MOUSEMOVE, MK_LBUTTON | MK_RBUTTON, at(240, 100));
    input.message(window, WM_MOUSEMOVE, MK_LBUTTON | MK_RBUTTON, at(260, 120));
    require(input.getTouchPoint(right)->x == 100, "A mouse finger moved between two frames.");
    input.stepPlayMouse();
    auto moved = input.getTouchDisplacement(right);
    require(input.getTouchPoint(right)->x == 130 && moved.x == 30 && moved.y == 10 && input.getTouchPoint(ids.ids[0])->x == 130,
            "The frame's mouse move did not carry its whole displacement to both fingers.");
    input.stepPlayMouse();
    moved = input.getTouchDisplacement(right);
    require(moved.x == 0 && moved.y == 0, "A still mouse finger kept its last displacement.");
    input.message(window, WM_LBUTTONUP, MK_RBUTTON, at(260, 120));
    require(input.getTouchIDList().count == 1 && GetCapture() == window, "The left button's release took the right finger along.");
    input.message(window, WM_RBUTTONUP, 0, at(260, 120));
    require(input.getTouchIDList().count == 0 && GetCapture() != window, "The right finger stayed after its release.");
    // A release that another program took, and a focus loss.
    input.message(window, WM_RBUTTONDOWN, MK_RBUTTON, at(200, 100));
    input.message(window, WM_MOUSEMOVE, 0, at(210, 100));
    require(input.getTouchIDList().count == 0, "The right finger stayed without its button.");
    input.message(window, WM_RBUTTONDOWN, MK_RBUTTON, at(200, 100));
    input.message(window, WM_KILLFOCUS, 0, 0);
    require(input.getTouchIDList().count == 0, "The right finger stayed after a focus loss.");

    // The fingers of the keys. The game can clear the touch screen; a slot taken over belongs to its new finger alone.
    const auto point = [](short x, short y) { return Point2D<short>(x, y); };
    require(!input.fingerDown(0x1000) && input.fingerBegan(0x1000, point(50, 60)) && input.fingerDown(0x1000),
            "A key's finger did not land.");
    input.fingerMoved(0x1000, point(70, 60));
    ids = input.getTouchIDList();
    require(ids.count == 1 && input.getTouchPoint(ids.ids[0])->x == 70, "A key's finger did not move.");
    input.clear();
    require(!input.fingerDown(0x1000), "A cleared finger still counts as down.");
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(100, 100));
    input.fingerEnded(0x1000);
    require(input.getTouchIDList().count == 1, "A cleared finger's end lifted the finger that has its slot now.");
    input.message(window, WM_LBUTTONUP, 0, at(100, 100));
    for (long i = 0; i < 8; ++i) require(input.fingerBegan(0x1000 + i, point(5, 5)), "Eight fingers did not fit.");
    require(!input.fingerBegan(0x1010, point(5, 5)) && !input.fingerDown(0x1010), "A ninth finger landed.");
    input.stopPlayInput();
    require(input.getTouchIDList().count == 0, "The keys' fingers stayed after stopPlayInput.");
    DestroyWindow(window);

    // Two gamepads are one; one that is unplugged takes only its own part away, and an empty slot is not asked each frame.
    std::array<bool, 4> plugged{false, true, false, true};
    std::array<XINPUT_GAMEPAD, 4> pads{};
    std::array<int, 4> asked{};
    pads[1].wButtons = XINPUT_GAMEPAD_A;
    pads[1].sThumbLX = 9000;
    pads[3].wButtons = XINPUT_GAMEPAD_B;
    pads[3].sThumbLX = -32768;
    pads[3].bRightTrigger = 200;
    const auto read = [&](DWORD i, XINPUT_STATE& state) -> DWORD {
        ++asked[i];
        if (!plugged[i]) return ERROR_DEVICE_NOT_CONNECTED;
        state.Gamepad = pads[i];
        return ERROR_SUCCESS;
    };
    auto pad = input.readGamepads(read, 1000);
    require(pad && pad->wButtons == (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B) && pad->sThumbLX == -32768 && pad->bRightTrigger == 200,
            "Two gamepads were not merged.");
    plugged[3] = false;
    pad = input.readGamepads(read, 1016);
    require(pad && pad->wButtons == XINPUT_GAMEPAD_A && pad->sThumbLX == 9000 && pad->bRightTrigger == 0,
            "An unplugged gamepad kept its controls held.");
    plugged[0] = true;
    pads[0].wButtons = XINPUT_GAMEPAD_X;
    pad = input.readGamepads(read, 1032);
    require(pad && pad->wButtons == XINPUT_GAMEPAD_A && asked[0] == 1, "An empty gamepad slot was asked in every frame.");
    pad = input.readGamepads(read, 1000 + Win32TouchInput::emptyGamepadRetryMs);
    require(pad && pad->wButtons == (XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_X), "A gamepad plugged in later was not found.");
    plugged = {};
    require(!input.readGamepads(read, 9000), "No gamepad connected still gave a state.");
    XINPUT_GAMEPAD raw{};
    raw.sThumbRY = 32767;
    raw.sThumbLX = XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE;
    raw.bLeftTrigger = 255;
    raw.bRightTrigger = XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
    input.updateGamepad(raw);
    const auto normal = input.normalizedGamepad();
    require(normal.left == std::array{0.f, 0.f} && std::abs(normal.right[1] - 1.f) < 0.001f && normal.leftTrigger == 1.f &&
                normal.rightTrigger == 0.f,
            "The gamepad state was not normalised.");
}

// OG-724: Application::Resume's TouchScreenBase::clear for everything this class keeps.
void verifyApplicationResumed(HWND window)
{
    const auto at = [](int x, int y) { return MAKELPARAM(x, y); };
    Win32TouchInput input(480, 320);
    input.startAndroidKeys();
    input.startPlayInput();
    input.message(window, WM_KEYDOWN, 'W', 0);
    input.message(window, WM_KEYDOWN, VK_ESCAPE, 0);
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(400, 300));
    input.message(window, WM_RBUTTONDOWN, MK_RBUTTON, at(420, 300));
    require(input.getTouchIDList().count == 2 && input.pointerDown(), "The two fingers are not down.");
    input.applicationResumed(window);
    require(input.getTouchIDList().count == 0 && !input.pointerDown() && !input.takePointer(), "A finger outlived the pause.");
    const auto keys = input.takePlayKeys();
    require(keys.size() == 1 && keys[0].kind == PlayKeyEvent::focusLost, "A key press outlived the pause.");
    require(input.takeAndroidKeys() == std::vector<AndroidKeyEvent>{{4, true}, {4, false}}, "The Back key is still down.");
    require(!input.takePress() && !input.takeConfirmPress() && input.takeCameraTouchReleases().empty(), "A press outlived the pause.");
    input.message(window, WM_LBUTTONUP, 0, at(400, 300)); // the click that brought the window back ends
    input.message(window, WM_RBUTTONUP, 0, at(420, 300));
    require(input.getTouchIDList().count == 0 && input.takeCameraTouchReleases().empty(), "The old click's end did something.");
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(400, 300));
    require(input.getTouchIDList().count == 1, "The next click is no finger.");
    input.message(window, WM_LBUTTONUP, 0, at(400, 300));

    // A menu that saw the press sees the finger gone, and no press that it has not seen yet.
    Win32TouchInput menu(480, 320);
    menu.startMenuPointer();
    menu.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(400, 300));
    menu.message(window, WM_KEYDOWN, VK_RETURN, 0);
    menu.applicationResumed(window);
    require(menu.menuPointerEvents().size() == 1 && !menu.menuPointerEvents()[0].down && !menu.menuPointerEvents()[0].motion,
            "The menu's pointer is not released once.");
    const auto menuKeys = menu.takeMenuKeys();
    require(menuKeys.size() == 1 && menuKeys[0].kind == PlayKeyEvent::focusLost && !menu.takeMenuNavigation().accept,
            "A menu key outlived the pause.");
}

int main() try {
    verifyCapturedTouch();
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
    verifySkipButton(); // OG-541
    verifyDrivingButtons();
    verifyDeviceScreenTouch();
    verifyMenuKeys();
    verifyPlayInput();
    {
        const HWND window = CreateWindowExW(WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP, 0, 0, 960, 640, nullptr, nullptr,
                                            GetModuleHandleW(nullptr), nullptr); // never shown
        require(window != nullptr, "Could not create a window.");
        verifyApplicationResumed(window);
        DestroyWindow(window);
    }
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
