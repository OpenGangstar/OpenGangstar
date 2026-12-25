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

// OG-449: one left-button touch on the camera (the finger outside the HUD), reported at its release: the touch's
// down time, the release time, the last touch point in touch-screen units (the device screen, OG-508: the point
// processTouch stores and tappedTarget casts its ray from) and, OG-454, its displacement from the first point.
// `held`: a frame already took the touch while it was down (takeCameraTouchHold).
struct CameraTouchRelease {
    ULONGLONG touchMs = 0;
    ULONGLONG releaseMs = 0;
    short x = 0, y = 0;
    std::array<int, 2> net{};
    unsigned sequence = 0;  // OG-454: counts the camera touches of both buttons and the stick (1 for the first)
    bool held = false;
};

// OG-454: the left-button camera touch while it is down, taken once per frame: its point in touch-screen units and
// its displacement since the last take (CameraManager::processTouch's getTouchPoint / getTouchDisplacement).
struct CameraTouchHold {
    unsigned sequence = 0;
    short x = 0, y = 0;
    std::array<int, 2> displacement{};
};

// OG-454: one right-button tap (a short, still right press): its release time and its touch's sequence.
struct CameraTap {
    ULONGLONG releaseMs = 0;
    unsigned sequence = 0;
};

// OG-479: one Android hardware key event (wrapper.cpp appOnKeyDown / appOnKeyUp): 4 KEYCODE_BACK, 82 KEYCODE_MENU.
struct AndroidKeyEvent {
    int key;
    bool down;
    bool operator==(const AndroidKeyEvent& other) const { return key == other.key && down == other.down; }
};

// OG-525: one element of the driving IHud that CityRender's CHudManager routing pass reads from the touch screen: its
// EvVButton type (VirtualButton +0x2c / ToggleButton 8; -1 for the Radio SwipeButton, which has none) and its touch region
// (HudElement +0x18..+0x24, touch-screen units).
struct HudButtonRegion {
    int32_t type = -1;
    std::array<float, 4> region{};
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
    bool takeCutsceneSkip();
    bool takeVehiclePress();
    bool takeTargetLockPress();
    bool takePunchPress();
    // OG-453: the attack button's release (F up, gamepad Y up): COnFootControlHandler::handleAttackReleased 0x32e69d.
    bool takePunchRelease();
    // OG-496: the attack button is down (F held, gamepad Y held): VirtualButton's EvVirtualButton Held frames
    // (COnFootControlHandler::handleAttackHeld 0x32e6f9). Never during the menu pointer.
    bool punchHeld() const
    {
        return !menuPointer && ((keys['F'] && !fingerSlot('F')) ||
                                ((gamepad.wButtons & XINPUT_GAMEPAD_Y) && !fingerSlot(padFingerAttack)) ||
                                sniperAttackTouch);
    }
    // OG-525: the driving IHud's routed elements (CityRender's CHudManager::update 0x324399 routing pass over the
    // accelerate / brake / exit / attack VirtualButtons +60 / +64 / +96 / +100, ToggleButton +0x68 and Radio +0x6c) while
    // they are visible, in resetElements order. A left-button touch begun inside one is the HUD's, not the camera's: it
    // stays a TouchScreenBase touch (touchBegan / touchMoved / touchEnded) that the routing pass reads
    // (getTouchIDInitiatedInRegion / getTouchIDInRegion / getSwipeDirection), and no camera drag, tap or hold. Keys and
    // gamepad buttons are fingers on the original controls (CONTROLS.md "Platform adaptation"): F and gamepad Y on the
    // attack button (type 0), R and gamepad D-pad up on the radio toggle (type 8), each a TouchScreenBase touch at the
    // region's centre from the press to the release (external ids 0x200 + key). While F or Y is such a finger it is not
    // the on-foot attack key (takePunchPress / takePunchRelease / punchHeld).
    void setDrivingButtons(std::vector<HudButtonRegion> buttons);
    bool drivingButtonTouched() const { return drivingTouch; }
    // OG-504: the sniper HUD's VirtualButtons (CSniperHud: +0x7c hudButton124, type 0 attack; +0x78 hudButton120,
    // type 10 exit sight) while CHudManager::sniping's IHud shows them: setSniperButtonRegions gives their touch regions
    // (VirtualButton's frame rectangle, touch-screen units) or nullopt. A left-button touch begun inside the attack
    // region is the attack button's (its press is takePunchPress, its lift takePunchRelease, punchHeld while down: the
    // F key's); one begun inside the exit region raises, lifted inside it, one exit sight Released
    // (takeExitSightRelease). The X key and gamepad LB are a finger on the exit button. Neither touch is the camera's.
    // takeSniperKeys: the SniperControlHandler keyboard keys pressed (Q, E, W, A, S, D and the arrows, Windows key
    // repeat included: EvKeyboard presses), queued only while the sniper regions are set.
    void setSniperButtonRegions(std::optional<std::array<float, 4>> attack, std::optional<std::array<float, 4>> exit)
    {
        sniperAttackRegion = attack;
        sniperExitRegion = exit;
        if (!attack && !exit) sniperKeys.clear();
    }
    int takeExitSightRelease() { return std::exchange(exitSightReleases, 0); }
    std::vector<int> takeSniperKeys() { return std::exchange(sniperKeys, {}); }
    // OG-504: FPSCamera::updateTouchInputs' TouchScreenBase list: the active touches' current points, in id order
    // (getTouchIDList, getTouchPoint), outside the sniper buttons' touches and the menus.
    std::vector<Point2D<short>> fpsTouchPoints();
    int takeRadioStep();
    // OG-497: the HUD weapon button (CHudManager +0xbc weaponSelectorExtra, VirtualButton type 6) as CityRender's
    // finger, keyboard and gamepad reach it. setWeaponButtonRegion gives its touch region (AnimatedButton's
    // GetFrameFromAFrame rectangle, touch-screen units: left, top, right, bottom) while the button is visible, nullopt
    // while hidden. A left-button touch begun inside the region is the button's, not the camera's (CHudManager::update
    // routes a touch an element takes away from its default receiver): its release inside the region is
    // VirtualButton::processTouchRelease's Released (outside: Canceled, nothing). Tab and gamepad RB (right shoulder)
    // are a finger on the button: its release is Released. takeWeaponButtonRelease takes the Released events
    // (COnFootControlHandler::onEvent's type-6 Released: handleWeaponSwitched 0x32e589).
    void setWeaponButtonRegion(std::optional<std::array<float, 4>> region) { weaponRegion = region; }
    // OG-541: the ScriptManager +0x48 skip button (VirtualButton(cinematics_hud, frame 1, EvVButton 18), ScriptManager::
    // setup 0x33ebac) while a mission cinematic shows it: setSkipButtonRegion gives its touch region (VirtualButton's
    // frame rectangle, touch-screen units) or nullopt. A left-button touch begun inside it is the button's: not the
    // camera's and no screen press (ScriptManager::update 0x33f8d6 calls checkScreenPress only when no touch began in the
    // region); its release inside the region is VirtualButton::processTouchRelease 0x32c68d's Released (outside:
    // Canceled, nothing). takeSkipButtonRelease takes the Released events.
    void setSkipButtonRegion(std::optional<std::array<float, 4>> region) { skipRegion = region; }
    int takeSkipButtonRelease() { return std::exchange(skipReleases, 0); }
    int takeWeaponButtonRelease() { return std::exchange(weaponReleases, 0); }
    bool weaponButtonTouched() const { return weaponTouch; }
    std::array<float, 2> takeCameraDrag();
    // OG-454: the sequence of the touch the last takeCameraDrag came from (the right button's, or the right stick's
    // from when it left the dead zone); 0 for none.
    unsigned cameraDragSequence() const { return dragSequence; }
    bool takeCameraRecenter();
    std::vector<CameraTap> takeCameraTaps();
    std::vector<CameraTouchRelease> takeCameraTouchReleases();
    std::optional<CameraTouchHold> takeCameraTouchHold();
    unsigned cameraTouchSequence() const { return cameraTouchCount; }  // the last camera touch's `sequence` (0: none)
    std::array<float, 2> movement(bool driving = false) const;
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
    // CityRender: Enter, Space or gamepad A outside its menus, a press of the screen where a caption, a dialog or the
    // failure screen waits for one.
    bool takeConfirmPress() { return std::exchange(confirmPressed, false); }
    // OG-479: the Android hardware keys of the retail session (RetailApplicationKeys): with them on, Esc and gamepad B
    // are KEYCODE_BACK (4) and the Applications key and gamepad Start are KEYCODE_MENU (82), each press and release
    // queued for takeAndroidKeys; Esc and B then no longer set the menu back key or the cutscene skip. Only the game
    // window's own messages and its foreground gamepad reach them (message / pollGamepad). Focus loss queues the
    // releases of the keys still held (Android delivers the key up).
    void startAndroidKeys() { androidKeys = true; }
    std::vector<AndroidKeyEvent> takeAndroidKeys() { return std::exchange(androidKeyEvents, {}); }
    // OG-677 review: the touch of an Android key (Application::ProcessKeyEvent 0x2d40fd posts it at a fixed point). It
    // goes the left button's way, but the mouse's own moves and button-up do not end it. A key let go without a touch
    // of its own (a cinematic drops the release) cancels what its press left (cancelKeyTouch).
    void keyTouch(HWND window, LPARAM coordinates, bool down);
    void cancelKeyTouch(HWND window);
    // OG-677: the retail session's own input, on while its world exists. The keyboard messages are queued for
    // takePlayKeys. The right mouse button is a second finger on the touch screen (CONTROLS.md) and not CityRender's
    // summed drag. Each mouse finger moves once per frame, in stepPlayMouse: it goes to its last position, or stays,
    // which ends its displacement (getTouchDisplacement keeps the last move's until the next one).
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
    // OG-682: the left-button touch ends without a release (touchCancelled): no camera release or tap and no Released of
    // the buttons this class tracks. A HUD element routed over the touch screen sees the touch gone, as after touchEnded
    // (the original's 0x34c3c8 only calls touchCancelled 0x34c400): VirtualButton::processTouchRelease 0x32c68d raises
    // Released when the touch was in its region in the last routing pass, else Canceled.
    void cancelMouseTouch();
    void recordPointer(MenuPointerEvent event);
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
    bool confirmPressed = false;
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
    bool cutsceneSkip = false;
    bool vehiclePressed = false;
    bool targetLockPressed = false;
    bool punchPressed = false;
    bool punchReleased = false;
    int radioStep = 0;
    std::optional<std::array<float, 4>> weaponRegion; // OG-497
    bool weaponTouch = false;                          // the left-button touch is the weapon button's
    bool weaponKeyHeld = false;                        // Tab went down outside the menus
    int weaponReleases = 0;
    std::optional<std::array<float, 4>> skipRegion; // OG-541
    bool skipTouch = false;                          // the left-button touch is the skip button's
    int skipReleases = 0;
    bool insideWeaponRegion(Point2D<short> point) const;
    std::optional<std::array<float, 4>> sniperAttackRegion, sniperExitRegion; // OG-504
    bool sniperAttackTouch = false, sniperExitTouch = false, exitKeyHeld = false;
    int exitSightReleases = 0;
    std::vector<int> sniperKeys;
    // OG-525: the driving IHud's routed elements and their fingers.
    std::vector<HudButtonRegion> drivingButtons;
    bool drivingTouch = false; // the left-button touch began on a driving IHud element
    static constexpr int padFingerAttack = 0x100 + 0x8000, padFingerRadio = 0x100 + 0x0001; // gamepad Y / D-pad up
    std::vector<std::pair<int, long>> fingers; // (key or pad finger, touch slot)
    std::optional<long> fingerSlot(int key) const;
    const HudButtonRegion* drivingButton(int32_t type) const;
    bool insideDrivingButton(Point2D<short> point) const;
    // A finger on the driving element of `type`: true when the key's touch began (the element is shown).
    bool fingerDown(int key, int32_t type);
    void fingerUp(int key);
    static bool insideRegion(const std::optional<std::array<float, 4>>& region, Point2D<short> point);
    bool menuPointer = false;
    MenuNavigation navigation;
    bool cameraDragging = false;
    bool cameraRecenter = false;
    POINT cameraDragPosition{};
    ULONGLONG cameraDownMs = 0;
    std::array<float, 2> cameraTravel{};
    std::vector<CameraTap> cameraTaps;
    std::vector<CameraTouchRelease> cameraTouchReleases;
    CameraTouchRelease leftTouch;
    Point2D<short> leftTouchFirst{};
    Point2D<short> leftTouchLast{};
    std::array<int, 2> leftTouchDisplacement{};
    unsigned cameraTouchCount = 0;
    unsigned rightTouchSequence = 0;
    unsigned stickTouchSequence = 0;  // 0 while the right stick is in its dead zone
    unsigned dragSequence = 0;
    std::array<float, 2> cameraDrag{};
    bool trackingLeave = false;
    std::vector<MenuPointerEvent> pointerEvents;
    std::array<bool, 256> keys{};
    XINPUT_GAMEPAD gamepad{};
};
