#pragma once

// OG-677: the automated proof that the keyboard and a gamepad play the retail session (--session-keys-smoke-test). Keys
// are posted to the window's own message handler and pad states to Win32TouchInput; the system's input is never touched.
#include <windows.h>

#include <cstdint>
#include <functional>

class MenuRuntime;
class RetailAudio;
class RetailCameraManager;
class RetailWorldSession;
class RetailHud;
class StateMachine;
class Win32TouchInput;

struct SessionInputSmoke {
    RetailWorldSession& session;
    Win32TouchInput& touch;
    HWND window;
    RetailHud& hud;
    MenuRuntime& menu;
    RetailAudio& sound;
    StateMachine& states;
    const RetailCameraManager& camera;
    std::function<void()> step; // one Application::Update of 33 ms
};

// Plays the walkthrough by keys, then by pad states: skip and confirm through script 17's opening, walk, turn the
// camera, let go,
// lock, fight, shoot, change the weapon, aim with a sight, pause, enter a car, drive, brake, steer, the radio, leave.
// Throws at the first step that has no effect.
void runSessionInputSmoke(const SessionInputSmoke& game);
// `frames` frames of random keys and pad states (OPENGANGSTAR_OG677_SOAK=<seed>:<frames>); an exception ends the run.
void runSessionInputSoak(const SessionInputSmoke& game, uint32_t seed, uint32_t frames);
