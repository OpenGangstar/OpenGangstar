#pragma once

#include "TouchScreenBase.h"
#include "retail_device_screen.h"

#include <windows.h>
#include <xinput.h>

#include <algorithm>
#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

struct MenuPointerEvent {
    short x;
    short y;
    bool down;
    bool motion;
};

struct MenuNavigation {
    int step = 0;
    bool accept = false;
    bool back = false;
    int horizontal = 0;
};

// OG-479: one Android hardware key event (wrapper.cpp appOnKeyDown / appOnKeyUp): 4 KEYCODE_BACK, 82 KEYCODE_MENU.
struct AndroidKeyEvent {
    int key;
    bool down;
    bool operator==(const AndroidKeyEvent& other) const { return key == other.key && down == other.down; }
};

// OG-677: one keyboard message of the retail session's game window: a WM_KEYDOWN (Windows auto-repeat included), a
// WM_KEYUP, or the loss of the focus, which lets every key go.
struct PlayKeyEvent {
    enum Kind { down, up, focusLost };
    Kind kind = down;
    int key = 0; // the Windows virtual-key code; 0 for focusLost
};

// OG-677: a gamepad state in the units the control code uses: each stick with its XInput dead zone taken out (-1..1, y up),
// the triggers from 0 at XINPUT_GAMEPAD_TRIGGER_THRESHOLD to 1, and the XINPUT_GAMEPAD_* button bits.
struct NormalizedGamepad {
    std::array<float, 2> left{}, right{};
    float leftTrigger = 0, rightTrigger = 0;
    uint16_t buttons = 0;
};

// OG-677: the connected gamepads as one: a button that any of them holds is held, each trigger is the one pressed
// furthest, each stick the one pushed furthest. A gamepad that is unplugged only takes its own part away.
XINPUT_GAMEPAD mergeGamepads(const std::vector<XINPUT_GAMEPAD>& gamepads);

struct TouchIDList {
    std::array<long, 8> ids{};
    unsigned count = 0;
};

class Win32TouchInput final : public TouchScreenBase {
public:
    // A width x height touch screen over the client area, linearly (coordinate * bound / extent).
    Win32TouchInput(short width, short height);
    // OG-508: the device's touch screen (screen.width x screen.height): a client coordinate is a surface pixel of the
    // screen.windowWidth x screen.windowHeight surface (the client area scaled onto it), then appOnTouch 0x2d2510's
    // d2iz(coordinate * 0.6666) (retailAppOnTouchCoordinate). The legacy 480 x 320 screen keeps the linear mapping.
    explicit Win32TouchInput(const RetailDeviceScreen& screen);

    short getLeftBound() const override { return 0; }
    short getTopBound() const override { return 0; }
    short getRightBound() const override { return width - 1; }
    short getBottomBound() const override { return height - 1; }
    // OG-682: the original indexes points[id] unchecked. An id that is no touch slot (0..7) throws here instead.
    void touchBegan(const Point2D<short>& point, long id) override;
    void touchMoved(const Point2D<short>& point, long id) override;
    void touchEnded(const Point2D<short>& point, long id) override;
    void touchCancelled(const Point2D<short>& point, long id) override;
    bool message(HWND window, UINT type, WPARAM key, LPARAM coordinates);
    // OG-724: Application::Resume 0x2d4e89's TouchScreenBase::clear 0x34c399 for the fingers, keys and buttons of this
    // class: nothing from before the return acts after it, the click that brought the window back included.
    void applicationResumed(HWND window);
    bool takePress();
    // OG-763: the input of the intro movie (startup_loop.cpp). The skip button's touch region while the button is shown
    // (left, top, right, bottom; right and bottom exclusive; touch-screen units), nullopt while it is hidden. A left-button
    // touch that begins in it is the button's: no press of the screen (takePress), and a release in the region is one click.
    void setSkipButtonRegion(std::optional<std::array<float, 4>> region) { skipRegion = region; }
    int takeSkipButtonRelease() { return std::exchange(skipReleases, 0); }
    // OG-763: Enter, Space or gamepad A went down outside a menu.
    bool takeConfirmPress() { return std::exchange(confirmPressed, false); }
    // OG-677: reads every connected gamepad (mergeGamepads) while the window is in the foreground. An empty XInput slot is
    // asked again only every emptyGamepadRetryMs: XInputGetState is slow for a gamepad that is not there.
    void pollGamepad(HWND window);
    static constexpr ULONGLONG emptyGamepadRetryMs = 2000;
    using GamepadReader = std::function<DWORD(DWORD, XINPUT_STATE&)>;
    // The state pollGamepad passes on, read through `read` at the time `nowMs`; nullopt with no gamepad connected.
    std::optional<XINPUT_GAMEPAD> readGamepads(const GamepadReader& read, ULONGLONG nowMs);
    NormalizedGamepad normalizedGamepad() const;
    void updateGamepad(const XINPUT_GAMEPAD& state);
    void startMenuPointer();
    void stopMenuPointer() { menuPointer = false; pointerEvents.clear(); navigation = {}; menuKeys.clear(); }
    MenuNavigation takeMenuNavigation();
    // OG-705: the keys of a menu outside the retail session's play input (MenuKeyNavigation): each press, without Windows'
    // repeat, each release and the loss of the focus while the menu pointer is on.
    std::vector<PlayKeyEvent> takeMenuKeys() { return std::exchange(menuKeys, {}); }
    // A mouse button is down (its own touch, not an Android key's).
    bool pointerDown() const { return (mouseSlot >= 0 && !keyHoldsTouch) || rightSlot >= 0; }
    // The same for one frame of the menus: also a click that was over before the frame saw it (a tap on a touchpad).
    bool takePointer() { return std::exchange(pointerClicked, false) || pointerDown(); }
    bool keyTouchDown() const { return keyHoldsTouch; }
    // OG-479: the Android hardware keys of the retail session (RetailApplicationKeys): with them on, Esc and gamepad B
    // are KEYCODE_BACK (4) and the Applications key and gamepad Start are KEYCODE_MENU (82), each press and release
    // queued for takeAndroidKeys; Esc and B then no longer set the menu back key. Only the
    // game window's own messages and its foreground gamepad reach them (message / pollGamepad). Focus loss queues the
    // releases of the keys still held (Android delivers the key up).
    void startAndroidKeys() { androidKeys = true; }
    std::vector<AndroidKeyEvent> takeAndroidKeys() { return std::exchange(androidKeyEvents, {}); }
    // OG-677 review: the touch of an Android key (Application::ProcessKeyEvent 0x2d40fd posts it at a fixed point). It
    // goes the left button's way, but the mouse's own moves and button-up do not end it. A key let go without a touch
    // of its own (a cinematic drops the release) cancels what its press left (cancelKeyTouch).
    void keyTouch(HWND window, LPARAM coordinates, bool down);
    void cancelKeyTouch(HWND window);
    // OG-677: the retail session's own input, on while its world exists. The keyboard messages are queued for
    // takePlayKeys. The right mouse button is a second finger on the touch screen (CONTROLS.md). Each mouse finger moves
    // once per frame, in stepPlayMouse: it goes to its last position, or stays, which ends its displacement
    // (getTouchDisplacement keeps the last move's until the next one).
    void startPlayInput();
    void stopPlayInput();
    std::vector<PlayKeyEvent> takePlayKeys() { return std::exchange(playKeys, {}); }
    void stepPlayMouse();
    // OG-677: the fingers that stand for keys and gamepad controls, by external id (RetailControlTouchOp). fingerBegan
    // answers false when all eight touch slots are taken. fingerDown is false for a finger the game took off the
    // screen itself (TouchScreenBase::clear, clearTouchPoint).
    bool fingerBegan(long externalId, Point2D<short> point);
    void fingerMoved(long externalId, Point2D<short> point);
    void fingerEnded(long externalId);
    bool fingerDown(long externalId);
    const std::vector<MenuPointerEvent>& menuPointerEvents() const { return pointerEvents; }
    void clearMenuPointerEvents() { pointerEvents.clear(); }
    // One client coordinate (horizontal: x) of a client area `extent` pixels long, in touch-screen units (-1 for a
    // negative coordinate), as message() maps it.
    short touchCoordinate(int coordinate, bool horizontal, LONG extent) const;
    // The client pixel a touch-screen point comes from: the smoke tests' and the Android key owners' synthesized
    // touches. Linear: the pixel under (x + 0.5, y + 0.5); OG-508 (appOnTouch): the middle of the client pixels
    // message() maps onto the nearest whole point. Throws when no client pixel maps onto it.
    POINT clientPoint(float x, float y, const RECT& client) const;

private:
    // OG-682: the left-button touch ends without a release (touchCancelled). A HUD element routed over the touch
    // screen sees the touch gone, as after touchEnded (the original's 0x34c3c8 only calls touchCancelled 0x34c400):
    // VirtualButton::processTouchRelease 0x32c68d raises Released when the touch was in its region in the last routing
    // pass, else Canceled.
    void cancelMouseTouch();
    void recordPointer(MenuPointerEvent event);
    bool insideSkipRegion(Point2D<short> point) const;
    void androidKey(int key, bool down);
    // OG-677
    struct PlayFinger {
        long id = 0;
        long slot = -1;
    };
    static constexpr long mouseRightId = 2;
    bool playMessage(HWND window, UINT type, WPARAM key, LPARAM coordinates);
    void endRightFinger(HWND window);
    void claimSlot(long slot, const long* owner);
    template <class Predicate> void forgetFingers(Predicate predicate)
    {
        playFingers.erase(std::remove_if(playFingers.begin(), playFingers.end(), predicate), playFingers.end());
    }
    void releaseMouse(HWND window); // ends the mouse capture unless the right button's finger still needs it
    std::optional<Point2D<short>> clientTouch(HWND window, LPARAM coordinates) const;
    bool playInput = false;
    bool keyHoldsTouch = false; // mouseSlot is an Android key's touch (keyTouch)
    std::vector<PlayKeyEvent> playKeys;
    std::vector<PlayKeyEvent> menuKeys; // OG-705
    bool pointerClicked = false; // a mouse button went down since takePointer
    std::vector<PlayFinger> playFingers;
    long rightSlot = -1;
    std::optional<Point2D<short>> leftMoved, rightMoved; // where the mouse went since the last frame
    std::array<ULONGLONG, XUSER_MAX_COUNT> gamepadRetryMs{};
    bool androidKeys = false;
    std::array<bool, 2> androidHeld{}; // Back, Menu
    std::vector<AndroidKeyEvent> androidKeyEvents;
    short width;
    short height;
    short surfaceWidth = 0, surfaceHeight = 0; // OG-508: sWindowWidth / sWindowHeight (appOnTouch), 0: linear
    long mouseSlot = -1;
    bool pressed = false;
    bool menuPointer = false;
    MenuNavigation navigation;
    std::optional<std::array<float, 4>> skipRegion; // OG-763
    bool skipTouch = false;                         // the left button's touch is the skip button's
    int skipReleases = 0;
    bool confirmPressed = false;
    bool trackingLeave = false;
    std::vector<MenuPointerEvent> pointerEvents;
    std::array<bool, 256> keys{};
    XINPUT_GAMEPAD gamepad{};
};
