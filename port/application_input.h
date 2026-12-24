#pragma once

// OG-677: the retail session's gameplay input. Win32TouchInput collects the window's keys and the gamepad, one
// RetailControlInput turns them into the original's events and fingers (CONTROLS.md), and this file joins them to the
// running world: which controls are on the screen, whether the game takes input, and CameraManager's touches.
#include "retail_controls.h"

#include <array>
#include <cstdint>
#include <functional>
#include <optional>
#include <utility>
#include <vector>

class MenuRuntime;
class RetailWorldSession;
class StateMachine;
class Win32TouchInput;
struct PlayKeyEvent;

// OG-705: one frame of MenuRuntime::keys over a menu of the game: a button's finger goes to the touch screen before
// MenuManager::update reads it. Both city modes; true when a finger came down.
bool stepMenuKeys(MenuRuntime& menu, Win32TouchInput& touch, double elapsedMs, bool active, bool scrollOnly = false);
// The keys and the gamepad for it, as the window has them.
void feedMenuKeys(MenuRuntime& menu, const Win32TouchInput& touch, const std::vector<PlayKeyEvent>& keys);

class ApplicationPlayInput {
public:
    struct Owners {
        RetailWorldSession& session;
        Win32TouchInput& touch;
        RetailHud& hud;
        RetailCameraManager& camera;
        MenuRuntime& menu;
        StateMachine& states;
        std::function<std::array<int32_t, 2>()> screen; // Application::GetScreenDimensions 0x2d483c
    };
    // Takes the window's keys, and stores CameraManager's receiver in CHudManager +0xcc, as CameraManager::CameraManager
    // 0x332512 does. The destructor undoes both.
    explicit ApplicationPlayInput(const Owners& owners);
    ~ApplicationPlayInput();
    ApplicationPlayInput(const ApplicationPlayInput&) = delete;
    ApplicationPlayInput& operator=(const ApplicationPlayInput&) = delete;

    // Before CHudManager::update 0x324399: this frame's keys, gamepad and mouse go to the touch screen and the
    // EventManager, whose receivers read them in the same frame.
    void beforeHud(double elapsedMs);
    // After it: the action of CameraManager::processTouchRelease 0x333095, if the routing ended a camera touch.
    void afterHud();
    // Esc / gamepad B belongs to a button on the screen (a cinematic's skip button, a sight's exit button), so it is not
    // the Android Back key (RetailApplicationKeys) this time.
    bool takesBack() const;
    // A caption is being closed: a confirm press is on its way to the caption's button, or a finger is on that button. The
    // Android keys wait for its end: GSInGameMenu opened over the caption would leave by itself as soon as the caption is
    // gone, with its Map page still active (CONTROLS.md "The pause over a caption").
    bool closesCaption() const;

private:
    bool keyTouch = false; // Win32TouchInput::keyTouchDown in the last frame
    void menuKeys(double elapsedMs);
    RetailControlInput::Frame frame(double elapsedMs) const;
    bool gameplayOnTop() const;
    bool takesInput() const;
    std::optional<std::array<int16_t, 2>> confirmPoint() const;
    RetailCameraObject tappedTarget(const RetailCameraTouchPoint& point); // CameraManager::tappedTarget 0x332f95
    void tap(const RetailCameraTouchPoint& point);
    void doubleTap();

    Owners o;
    RetailControlInput input;
    RetailControlCameraReceiver cameraReceiver;
};
