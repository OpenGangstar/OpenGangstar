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

// The left button's finger as the routing pass of the HUD reads it (retailHudRouteTouches, CHudManager::update 0x324399):
// the region it began in, the region it is in, and the direction of its swipe. Its press on the screen is one press
// (takePress: the splash).
void verifyRoutedTouch()
{
    const auto window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 960, 640, nullptr, nullptr, nullptr, nullptr);
    require(window != nullptr, "No test window.");
    const auto at = [](int x, int y) { return static_cast<LPARAM>(MAKELONG(x, y)); };
    const irr::core::rect<float> pedal(400, 200, 460, 300), radio(0, 0, 100, 40);
    auto input = std::make_unique<Win32TouchInput>(short(480), short(320)); // heap fixture (TouchScreenBase's slot table)
    input->message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(860, 500)); // (430, 250)
    const long finger = input->getTouchIDInitiatedInRegion(pedal);
    require(finger >= 0 && input->getTouchIDInRegion(pedal) == finger, "A touch on a button is not in its region.");
    require(input->takePress() && !input->takePress(), "A touch is not one press of the screen.");
    input->message(window, WM_MOUSEMOVE, MK_LBUTTON, at(700, 500)); // slid off: initiated in, no longer in
    require(input->getTouchIDInitiatedInRegion(pedal) == finger && input->getTouchIDInRegion(pedal) == -1,
            "A touch slid off its region was not initiated in / out of it.");
    input->message(window, WM_LBUTTONUP, 0, at(700, 500));
    require(input->getTouchIDInitiatedInRegion(pedal) == -1 && input->getTouchIDList().count == 0,
            "The release left the touch.");
    // A swipe right across the Radio: getSwipeDirection 2.
    input->message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(40, 40)); // (20, 20)
    const long swipe = input->getTouchIDInitiatedInRegion(radio);
    input->message(window, WM_MOUSEMOVE, MK_LBUTTON, at(80, 40)); // 20 units right
    require(swipe >= 0 && input->getSwipeDirection(swipe) == 2, "A swipe right on the Radio was not direction 2.");
    input->message(window, WM_LBUTTONUP, 0, at(80, 40));
    (void)input->takePress();
    input->message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(970, 40)); // right of the client area
    require(!input->takePress(), "A touch beside the screen is a press of it.");
    input->message(window, WM_LBUTTONUP, 0, at(970, 40));
    DestroyWindow(window);
}

// Before the main menu (logo, movie, splash) the right button is nothing: no finger, no mouse capture, and the left button is
// the finger whether the right one is held or not. The movie's skip button takes its click.
void verifyRightButtonBeforeMenu()
{
    const auto window = CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 0, 0, 960, 640, nullptr, nullptr, nullptr, nullptr);
    require(window != nullptr, "No test window.");
    const auto at = [](int x, int y) { return static_cast<LPARAM>(MAKELONG(x, y)); };
    Win32TouchInput input(480, 320);
    require(!input.message(window, WM_RBUTTONDOWN, MK_RBUTTON, at(200, 100)) && GetCapture() != window &&
                input.getTouchIDList().count == 0 && !input.pointerDown() && !input.takePress(),
            "The right button before the menu is a finger or holds the mouse.");
    input.message(window, WM_MOUSEMOVE, MK_RBUTTON, at(210, 100));
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON | MK_RBUTTON, at(200, 100));
    require(input.takePress() && input.getTouchIDList().count == 1 && GetCapture() == window,
            "The left button is no finger while the right one is held.");
    // The right button goes up and down under the left one's finger, which stays.
    input.message(window, WM_RBUTTONUP, MK_LBUTTON, at(200, 100));
    input.message(window, WM_RBUTTONDOWN, MK_LBUTTON | MK_RBUTTON, at(200, 100));
    input.message(window, WM_MOUSEMOVE, MK_LBUTTON | MK_RBUTTON, at(220, 100));
    const auto ids = input.getTouchIDList();
    require(ids.count == 1 && input.getTouchPoint(ids.ids[0])->x == 110 && GetCapture() == window,
            "The right button ended or stopped the left one's finger.");
    input.message(window, WM_LBUTTONUP, MK_RBUTTON, at(220, 100));
    require(input.getTouchIDList().count == 0 && GetCapture() != window, "The left button's release left its finger or the mouse.");
    // The skip button, with the right button held all the time.
    input.setSkipButtonRegion(std::array<float, 4>{200, 280, 245, 320});
    const auto click = [&](int downX, int downY, int upX, int upY) {
        input.message(window, WM_LBUTTONDOWN, MK_LBUTTON | MK_RBUTTON, at(downX, downY));
        require(input.takeSkipButtonRelease() == 0, "The skip button's press is its click.");
        input.message(window, WM_LBUTTONUP, MK_RBUTTON, at(upX, upY));
        return std::array<int, 2>{input.takePress(), input.takeSkipButtonRelease()};
    };
    require(click(440, 600, 440, 600) == std::array{0, 1}, "The skip button does not take the click while the right button is held.");
    require(click(440, 600, 440, 100) == std::array{0, 0}, "A press that left the skip button is a click or a press of the screen.");
    require(click(490, 600, 490, 600) == std::array{1, 0} && click(488, 600, 488, 600) == std::array{0, 1},
            "The skip button's region does not end before its right edge.");
    // A touch that is cancelled, and a click that the window's focus loss follows, are no click.
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(440, 600));
    input.message(window, WM_CANCELMODE, 0, 0);
    input.message(window, WM_LBUTTONUP, 0, at(440, 600));
    require(input.takeSkipButtonRelease() == 0, "A cancelled touch clicked the skip button.");
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(440, 600));
    input.message(window, WM_LBUTTONUP, 0, at(440, 600));
    input.message(window, WM_KEYDOWN, VK_RETURN, 0);
    input.message(window, WM_KILLFOCUS, 0, 0);
    require(input.takeSkipButtonRelease() == 0 && !input.takeConfirmPress(), "A click or a key outlived the loss of the focus.");
    input.setSkipButtonRegion(std::nullopt);
    require(click(440, 600, 440, 600) == std::array{1, 0}, "A hidden skip button took the click.");
    // Enter and Space confirm once for each press, outside a menu only.
    for (const WPARAM key : {VK_RETURN, VK_SPACE}) {
        input.message(window, WM_KEYDOWN, key, 0);
        input.message(window, WM_KEYDOWN, key, 0); // Windows' repeat
        require(input.takeConfirmPress() && !input.takeConfirmPress(), "Enter or Space is not one confirm press.");
        input.message(window, WM_KEYDOWN, key, 0);
        input.message(window, WM_KEYUP, key, 0);
        require(!input.takeConfirmPress(), "A held key confirmed again.");
    }
    input.message(window, WM_KEYDOWN, VK_RETURN, 0);
    input.message(window, WM_KEYUP, VK_RETURN, 0);
    input.startMenuPointer();
    require(!input.takeConfirmPress(), "A confirm press from before a menu outlived its start.");
    input.message(window, WM_KEYDOWN, VK_RETURN, 0);
    input.message(window, WM_KEYUP, VK_RETURN, 0);
    require(!input.takeConfirmPress(), "Enter in a menu is a confirm press.");
    require(!input.message(window, WM_RBUTTONDOWN, MK_RBUTTON, at(200, 100)) && GetCapture() != window,
            "A menu outside the play input took the right button.");
    // stopMenuPointer: what the menu had not taken is gone, and nothing more is queued for it.
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(200, 100));
    input.message(window, WM_KEYDOWN, VK_DOWN, 0);
    input.stopMenuPointer();
    input.message(window, WM_LBUTTONUP, 0, at(200, 100));
    input.message(window, WM_KEYUP, VK_DOWN, 0);
    require(input.menuPointerEvents().empty() && input.takeMenuKeys().empty() && input.takeMenuNavigation().step == 0,
            "A menu's input outlived stopMenuPointer.");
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
        const auto ids = input->getTouchIDList();
        require(ids.count == 1, "A device-screen click was not one touch.");
        const Point2D<short> point = *input->getTouchPoint(ids.ids[0]);
        input->message(window, WM_LBUTTONUP, 0, at(x, y));
        return std::array<int, 2>{int(point.x), int(point.y)};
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
        require(input.getTouchIDList().count == 0 && !input.pointerDown() && GetCapture() != window, what);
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
    send(WM_MOUSEMOVE, MK_LBUTTON, 420, 300);
    send(WM_LBUTTONUP, 0, 420, 300);
    idle("The second press's release left a touch or the capture.");
    send(WM_LBUTTONUP, 0, 420, 300); // the first press's late button-up
    idle("A button-up without a touch began one.");
    // A lost button-up: the next move comes without MK_LBUTTON. The touch is cancelled.
    send(WM_LBUTTONDOWN, MK_LBUTTON, 700, 500);
    send(WM_MOUSEMOVE, 0, 710, 500);
    idle("A lost button-up left the touch.");
    // The capture taken during a press (another window, WM_CANCELMODE), then the late moves and button-up.
    for (const bool cancelMode : {false, true}) {
        send(WM_LBUTTONDOWN, MK_LBUTTON, 200, 100);
        if (cancelMode) SendMessageW(window, WM_CANCELMODE, 0, 0);
        else ReleaseCapture();
        idle("A press survived the loss of the capture.");
        send(WM_MOUSEMOVE, MK_LBUTTON, 220, 100);
        send(WM_LBUTTONUP, 0, 220, 100);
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
    constexpr long key = 0x1000;
    require(input.fingerBegan(key, {30, 30}) && input.getTouchIDList().count == 2, "No key finger beside the mouse's touch.");
    send(WM_LBUTTONDOWN, MK_LBUTTON, 600, 400);
    require(input.getTouchIDList().count == 2, "A contact during the mouse's press left other than one mouse touch and the key's.");
    send(WM_LBUTTONUP, 0, 600, 400);
    send(WM_LBUTTONUP, 0, 200, 100);
    require(input.getTouchIDList().count == 1 && input.fingerDown(key) && !input.pointerDown(),
            "The contact's release did not leave the key's finger alone.");
    input.fingerEnded(key);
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
    // Before the menu, with the real capture messages: the right button, also one whose button-up went to another program,
    // leaves the mouse and the left button alone.
    const auto splash = std::make_unique<Win32TouchInput>(short(480), short(320));
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(splash.get()));
    send(WM_RBUTTONDOWN, MK_RBUTTON, 200, 100);
    send(WM_RBUTTONDOWN, MK_RBUTTON, 300, 100);
    require(GetCapture() != window, "The right button before the menu holds the mouse.");
    send(WM_LBUTTONDOWN, MK_LBUTTON | MK_RBUTTON, 300, 100);
    require(GetCapture() == window && splash->takePress(), "The held right button kept the left one without effect.");
    send(WM_MOUSEMOVE, MK_LBUTTON, 400, 100);
    require(splash->getTouchIDList().count == 1, "The lost right button-up ended the left button's finger.");
    send(WM_LBUTTONUP, 0, 400, 100);
    require(GetCapture() != window && splash->getTouchIDList().count == 0, "The left button's release kept the mouse.");
    SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(&input));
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
    require(GetCapture() != window && !input.pointerDown() && input.getTouchIDList().count == 8,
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
    input.message(window, WM_KEYDOWN, VK_SPACE, 0);
    input.startMenuPointer();
    require(!input.takeMenuNavigation().accept, "A press from before a menu is one in it.");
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
                input.takeMenuKeys().empty(),
            "A menu's keys were not queued once each, with the loss of the focus.");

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
    require(alt.size() == 4 && alt[1].kind == PlayKeyEvent::up && alt[1].key == 'W' && alt[3].kind == PlayKeyEvent::focusLost,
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
    require(ids.count == 2, "The right button is not a second finger.");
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
    // The same with the mouse as the old owner: a new finger took its slot.
    input.message(window, WM_LBUTTONDOWN, MK_LBUTTON, at(100, 100));
    input.clear();
    require(input.fingerBegan(0x1000, point(50, 60)), "A key's finger did not land after a clear.");
    input.message(window, WM_MOUSEMOVE, MK_LBUTTON, at(300, 200));
    input.stepPlayMouse();
    ids = input.getTouchIDList();
    require(ids.count == 1 && input.getTouchPoint(ids.ids[0])->x == 50, "A cleared mouse touch moved the finger that has its slot now.");
    input.message(window, WM_LBUTTONUP, 0, at(300, 200));
    require(input.fingerDown(0x1000), "A cleared mouse touch's end lifted the finger that has its slot now.");
    input.fingerEnded(0x1000);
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
    require(!input.takePress(), "A press outlived the pause.");
    input.message(window, WM_LBUTTONUP, 0, at(400, 300)); // the click that brought the window back ends
    input.message(window, WM_RBUTTONUP, 0, at(420, 300));
    require(input.getTouchIDList().count == 0 && !input.takePress() && !input.pointerDown(), "The old click's end did something.");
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
    require(input.normalizedGamepad().left == std::array{0.f, 0.f}, "Stick drift passed the dead zone.");
    state.sThumbLX = XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE / 2;
    input.updateGamepad(state);
    require(input.normalizedGamepad().left == std::array{0.f, 0.f}, "Stick drift inside the dead zone moved the stick.");
    state.sThumbLX = 32767;
    state.sThumbLY = 32767;
    state.bRightTrigger = 255;
    input.updateGamepad(state);
    auto pad = input.normalizedGamepad();
    require(std::abs(std::hypot(pad.left[0], pad.left[1]) - 1.f) < 0.001f, "Diagonal stick input was not bounded.");
    require(pad.rightTrigger == 1.f && pad.leftTrigger == 0.f, "A full trigger is not 1.");
    state.sThumbRY = XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE;
    input.updateGamepad(state);
    require(input.normalizedGamepad().right == std::array{0.f, 0.f}, "Camera stick drift passed the dead zone.");
    state.sThumbRY = 32767;
    state.wButtons = XINPUT_GAMEPAD_A | XINPUT_GAMEPAD_B | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_RIGHT_THUMB;
    input.updateGamepad(state);
    pad = input.normalizedGamepad();
    require(pad.buttons == state.wButtons && pad.right == std::array{0.f, 1.f}, "Controller buttons or the camera stick were not mapped.");
    require(input.takeAndroidKeys().empty(), "Gamepad B queued an Android key before startAndroidKeys.");
    input.message(nullptr, WM_KILLFOCUS, 0, 0);
    pad = input.normalizedGamepad();
    require(pad.left == std::array{0.f, 0.f} && pad.right == std::array{0.f, 0.f} && pad.rightTrigger == 0.f && pad.buttons == 0,
            "Focus loss retained the gamepad's controls.");
    {
        const auto navigation = input.takeMenuNavigation();
        require(navigation.step == 0 && navigation.horizontal == 0 && !navigation.accept && !navigation.back,
                "Controls outside a menu steered one.");
    }
    input.startMenuPointer();
    state.wButtons = XINPUT_GAMEPAD_DPAD_DOWN | XINPUT_GAMEPAD_DPAD_LEFT | XINPUT_GAMEPAD_A;
    input.updateGamepad(state);
    const auto navigation = input.takeMenuNavigation();
    require(navigation.step == 1 && navigation.horizontal == -1 && navigation.accept && !navigation.back,
            "The controller did not steer the menu.");
    input.updateGamepad(state);
    const auto held = input.takeMenuNavigation();
    require(held.step == 0 && held.horizontal == 0 && !held.accept, "A held controller button steered the menu again.");
    input.message(nullptr, WM_KEYDOWN, VK_ESCAPE, 0);
    require(input.takeMenuNavigation().back, "Esc is not the menu's back key.");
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
                    !keys.takeMenuNavigation().back,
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
    verifyRoutedTouch();
    verifyRightButtonBeforeMenu();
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
