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
    skipTouch = false; // OG-541: a cancelled touch raises no Released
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

bool Win32TouchInput::insideSkipRegion(Point2D<short> point) const
{
    if (!skipRegion || point.x < 0 || point.y < 0) return false;
    const float x = float(point.x), y = float(point.y);
    const auto& r = *skipRegion;
    return x >= r[0] && x < r[2] && y >= r[1] && y < r[3];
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
        skipTouch = false;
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
    if (menuPointer) {
        if (pressed & XINPUT_GAMEPAD_DPAD_UP) --navigation.step;
        if (pressed & XINPUT_GAMEPAD_DPAD_DOWN) ++navigation.step;
        if (pressed & XINPUT_GAMEPAD_DPAD_LEFT) --navigation.horizontal;
        if (pressed & XINPUT_GAMEPAD_DPAD_RIGHT) ++navigation.horizontal;
        if (pressed & XINPUT_GAMEPAD_A) navigation.accept = true;
        if (padBack) navigation.back = true;
    } else if (pressed & XINPUT_GAMEPAD_A) confirmPressed = true;
    gamepad = state;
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
            } else if (key == VK_RETURN || key == VK_SPACE) confirmPressed = true;
        }
        keys[key] = type == WM_KEYDOWN;
        return false;
    }
    if (type == WM_KILLFOCUS) {
        if (androidHeld[0]) androidKey(4, false);
        if (androidHeld[1]) androidKey(82, false);
        keys.fill(false);
        gamepad = {};
        navigation = {};
        confirmPressed = false;
        skipReleases = 0;
    }
    if (type == WM_MOUSELEAVE) {
        trackingLeave = false;
        if (mouseSlot < 0) recordPointer({-1, -1, false, true});
        return false;
    }
    if (type == WM_CAPTURECHANGED || type == WM_CANCELMODE || type == WM_KILLFOCUS) {
        if (mouseSlot >= 0) {
            cancelMouseTouch();
            if (type != WM_CAPTURECHANGED && GetCapture() == window)
                ReleaseCapture();
        } else if (type == WM_KILLFOCUS) {
            recordPointer({-1, -1, false, true});
        }
        return false;
    }
    // OG-682: a move without the button that is held: its button-up never came (another program took it).
    if (type == WM_MOUSEMOVE && mouseSlot >= 0 && !(key & MK_LBUTTON)) {
        cancelMouseTouch();
        releaseMouse(window);
        if (!menuPointer) return false;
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
        // OG-541, OG-763: a touch that begins on the shown skip button is the button's and no press of the screen.
        skipTouch = !menuPointer && insideSkipRegion(point);
        pressed = !skipTouch && point.x >= 0 && point.x < width && point.y >= 0 && point.y < height;
        recordPointer({point.x, point.y, true, false});
    } else if (type == WM_LBUTTONUP) {
        touchEnded(point, mouseSlot);
        mouseSlot = -1;
        leftMoved.reset();
        // VirtualButton::processTouchRelease 0x32c68d: Released while the touch is still in the region.
        if (std::exchange(skipTouch, false) && !menuPointer && valid && insideSkipRegion(point)) ++skipReleases;
        recordPointer({point.x, point.y, false, false});
        releaseMouse(window);
    } else if (mouseSlot >= 0) {
        if (playInput) leftMoved = point; // OG-677: stepPlayMouse moves the finger, once per frame
        else touchMoved(point, mouseSlot);
        recordPointer({point.x, point.y, true, true});
    } else {
        recordPointer({point.x, point.y, false, true});
    }
    return true;
}
