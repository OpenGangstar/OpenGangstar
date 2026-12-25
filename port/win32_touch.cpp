#include "win32_touch.h"

#include <windowsx.h>

#include <algorithm>
#include <cmath>
#include <limits>
#include <optional>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
std::array<float, 2> normalizedStick(float x, float y, float deadZone)
{
    const auto magnitude = std::hypot(x, y);
    if (magnitude <= deadZone) return {};
    const auto factor = (std::min(magnitude, 32767.f) - deadZone) / ((32767.f - deadZone) * magnitude);
    return {x * factor, y * factor};
}
}

// Native versions of the three touch operations that still use ARM assembly.
void TouchScreenBase::touchBegan(const Point2D<short>& point, long id)
{
    auto& slot = points[id];
    if (!slot.active) {
        slot.first = point;
        slot.swipeDirection = 0;
        slot.numPoints = 1;
        slot.previous = point;
    } else {
        slot.previous = slot.current;
    }
    slot.current = point;
    slot.hasPoints = true;
    slot.active = true;
    slot.lastTouchTime = currentTime;
    slotCount = std::max(slotCount, static_cast<int>(id + 1));
}

Point2D<short> TouchScreenBase::getTouchDisplacement(long id) const
{
    const auto& slot = points[id];
    if (!slot.active || !slot.hasPoints || (slot.current.x == slot.first.x && slot.current.y == slot.first.y))
        return {};
    return {static_cast<short>(slot.current.x - slot.previous.x),
            static_cast<short>(slot.current.y - slot.previous.y)};
}

TouchIDList TouchScreenBase::getTouchIDList() const
{
    TouchIDList list;
    for (long i = 0; i < static_cast<long>(list.ids.size()); ++i) {
        if (points[i].active)
            list.ids[list.count++] = i;
    }
    return list;
}

namespace {
// OG-682: TouchScreenBase has eight touch slots.
long touchSlot(long id)
{
    if (id < 0 || id >= static_cast<long>(TouchIDList{}.ids.size()))
        throw std::out_of_range("Win32TouchInput: touch id " + std::to_string(id) + " is no touch slot.");
    return id;
}
}

void Win32TouchInput::touchBegan(const Point2D<short>& point, long id)
{
    TouchScreenBase::touchBegan(point, touchSlot(id));
}

void Win32TouchInput::touchMoved(const Point2D<short>& point, long id)
{
    TouchScreenBase::touchMoved(point, touchSlot(id));
}

void Win32TouchInput::touchEnded(const Point2D<short>& point, long id)
{
    TouchScreenBase::touchEnded(point, touchSlot(id));
}

void Win32TouchInput::touchCancelled(const Point2D<short>& point, long id)
{
    TouchScreenBase::touchCancelled(point, touchSlot(id));
}

void Win32TouchInput::cancelMouseTouch()
{
    if (mouseSlot < 0) return;
    touchCancelled({}, std::exchange(mouseSlot, -1));
    keyHoldsTouch = false;
    leftMoved.reset();
    weaponTouch = false; // OG-497: a cancelled touch raises no Released
    skipTouch = false;   // OG-541: nor does the skip button's
    sniperAttackTouch = false; // OG-504: VirtualButton's Canceled (no handler takes it)
    sniperExitTouch = false;
    drivingTouch = false; // OG-525: the routing pass sees the touch gone
    recordPointer({-1, -1, false, false});
}

Win32TouchInput::Win32TouchInput(short width, short height) : width(width), height(height)
{
}

Win32TouchInput::Win32TouchInput(const RetailDeviceScreen& screen)
    : width(static_cast<short>(screen.width)), height(static_cast<short>(screen.height)),
      surfaceWidth(screen.legacy480 ? short(0) : static_cast<short>(screen.windowWidth)),
      surfaceHeight(screen.legacy480 ? short(0) : static_cast<short>(screen.windowHeight))
{
    if (screen.width <= 0 || screen.height <= 0 || (!screen.legacy480 && (screen.windowWidth <= 0 || screen.windowHeight <= 0)))
        throw std::invalid_argument("Win32TouchInput: the device screen and its surface must not be empty.");
}

short Win32TouchInput::touchCoordinate(int coordinate, bool horizontal, LONG extent) const
{
    if (coordinate < 0) return short(-1);
    const short bound = horizontal ? width : height;
    const short surface = horizontal ? surfaceWidth : surfaceHeight;
    // The legacy linear mapping, or OG-508: the client pixel scaled onto the surface (1:1 at the default client
    // area), then appOnTouch 0x2d2510's d2iz(surface * 0.6666).
    const LONG mapped = surface ? LONG(retailAppOnTouchCoordinate(int32_t(LONGLONG(coordinate) * surface / extent)))
                                : LONG(coordinate * int(bound) / extent);
    return static_cast<short>(std::clamp(mapped, LONG(std::numeric_limits<short>::min()),
                                         LONG(std::numeric_limits<short>::max())));
}

POINT Win32TouchInput::clientPoint(float x, float y, const RECT& client) const
{
    if (client.right <= 0 || client.bottom <= 0)
        throw std::runtime_error("Win32TouchInput::clientPoint: the window has no client area.");
    if (!surfaceWidth) // the legacy linear mapping's inverse, at the point's centre
        return {LONG((x + 0.5f) * float(client.right) / float(width)),
                LONG((y + 0.5f) * float(client.bottom) / float(height))};
    const auto inverse = [&](short value, bool horizontal, LONG extent) {
        // The client pixels mapping onto `value` form one run (the mapping is monotonic); its middle.
        const short bound = horizontal ? width : height;
        LONG first = -1, last = -1, nearest = 0;
        int distance = std::numeric_limits<int>::max();
        const LONG guess = LONG(LONGLONG(value) * extent / std::max<short>(bound, 1));
        // One touch unit spans about 1.5 surface pixels, extent / surface client pixels each: search past the run.
        const short surface = horizontal ? surfaceWidth : surfaceHeight;
        const LONG radius = 4 + LONG(3 * LONGLONG(extent) / surface);
        for (LONG c = std::max(0L, guess - radius); c <= std::min<LONG>(extent - 1, guess + radius); ++c) {
            const int off = std::abs(touchCoordinate(c, horizontal, extent) - value);
            if (off < distance) {
                distance = off;
                nearest = c;
            }
            if (off) continue;
            if (first < 0) first = c;
            last = c;
        }
        // OG-648: a client area with fewer pixels than the screen has points skips some: the nearest pixel.
        return first < 0 ? nearest : (first + last) / 2;
    };
    return {inverse(static_cast<short>(std::floor(x + 0.5f)), true, client.right),
            inverse(static_cast<short>(std::floor(y + 0.5f)), false, client.bottom)};
}

bool Win32TouchInput::takePress()
{
    const bool observed = pressed;
    pressed = false;
    return observed;
}

bool Win32TouchInput::takeCutsceneSkip()
{
    return std::exchange(cutsceneSkip, false);
}

bool Win32TouchInput::takeVehiclePress()
{
    const bool observed = vehiclePressed;
    vehiclePressed = false;
    return observed;
}

bool Win32TouchInput::takeTargetLockPress()
{
    return std::exchange(targetLockPressed, false);
}

bool Win32TouchInput::takePunchPress()
{
    return std::exchange(punchPressed, false);
}

bool Win32TouchInput::takePunchRelease()
{
    return std::exchange(punchReleased, false);
}

// OG-497: AnimatedButton's touch region (HudElement +0x18..+0x24, x2 / y2 exclusive as TouchScreenBase's region test)
// in the touch screen's own units.
bool Win32TouchInput::insideWeaponRegion(Point2D<short> point) const
{
    if (!weaponRegion || point.x < 0 || point.y < 0) return false;
    // OG-508: the region and the point share the touch screen's units (the device screen).
    const float x = float(point.x), y = float(point.y);
    const auto& r = *weaponRegion;
    return x >= r[0] && x < r[2] && y >= r[1] && y < r[3];
}

// OG-504: a VirtualButton's touch region (x2 / y2 exclusive), touch-screen units.
bool Win32TouchInput::insideRegion(const std::optional<std::array<float, 4>>& region, Point2D<short> point)
{
    if (!region || point.x < 0 || point.y < 0) return false;
    const float x = float(point.x), y = float(point.y);
    const auto& r = *region;
    return x >= r[0] && x < r[2] && y >= r[1] && y < r[3];
}

// OG-525: the driving IHud's routed elements and their key / gamepad fingers.
void Win32TouchInput::setDrivingButtons(std::vector<HudButtonRegion> buttons)
{
    drivingButtons = std::move(buttons);
}

const HudButtonRegion* Win32TouchInput::drivingButton(int32_t type) const
{
    for (const auto& button : drivingButtons)
        if (button.type == type) return &button;
    return nullptr;
}

bool Win32TouchInput::insideDrivingButton(Point2D<short> point) const
{
    for (const auto& button : drivingButtons)
        if (insideRegion(button.region, point)) return true;
    return false;
}

std::optional<long> Win32TouchInput::fingerSlot(int key) const
{
    for (const auto& [owner, slot] : fingers)
        if (owner == key) return slot;
    return std::nullopt;
}

bool Win32TouchInput::fingerDown(int key, int32_t type)
{
    if (menuPointer || fingerSlot(key) || !isEnabled()) return false;
    const auto* button = drivingButton(type);
    if (!button) return false;
    const long slot = getID(0x200 + key);
    if (slot < 0) return false;
    // The finger lands at the region's centre (TouchScreenBase's region test: x1 <= x < x2, y1 <= y < y2).
    const auto& r = button->region;
    const Point2D<short> centre(static_cast<short>(std::floor((r[0] + r[2]) / 2)),
                                static_cast<short>(std::floor((r[1] + r[3]) / 2)));
    update(double(GetTickCount64()) / 1000);
    touchBegan(centre, slot);
    fingers.emplace_back(key, slot);
    return true;
}

void Win32TouchInput::fingerUp(int key)
{
    for (auto it = fingers.begin(); it != fingers.end(); ++it) {
        if (it->first != key) continue;
        const auto* point = getTouchPoint(it->second);
        touchEnded(point ? *point : Point2D<short>{}, it->second);
        fingers.erase(it);
        return;
    }
}

std::vector<Point2D<short>> Win32TouchInput::fpsTouchPoints()
{
    std::vector<Point2D<short>> list;
    if (menuPointer || sniperAttackTouch || sniperExitTouch || weaponTouch || drivingTouch || skipTouch) return list;
    const auto ids = getTouchIDList();
    for (unsigned i = 0; i < ids.count; ++i)
        if (const auto* point = getTouchPoint(ids.ids[i])) list.push_back(*point);
    return list;
}

int Win32TouchInput::takeRadioStep()
{
    const auto step = radioStep;
    radioStep = 0;
    return step;
}

std::array<float, 2> Win32TouchInput::takeCameraDrag()
{
    const auto mouse = std::exchange(cameraDrag, {});
    if (cameraDragging || mouse != std::array<float, 2>{}) {
        dragSequence = rightTouchSequence;
        return mouse;
    }
    const auto stick = normalizedStick(gamepad.sThumbRX, gamepad.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE);
    dragSequence = stickTouchSequence;
    return {stick[0] * width, -stick[1] * height};
}

bool Win32TouchInput::takeCameraRecenter()
{
    return std::exchange(cameraRecenter, false);
}

std::vector<CameraTap> Win32TouchInput::takeCameraTaps()
{
    return std::exchange(cameraTaps, {});
}

std::vector<CameraTouchRelease> Win32TouchInput::takeCameraTouchReleases()
{
    return std::exchange(cameraTouchReleases, {});
}

// OG-454: the left camera touch while it is down (outside a menu): CHudManager::update 0x324399 passes the touch no HUD
// element claimed to its default receiver's processTouch (0x3245fc) in every frame it is active.
std::optional<CameraTouchHold> Win32TouchInput::takeCameraTouchHold()
{
    if (mouseSlot < 0 || menuPointer || weaponTouch || drivingTouch || skipTouch) return std::nullopt;
    leftTouch.held = true;
    return CameraTouchHold{leftTouch.sequence, leftTouchLast.x, leftTouchLast.y,
                           std::exchange(leftTouchDisplacement, {})};
}

void Win32TouchInput::startMenuPointer()
{
    pointerEvents.reserve(16);
    if (!menuPointer) menuKeys.clear();
    confirmPressed = false;
    pointerClicked = false;
    menuPointer = true;
}

MenuNavigation Win32TouchInput::takeMenuNavigation()
{
    return std::exchange(navigation, {});
}

void Win32TouchInput::androidKey(int key, bool down)
{
    // One press, then one release: Android sends no repeat while the key is held as Windows auto-repeat does.
    auto& held = androidHeld[key == 4 ? 0 : 1];
    if (held == down) return;
    held = down;
    androidKeyEvents.push_back({key, down});
}

void Win32TouchInput::applicationResumed(HWND window)
{
    playKeys.clear();
    menuKeys.clear();
    message(window, WM_KILLFOCUS, 0, 0); // queues the loss, which lets go what was held
    pressed = false;
    pointerClicked = false;
    pointerEvents.clear();
    recordPointer({-1, -1, false, false}); // a menu that saw the press sees the finger gone
    clear();
}

void Win32TouchInput::recordPointer(MenuPointerEvent event)
{
    if (!menuPointer) return;
    if (event.motion && !pointerEvents.empty() && pointerEvents.back().motion)
        pointerEvents.back() = event;
    else
        pointerEvents.push_back(event);
}

XINPUT_GAMEPAD mergeGamepads(const std::vector<XINPUT_GAMEPAD>& gamepads)
{
    XINPUT_GAMEPAD merged{};
    const auto further = [](SHORT& x, SHORT& y, SHORT otherX, SHORT otherY) {
        if (std::hypot(float(otherX), float(otherY)) <= std::hypot(float(x), float(y))) return;
        x = otherX;
        y = otherY;
    };
    for (const auto& pad : gamepads) {
        merged.wButtons |= pad.wButtons;
        merged.bLeftTrigger = std::max(merged.bLeftTrigger, pad.bLeftTrigger);
        merged.bRightTrigger = std::max(merged.bRightTrigger, pad.bRightTrigger);
        further(merged.sThumbLX, merged.sThumbLY, pad.sThumbLX, pad.sThumbLY);
        further(merged.sThumbRX, merged.sThumbRY, pad.sThumbRX, pad.sThumbRY);
    }
    return merged;
}

std::optional<XINPUT_GAMEPAD> Win32TouchInput::readGamepads(const GamepadReader& read, ULONGLONG nowMs)
{
    std::vector<XINPUT_GAMEPAD> connected;
    for (DWORD i = 0; i < gamepadRetryMs.size(); ++i) {
        if (nowMs < gamepadRetryMs[i]) continue;
        XINPUT_STATE state{};
        if (read(i, state) == ERROR_SUCCESS) {
            gamepadRetryMs[i] = 0;
            connected.push_back(state.Gamepad);
        } else {
            gamepadRetryMs[i] = nowMs + emptyGamepadRetryMs;
        }
    }
    if (connected.empty()) return std::nullopt;
    return mergeGamepads(connected);
}

NormalizedGamepad Win32TouchInput::normalizedGamepad() const
{
    const auto trigger = [](BYTE value) {
        constexpr float threshold = XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
        return std::max(0.f, (value - threshold) / (255.f - threshold));
    };
    return {normalizedStick(gamepad.sThumbLX, gamepad.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE),
            normalizedStick(gamepad.sThumbRX, gamepad.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE),
            trigger(gamepad.bLeftTrigger), trigger(gamepad.bRightTrigger), gamepad.wButtons};
}

// ---------------------------------------------------------------- OG-677 the retail session's keys and fingers
void Win32TouchInput::startPlayInput()
{
    playInput = true;
    playKeys.clear();
}

void Win32TouchInput::stopPlayInput()
{
    playInput = false;
    playKeys.clear();
    if (rightSlot >= 0) touchCancelled({}, std::exchange(rightSlot, -1));
    leftMoved.reset();
    rightMoved.reset();
    for (const auto& finger : playFingers)
        if (fingerDown(finger.id)) touchCancelled({}, finger.slot);
    playFingers.clear();
}

// TouchScreenBase::clear frees every slot, also those of fingers that are still down. The next finger can take such a
// slot, so the old owner must forget it: its later moves and its end would act on the new finger.
void Win32TouchInput::claimSlot(long slot, const long* owner)
{
    if (slot < 0) return;
    if (owner != &mouseSlot && mouseSlot == slot) {
        mouseSlot = -1;
        keyHoldsTouch = false;
        leftMoved.reset();
        weaponTouch = skipTouch = sniperAttackTouch = sniperExitTouch = drivingTouch = false;
    }
    if (owner != &rightSlot && rightSlot == slot) {
        rightSlot = -1;
        rightMoved.reset();
    }
    forgetFingers([&](const PlayFinger& finger) { return finger.slot == slot; });
}

void Win32TouchInput::keyTouch(HWND window, LPARAM coordinates, bool down)
{
    keyHoldsTouch = false;
    const bool clicked = pointerClicked;
    message(window, down ? WM_LBUTTONDOWN : WM_LBUTTONUP, down ? MK_LBUTTON : 0, coordinates);
    pointerClicked = clicked;
    keyHoldsTouch = down && mouseSlot >= 0;
}

void Win32TouchInput::cancelKeyTouch(HWND window)
{
    if (!keyHoldsTouch) return;
    cancelMouseTouch();
    releaseMouse(window);
}

void Win32TouchInput::releaseMouse(HWND window)
{
    if (rightSlot < 0 && GetCapture() == window) ReleaseCapture();
}

bool Win32TouchInput::fingerBegan(long externalId, Point2D<short> point)
{
    if (!isEnabled()) return false;
    const long slot = getID(externalId);
    if (slot < 0) return false;
    claimSlot(slot, nullptr);
    forgetFingers([&](const PlayFinger& finger) { return finger.id == externalId; });
    update(double(GetTickCount64()) / 1000);
    touchBegan(point, slot);
    playFingers.push_back({externalId, slot});
    return true;
}

bool Win32TouchInput::fingerDown(long externalId)
{
    for (const auto& finger : playFingers)
        if (finger.id == externalId) return getTouchPoint(finger.slot) != nullptr;
    return false;
}

void Win32TouchInput::fingerMoved(long externalId, Point2D<short> point)
{
    for (const auto& finger : playFingers)
        if (finger.id == externalId) touchMoved(point, finger.slot);
}

void Win32TouchInput::fingerEnded(long externalId)
{
    for (auto finger = playFingers.begin(); finger != playFingers.end(); ++finger) {
        if (finger->id != externalId) continue;
        if (const auto* point = getTouchPoint(finger->slot)) touchEnded(*point, finger->slot);
        playFingers.erase(finger);
        return;
    }
}

void Win32TouchInput::stepPlayMouse()
{
    const auto step = [&](long slot, std::optional<Point2D<short>>& moved) {
        const auto target = std::exchange(moved, std::nullopt);
        if (slot < 0) return;
        const auto* at = getTouchPoint(slot);
        if (!at) return; // the game cleared the touch screen
        touchMoved(target ? *target : Point2D<short>(*at), slot);
    };
    step(mouseSlot, leftMoved);
    step(rightSlot, rightMoved);
}

std::optional<Point2D<short>> Win32TouchInput::clientTouch(HWND window, LPARAM coordinates) const
{
    RECT client{};
    if (!GetClientRect(window, &client) || client.right <= 0 || client.bottom <= 0) return std::nullopt;
    return Point2D<short>(touchCoordinate(GET_X_LPARAM(coordinates), true, client.right),
                          touchCoordinate(GET_Y_LPARAM(coordinates), false, client.bottom));
}

void Win32TouchInput::endRightFinger(HWND window)
{
    if (rightSlot < 0) return;
    touchCancelled({}, std::exchange(rightSlot, -1));
    rightMoved.reset();
    if (mouseSlot < 0 && GetCapture() == window) ReleaseCapture();
}

// The messages the retail session takes itself; true when message() has nothing left to do for one.
bool Win32TouchInput::playMessage(HWND window, UINT type, WPARAM key, LPARAM coordinates)
{
    if (type == WM_KEYDOWN || type == WM_KEYUP) {
        playKeys.push_back({type == WM_KEYDOWN ? PlayKeyEvent::down : PlayKeyEvent::up, int(key)});
        return false;
    }
    if (type == WM_KILLFOCUS) playKeys.push_back({PlayKeyEvent::focusLost, 0});
    if (type == WM_KILLFOCUS || type == WM_CANCELMODE || type == WM_CAPTURECHANGED) {
        // The new owner of the capture can be this window itself (the other mouse button's SetCapture).
        if (type != WM_CAPTURECHANGED || reinterpret_cast<HWND>(coordinates) != window) endRightFinger(window);
        return false;
    }
    if (type == WM_RBUTTONDOWN) {
        const auto point = clientTouch(window, coordinates);
        if (!point || !isEnabled()) return true;
        if (rightSlot >= 0) touchCancelled({}, std::exchange(rightSlot, -1)); // its button-up never came
        rightMoved.reset();
        if (GetCapture() != window) SetCapture(window);
        rightSlot = getID(mouseRightId);
        claimSlot(rightSlot, &rightSlot);
        if (rightSlot < 0) {
            if (mouseSlot < 0 && GetCapture() == window) ReleaseCapture();
            return true;
        }
        update(double(GetTickCount64()) / 1000);
        touchBegan(*point, rightSlot);
        pointerClicked = true;
        return true;
    }
    if (type == WM_RBUTTONUP) {
        if (rightSlot < 0) return true;
        const auto point = clientTouch(window, coordinates);
        touchEnded(point ? *point : Point2D<short>(-1, -1), std::exchange(rightSlot, -1));
        rightMoved.reset();
        if (mouseSlot < 0 && GetCapture() == window) ReleaseCapture();
        return true;
    }
    if (type == WM_LBUTTONUP && mouseSlot < 0) { // its slot went to another finger (claimSlot)
        releaseMouse(window);
        return true;
    }
    if (type == WM_MOUSEMOVE && rightSlot >= 0) {
        if (!(key & MK_RBUTTON)) endRightFinger(window); // another program took the button-up
        else if (const auto point = clientTouch(window, coordinates)) rightMoved = point;
        return mouseSlot < 0;
    }
    return false;
}

void Win32TouchInput::pollGamepad(HWND window)
{
    std::optional<XINPUT_GAMEPAD> state;
    if (GetForegroundWindow() == window)
        state = readGamepads([](DWORD i, XINPUT_STATE& out) { return XInputGetState(i, &out); }, GetTickCount64());
    if (state)
        updateGamepad(*state);
    else {
        // OG-479: a gamepad key held when the window lost the foreground is released (the game window only).
        if (androidKeys && (gamepad.wButtons & XINPUT_GAMEPAD_B)) androidKey(4, false);
        if (androidKeys && (gamepad.wButtons & XINPUT_GAMEPAD_START)) androidKey(82, false);
        fingerUp(padFingerAttack); // OG-525: the gamepad's fingers lift with it
        fingerUp(padFingerRadio);
        gamepad = {};
    }
}

void Win32TouchInput::updateGamepad(const XINPUT_GAMEPAD& state)
{
    const auto pressed = state.wButtons & ~gamepad.wButtons;
    if (androidKeys) {
        const auto released = gamepad.wButtons & ~state.wButtons;
        if (pressed & XINPUT_GAMEPAD_B) androidKey(4, true);
        if (released & XINPUT_GAMEPAD_B) androidKey(4, false);
        if (pressed & XINPUT_GAMEPAD_START) androidKey(82, true);
        if (released & XINPUT_GAMEPAD_START) androidKey(82, false);
    }
    const bool padBack = !androidKeys && (pressed & XINPUT_GAMEPAD_B);
    // OG-525: gamepad Y on the driving attack button and D-pad up on the radio toggle are fingers (setDrivingButtons).
    const auto released = gamepad.wButtons & ~state.wButtons;
    bool padAttackFinger = false;
    if ((released & XINPUT_GAMEPAD_Y) && fingerSlot(padFingerAttack)) {
        padAttackFinger = true;
        fingerUp(padFingerAttack);
    }
    if (released & XINPUT_GAMEPAD_DPAD_UP) fingerUp(padFingerRadio);
    if (!menuPointer && (pressed & XINPUT_GAMEPAD_DPAD_UP)) fingerDown(padFingerRadio, 8);
    if (!menuPointer && (pressed & XINPUT_GAMEPAD_Y) && fingerDown(padFingerAttack, 0)) padAttackFinger = true;
    if (!menuPointer && !padAttackFinger && (released & XINPUT_GAMEPAD_Y)) punchReleased = true;
    // OG-497: the weapon button's finger lifts with RB (Released).
    if (!menuPointer && (gamepad.wButtons & ~state.wButtons & XINPUT_GAMEPAD_RIGHT_SHOULDER)) ++weaponReleases;
    // OG-504: the sniper exit button's finger lifts with LB while the sniper HUD shows it.
    if (!menuPointer && sniperExitRegion && (gamepad.wButtons & ~state.wButtons & XINPUT_GAMEPAD_LEFT_SHOULDER))
        ++exitSightReleases;
    if (menuPointer) {
        if (pressed & XINPUT_GAMEPAD_DPAD_UP) --navigation.step;
        if (pressed & XINPUT_GAMEPAD_DPAD_DOWN) ++navigation.step;
        if (pressed & XINPUT_GAMEPAD_DPAD_LEFT) --navigation.horizontal;
        if (pressed & XINPUT_GAMEPAD_DPAD_RIGHT) ++navigation.horizontal;
        if (pressed & XINPUT_GAMEPAD_A) navigation.accept = true;
        if (padBack) navigation.back = true;
    } else {
        if (pressed & XINPUT_GAMEPAD_A) vehiclePressed = confirmPressed = true;
        if (pressed & XINPUT_GAMEPAD_X) targetLockPressed = true;
        if ((pressed & XINPUT_GAMEPAD_Y) && !padAttackFinger) punchPressed = true;
        if (padBack) cutsceneSkip = true;
        if (pressed & XINPUT_GAMEPAD_RIGHT_THUMB) cameraRecenter = true;
        if (pressed & XINPUT_GAMEPAD_DPAD_LEFT) --radioStep;
        if (pressed & XINPUT_GAMEPAD_DPAD_RIGHT) ++radioStep;
    }
    // OG-454: the right stick out of its dead zone is one camera touch (its own sequence) until it returns.
    const bool stickOut = normalizedStick(state.sThumbRX, state.sThumbRY, XINPUT_GAMEPAD_RIGHT_THUMB_DEADZONE) !=
                          std::array<float, 2>{};
    if (!stickOut) stickTouchSequence = 0;
    else if (!stickTouchSequence) stickTouchSequence = ++cameraTouchCount;
    gamepad = state;
}

std::array<float, 2> Win32TouchInput::movement(bool driving) const
{
    const auto axis = [&](unsigned positive, unsigned positiveArrow, unsigned negative, unsigned negativeArrow) {
        return float(keys[positive] || keys[positiveArrow]) - float(keys[negative] || keys[negativeArrow]);
    };
    const std::array keyboard{axis('D', VK_RIGHT, 'A', VK_LEFT), axis('W', VK_UP, 'S', VK_DOWN)};
    if (keyboard[0] != 0 || keyboard[1] != 0) return keyboard;

    const auto pad = normalizedGamepad();
    const auto vertical = driving && (pad.rightTrigger > 0 || pad.leftTrigger > 0) ? pad.rightTrigger - pad.leftTrigger : pad.left[1];
    return {pad.left[0], vertical};
}

bool Win32TouchInput::message(HWND window, UINT type, WPARAM key, LPARAM coordinates)
{
    // OG-677 review: a key let go while Alt is down ends with WM_SYSKEYUP, and the window menu (Alt, F10, Alt+Space)
    // reads the keyboard itself, as another window would: no key may stay held through either.
    if (type == WM_SYSKEYUP && key != VK_MENU && key != VK_F10) type = WM_KEYUP;
    if (type == WM_ENTERMENULOOP) type = WM_KILLFOCUS;
    if (playInput && playMessage(window, type, key, coordinates)) return true; // OG-677
    if (menuPointer && !playInput) { // OG-705
        if (type == WM_KILLFOCUS) menuKeys.push_back({PlayKeyEvent::focusLost, 0});
        if ((type == WM_KEYDOWN || type == WM_KEYUP) && key < keys.size() && keys[key] != (type == WM_KEYDOWN))
            menuKeys.push_back({type == WM_KEYDOWN ? PlayKeyEvent::down : PlayKeyEvent::up, int(key)});
    }
    if (keyHoldsTouch && (type == WM_MOUSEMOVE || type == WM_LBUTTONUP)) return true;
    if ((type == WM_KEYDOWN || type == WM_KEYUP) && key < keys.size()) {
        if (androidKeys && (key == VK_ESCAPE || key == VK_APPS)) {
            androidKey(key == VK_ESCAPE ? 4 : 82, type == WM_KEYDOWN);
            keys[key] = type == WM_KEYDOWN;
            return false;
        }
        if (type == WM_KEYDOWN && !keys[key]) {
            if (menuPointer) {
                if (key == VK_UP) --navigation.step;
                if (key == VK_DOWN || key == VK_TAB) ++navigation.step;
                if (key == VK_LEFT) --navigation.horizontal;
                if (key == VK_RIGHT) ++navigation.horizontal;
                if (key == VK_RETURN || key == VK_SPACE) navigation.accept = true;
                if (key == VK_ESCAPE) navigation.back = true;
            } else if (key == VK_ESCAPE) cutsceneSkip = true;
            else if (key == VK_RETURN || key == VK_SPACE) confirmPressed = true;
            if (key == 'E') vehiclePressed = true;
            if (!menuPointer && key == 'Q') targetLockPressed = true;
            // OG-525: F on the visible driving attack button is its finger, not the on-foot attack key.
            if (!menuPointer && key == 'F' && !fingerDown('F', 0)) punchPressed = true;
            if (!menuPointer && key == 'R') fingerDown('R', 8); // OG-525: a finger on the radio toggle
            if (!menuPointer && key == VK_TAB) weaponKeyHeld = true; // OG-497: a finger on the weapon button
            if (key == VK_OEM_4) radioStep = -1;
            if (key == VK_OEM_6) radioStep = 1;
            if (!menuPointer && key == 'X' && sniperExitRegion) exitKeyHeld = true; // OG-504
        }
        // OG-504: SniperControlHandler::onKeyboardEvent's keys, each WM_KEYDOWN (Irrlicht's key repeat included).
        if (type == WM_KEYDOWN && !menuPointer && (sniperAttackRegion || sniperExitRegion) &&
            (key == 'Q' || key == 'E' || key == 'W' || key == 'A' || key == 'S' || key == 'D' || key == VK_LEFT ||
             key == VK_UP || key == VK_RIGHT || key == VK_DOWN))
            sniperKeys.push_back(int(key));
        if (type == WM_KEYUP && key == 'X' && std::exchange(exitKeyHeld, false) && !menuPointer) ++exitSightReleases;
        // OG-525: the key's finger lifts (wherever the key went down; the menus do not hold it).
        const bool fingerKey = type == WM_KEYUP && (key == 'F' || key == 'R') && fingerSlot(int(key));
        if (fingerKey) fingerUp(int(key));
        if (type == WM_KEYUP && keys[key] && !menuPointer && key == 'F' && !fingerKey) punchReleased = true;
        // OG-497: the weapon button's Released when Tab, pressed outside the menus, lifts outside them.
        if (type == WM_KEYUP && key == VK_TAB && std::exchange(weaponKeyHeld, false) && !menuPointer) ++weaponReleases;
        keys[key] = type == WM_KEYDOWN;
        return false;
    }
    if (type == WM_KILLFOCUS) {
        if (androidHeld[0]) androidKey(4, false);
        if (androidHeld[1]) androidKey(82, false);
        keys.fill(false);
        gamepad = {};
        navigation = {};
        cutsceneSkip = false;
        vehiclePressed = false;
        confirmPressed = false;
        targetLockPressed = false;
        punchPressed = false;
        punchReleased = false;
        weaponReleases = 0;
        weaponKeyHeld = false;
        skipReleases = 0;
        exitSightReleases = 0;
        exitKeyHeld = false;
        sniperKeys.clear();
        radioStep = 0;
        // OG-525: every key / gamepad finger is cancelled (touchCancelled: no Released for a VirtualButton that sees it
        // gone, which is Canceled at the next routing pass when it was used).
        for (const auto& [owner, slot] : fingers) touchCancelled({}, slot);
        fingers.clear();
        cameraTaps.clear();
        cameraTouchReleases.clear();
        cameraRecenter = false;
        cameraDrag = {};
    }
    if (type == WM_MOUSELEAVE) {
        trackingLeave = false;
        if (mouseSlot < 0) recordPointer({-1, -1, false, true});
        return false;
    }
    if (type == WM_CAPTURECHANGED || type == WM_CANCELMODE || type == WM_KILLFOCUS) {
        if (cameraDragging) {
            cameraDragging = false;
            cameraDrag = {};
            if (type != WM_CAPTURECHANGED && GetCapture() == window)
                ReleaseCapture();
        }
        if (mouseSlot >= 0) {
            cancelMouseTouch();
            if (type != WM_CAPTURECHANGED && GetCapture() == window)
                ReleaseCapture();
        } else if (type == WM_KILLFOCUS) {
            recordPointer({-1, -1, false, true});
        }
        return false;
    }
    // OG-682: a move without the button of the held touch or drag: its button-up never came (another program took it).
    if (type == WM_MOUSEMOVE && ((mouseSlot >= 0 && !(key & MK_LBUTTON)) || (cameraDragging && !(key & MK_RBUTTON)))) {
        cancelMouseTouch();
        if (std::exchange(cameraDragging, false)) cameraDrag = {};
        releaseMouse(window);
        if (!menuPointer) return false;
    }
    if (type == WM_RBUTTONDOWN && !menuPointer && mouseSlot < 0 && isEnabled()) {
        // OG-682: before the drag's state: a window that still has the capture (a lost WM_RBUTTONUP) gets
        // WM_CAPTURECHANGED inside SetCapture, which ends the old drag.
        SetCapture(window);
        cameraDragPosition = {GET_X_LPARAM(coordinates), GET_Y_LPARAM(coordinates)};
        cameraDragging = true;
        cameraDownMs = GetTickCount64();
        cameraTravel = {};
        rightTouchSequence = ++cameraTouchCount;
        return true;
    }
    if (cameraDragging) {
        if (type == WM_MOUSEMOVE || type == WM_RBUTTONUP) {
            const POINT point{GET_X_LPARAM(coordinates), GET_Y_LPARAM(coordinates)};
            RECT client{};
            if (GetClientRect(window, &client) && client.right > 0 && client.bottom > 0) {
                const std::array movement{
                    float(point.x - cameraDragPosition.x) * float(width) / float(client.right),
                    float(point.y - cameraDragPosition.y) * float(height) / float(client.bottom)};
                for (size_t axis = 0; axis < movement.size(); ++axis) {
                    cameraDrag[axis] += movement[axis];
                    cameraTravel[axis] += std::abs(movement[axis]);
                }
            }
            cameraDragPosition = point;
            if (type == WM_RBUTTONUP) {
                const auto releasedMs = GetTickCount64();
                // CameraManager treats short releases with at most nine pixels per axis as taps.
                if (releasedMs - cameraDownMs < 500 && cameraTravel[0] <= 9 && cameraTravel[1] <= 9)
                    cameraTaps.push_back({releasedMs, rightTouchSequence});
                cameraDragging = false;
                if (GetCapture() == window) ReleaseCapture();
            }
            return true;
        }
        if (type == WM_LBUTTONDOWN || type == WM_LBUTTONUP) return true;
    }
    if (type != WM_LBUTTONDOWN && type != WM_MOUSEMOVE && type != WM_LBUTTONUP)
        return false;
    if (type == WM_LBUTTONUP && mouseSlot < 0)
        return false;
    if (type != WM_LBUTTONUP && (!isEnabled() || (type == WM_MOUSEMOVE && mouseSlot < 0 && !menuPointer)))
        return false;

    RECT client{};
    const bool valid = GetClientRect(window, &client) && client.right > 0 && client.bottom > 0;
    if (!valid && type != WM_LBUTTONUP)
        return false;
    const Point2D<short> point(valid ? touchCoordinate(GET_X_LPARAM(coordinates), true, client.right) : short(-1),
                               valid ? touchCoordinate(GET_Y_LPARAM(coordinates), false, client.bottom) : short(-1));
    if (menuPointer && type == WM_MOUSEMOVE && !trackingLeave) {
        TRACKMOUSEEVENT tracking{sizeof tracking, TME_LEAVE, window, 0};
        trackingLeave = TrackMouseEvent(&tracking) != FALSE;
    }
    update(double(GetTickCount64()) / 1000);
    if (type == WM_LBUTTONDOWN) {
        // OG-682: a press while one is held (a lost WM_LBUTTONUP, or a touch screen's press during the mouse's) ends
        // the old touch first. SetCapture then comes before the new touch: a window that already has the capture gets
        // WM_CAPTURECHANGED inside the call, whose handler above cancels the touch mouseSlot names.
        cancelMouseTouch();
        SetCapture(window);
        constexpr long mouseId = 1;
        mouseSlot = getID(mouseId);
        claimSlot(mouseSlot, &mouseSlot);
        if (mouseSlot < 0) {
            releaseMouse(window);
            return false;
        }
        touchBegan(point, mouseSlot);
        pointerClicked = true;
        // OG-541: a touch begun on the shown skip button is the button's: no screen press (ScriptManager::update
        // 0x33f8d6..0x33f8fa skips checkScreenPress) and no camera touch.
        skipTouch = !menuPointer && insideRegion(skipRegion, point);
        pressed = !skipTouch && point.x >= 0 && point.x < width && point.y >= 0 && point.y < height;
        recordPointer({point.x, point.y, true, false});
        if (skipTouch) return true;
        // OG-497: a touch begun on the visible weapon button is the button's (no camera touch).
        weaponTouch = !menuPointer && insideWeaponRegion(point);
        if (weaponTouch) return true;
        // OG-504: the sniper HUD's attack / exit sight buttons take the touch begun on them.
        sniperAttackTouch = !menuPointer && insideRegion(sniperAttackRegion, point);
        sniperExitTouch = !menuPointer && !sniperAttackTouch && insideRegion(sniperExitRegion, point);
        if (sniperAttackTouch) punchPressed = true;
        if (sniperAttackTouch || sniperExitTouch) return true;
        // OG-525: a touch begun on a visible driving IHud element is the routing pass's (no camera touch).
        drivingTouch = !menuPointer && insideDrivingButton(point);
        if (drivingTouch) return true;
        leftTouch = {GetTickCount64(), 0, point.x, point.y, {}, ++cameraTouchCount, false};
        leftTouchFirst = leftTouchLast = point;
        leftTouchDisplacement = {};
    } else if (type == WM_LBUTTONUP) {
        touchEnded(point, mouseSlot);
        mouseSlot = -1;
        leftMoved.reset();
        if (std::exchange(sniperAttackTouch, false)) {
            // OG-504: VirtualButton::processTouchRelease 0x32c68d: Released inside the region, else Canceled (which
            // SniperControlHandler::onEvent ignores).
            if (!menuPointer && valid && insideRegion(sniperAttackRegion, point)) punchReleased = true;
            recordPointer({point.x, point.y, false, false});
            releaseMouse(window);
            return true;
        }
        if (std::exchange(sniperExitTouch, false)) {
            if (!menuPointer && valid && insideRegion(sniperExitRegion, point)) ++exitSightReleases;
            recordPointer({point.x, point.y, false, false});
            releaseMouse(window);
            return true;
        }
        if (std::exchange(drivingTouch, false)) {
            // OG-525: touchEnded above: the routing pass's VirtualButton::processTouchRelease 0x32c68d raises Released
            // (the touch was in the region the frame before) or Canceled.
            recordPointer({point.x, point.y, false, false});
            releaseMouse(window);
            return true;
        }
        if (std::exchange(skipTouch, false)) {
            // OG-541: VirtualButton::processTouchRelease 0x32c68d: Released while the touch is still in the region.
            if (!menuPointer && valid && insideRegion(skipRegion, point)) ++skipReleases;
            recordPointer({point.x, point.y, false, false});
            releaseMouse(window);
            return true;
        }
        if (std::exchange(weaponTouch, false)) {
            // OG-497: VirtualButton::processTouchRelease 0x32c68d: Released while the touch is still in the region.
            if (!menuPointer && valid && insideWeaponRegion(point)) ++weaponReleases;
            recordPointer({point.x, point.y, false, false});
            releaseMouse(window);
            return true;
        }
        // OG-449: outside a menu, the left button's touch is the camera finger's (CHudManager's default receiver,
        // CameraManager::processTouch / processTouchRelease); the release is reported with its touch point.
        if (!menuPointer && valid) {
            leftTouch.net = {point.x - leftTouchFirst.x, point.y - leftTouchFirst.y};
            leftTouch.releaseMs = GetTickCount64();
            leftTouch.x = point.x;
            leftTouch.y = point.y;
            cameraTouchReleases.push_back(leftTouch);
        }
        recordPointer({point.x, point.y, false, false});
        releaseMouse(window);
    } else if (mouseSlot >= 0) {
        if (playInput) leftMoved = point; // OG-677: stepPlayMouse moves the finger, once per frame
        else touchMoved(point, mouseSlot);
        recordPointer({point.x, point.y, true, true});
        if (weaponTouch || sniperAttackTouch || sniperExitTouch || drivingTouch || skipTouch)
            return true; // OG-497 / OG-504 / OG-525 / OG-541: no camera move
        leftTouchDisplacement[0] += point.x - leftTouchLast.x;
        leftTouchDisplacement[1] += point.y - leftTouchLast.y;
        leftTouch.x = point.x;
        leftTouch.y = point.y;
        leftTouchLast = point;
    } else {
        recordPointer({point.x, point.y, false, true});
    }
    return true;
}
