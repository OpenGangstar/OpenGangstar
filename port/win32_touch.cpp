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
        LONG first = -1, last = -1;
        const LONG guess = LONG(LONGLONG(value) * extent / std::max<short>(bound, 1));
        // One touch unit spans about 1.5 surface pixels, extent / surface client pixels each: search past the run.
        const short surface = horizontal ? surfaceWidth : surfaceHeight;
        const LONG radius = 4 + LONG(3 * LONGLONG(extent) / surface);
        for (LONG c = std::max(0L, guess - radius); c <= std::min<LONG>(extent - 1, guess + radius); ++c) {
            if (touchCoordinate(c, horizontal, extent) != value) continue;
            if (first < 0) first = c;
            last = c;
        }
        if (first < 0)
            throw std::runtime_error("Win32TouchInput::clientPoint: no client pixel maps onto touch coordinate " +
                                     std::to_string(value) + ".");
        return (first + last) / 2;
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

std::vector<Point2D<short>> Win32TouchInput::fpsTouchPoints()
{
    std::vector<Point2D<short>> list;
    if (menuPointer || sniperAttackTouch || sniperExitTouch || weaponTouch) return list;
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
    if (mouseSlot < 0 || menuPointer || weaponTouch) return std::nullopt;
    leftTouch.held = true;
    return CameraTouchHold{leftTouch.sequence, leftTouchLast.x, leftTouchLast.y,
                           std::exchange(leftTouchDisplacement, {})};
}

void Win32TouchInput::startMenuPointer()
{
    pointerEvents.reserve(16);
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

void Win32TouchInput::recordPointer(MenuPointerEvent event)
{
    if (!menuPointer) return;
    if (event.motion && !pointerEvents.empty() && pointerEvents.back().motion)
        pointerEvents.back() = event;
    else
        pointerEvents.push_back(event);
}

void Win32TouchInput::pollGamepad(HWND window)
{
    XINPUT_STATE state{};
    if (GetForegroundWindow() == window && XInputGetState(0, &state) == ERROR_SUCCESS)
        updateGamepad(state.Gamepad);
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
    if (!menuPointer && (gamepad.wButtons & ~state.wButtons & XINPUT_GAMEPAD_Y)) punchReleased = true;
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
        if (pressed & XINPUT_GAMEPAD_A) vehiclePressed = true;
        if (pressed & XINPUT_GAMEPAD_X) targetLockPressed = true;
        if (pressed & XINPUT_GAMEPAD_Y) punchPressed = true;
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

    const auto stick = normalizedStick(gamepad.sThumbLX, gamepad.sThumbLY, XINPUT_GAMEPAD_LEFT_THUMB_DEADZONE);
    const auto trigger = [](BYTE value) {
        constexpr float threshold = XINPUT_GAMEPAD_TRIGGER_THRESHOLD;
        return std::max(0.f, (value - threshold) / (255.f - threshold));
    };
    const auto accelerate = trigger(gamepad.bRightTrigger), brake = trigger(gamepad.bLeftTrigger);
    const auto vertical = driving && (accelerate > 0 || brake > 0) ? accelerate - brake : stick[1];
    return {stick[0], vertical};
}

bool Win32TouchInput::message(HWND window, UINT type, WPARAM key, LPARAM coordinates)
{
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
            if (key == 'E') vehiclePressed = true;
            if (!menuPointer && key == 'Q') targetLockPressed = true;
            if (!menuPointer && key == 'F') punchPressed = true;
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
        if (type == WM_KEYUP && keys[key] && !menuPointer && key == 'F') punchReleased = true;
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
        targetLockPressed = false;
        punchPressed = false;
        punchReleased = false;
        weaponReleases = 0;
        weaponKeyHeld = false;
        exitSightReleases = 0;
        exitKeyHeld = false;
        sniperKeys.clear();
        radioStep = 0;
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
            touchCancelled({}, mouseSlot);
            mouseSlot = -1;
            weaponTouch = false; // OG-497: a cancelled touch raises no Released
            sniperAttackTouch = false; // OG-504: VirtualButton's Canceled (no handler takes it)
            sniperExitTouch = false;
            recordPointer({-1, -1, false, false});
            if (type != WM_CAPTURECHANGED && GetCapture() == window)
                ReleaseCapture();
        } else if (type == WM_KILLFOCUS) {
            recordPointer({-1, -1, false, true});
        }
        return false;
    }
    if (type == WM_RBUTTONDOWN && !menuPointer && mouseSlot < 0 && isEnabled()) {
        cameraDragPosition = {GET_X_LPARAM(coordinates), GET_Y_LPARAM(coordinates)};
        cameraDragging = true;
        cameraDownMs = GetTickCount64();
        cameraTravel = {};
        rightTouchSequence = ++cameraTouchCount;
        SetCapture(window);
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
        constexpr long mouseId = 1;
        mouseSlot = getID(mouseId);
        if (mouseSlot < 0) return false;
        SetCapture(window);
        touchBegan(point, mouseSlot);
        pressed = point.x >= 0 && point.x < width && point.y >= 0 && point.y < height;
        recordPointer({point.x, point.y, true, false});
        // OG-497: a touch begun on the visible weapon button is the button's (no camera touch).
        weaponTouch = !menuPointer && insideWeaponRegion(point);
        if (weaponTouch) return true;
        // OG-504: the sniper HUD's attack / exit sight buttons take the touch begun on them.
        sniperAttackTouch = !menuPointer && insideRegion(sniperAttackRegion, point);
        sniperExitTouch = !menuPointer && !sniperAttackTouch && insideRegion(sniperExitRegion, point);
        if (sniperAttackTouch) punchPressed = true;
        if (sniperAttackTouch || sniperExitTouch) return true;
        leftTouch = {GetTickCount64(), 0, point.x, point.y, {}, ++cameraTouchCount, false};
        leftTouchFirst = leftTouchLast = point;
        leftTouchDisplacement = {};
    } else if (type == WM_LBUTTONUP) {
        touchEnded(point, mouseSlot);
        mouseSlot = -1;
        if (std::exchange(sniperAttackTouch, false)) {
            // OG-504: VirtualButton::processTouchRelease 0x32c68d: Released inside the region, else Canceled (which
            // SniperControlHandler::onEvent ignores).
            if (!menuPointer && valid && insideRegion(sniperAttackRegion, point)) punchReleased = true;
            recordPointer({point.x, point.y, false, false});
            if (GetCapture() == window) ReleaseCapture();
            return true;
        }
        if (std::exchange(sniperExitTouch, false)) {
            if (!menuPointer && valid && insideRegion(sniperExitRegion, point)) ++exitSightReleases;
            recordPointer({point.x, point.y, false, false});
            if (GetCapture() == window) ReleaseCapture();
            return true;
        }
        if (std::exchange(weaponTouch, false)) {
            // OG-497: VirtualButton::processTouchRelease 0x32c68d: Released while the touch is still in the region.
            if (!menuPointer && valid && insideWeaponRegion(point)) ++weaponReleases;
            recordPointer({point.x, point.y, false, false});
            if (GetCapture() == window) ReleaseCapture();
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
        if (GetCapture() == window) ReleaseCapture();
    } else if (mouseSlot >= 0) {
        touchMoved(point, mouseSlot);
        recordPointer({point.x, point.y, true, true});
        if (weaponTouch || sniperAttackTouch || sniperExitTouch) return true; // OG-497 / OG-504: no camera move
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
