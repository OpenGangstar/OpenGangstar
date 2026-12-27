#pragma once

// OG-677: the automated proof that the keyboard and a gamepad play the retail session (--session-keys-smoke-test). Keys
// are posted to the window's own message handler and pad states to Win32TouchInput; the system's input is never touched.
#include <windows.h>

#include <cstdint>
#include <functional>
#include <string>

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
// OG-705 (--menu-keys-smoke-test): reaches every button of the pause menu's pages, the shops, the repair, the bribe, the
// questions and the tutorials, first by keys and then by pad states, and leaves each menu by Back and by No. It ends with
// the quit question open and Yes in focus. `everyButton` (OPENGANGSTAR_OG705_EVERY=1) also presses every one of them.
void runSessionMenuSmoke(const SessionInputSmoke& game, bool everyButton);
// OG-724 (--focus-pause-smoke-test): what Application::Resume 0x2d4e89 leaves after a pause.
enum class AfterPause {
    pauseMenu, // it pushed GSInGameMenu: the minimap was up and the HUD not locked
    map,       // the pause menu was open: every page over its Map is gone
    same       // nothing changed
};
// Takes the focus away and gives it back (session_smokes.cpp), and throws unless the pause and the resume did what they should.
using LoseFocus = std::function<void(const std::string& state, AfterPause after)>;
// Loses the focus in every state of the running game: a cinematic, on foot, with a key held, in the opening pause menu, its
// pages and questions, the shops, the repair, the bribe, the captions, the failure screen and a car.
void runSessionPauseSmoke(const SessionInputSmoke& game, const LoseFocus& away);
// Random keys, pad states and clicks in the menus (OPENGANGSTAR_OG705_SOAK=<seed>:<frames>); the way back is by keys.
void runSessionMenuSoak(const SessionInputSmoke& game, uint32_t seed, uint32_t frames);
