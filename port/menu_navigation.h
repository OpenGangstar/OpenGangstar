#pragma once

// OG-705: the menus by keyboard and gamepad (CONTROLS.md "The menus by keyboard and gamepad"). A Windows addition: the
// original's menus take fingers only. It has the parts of a focus, and none is used for keys: RenderFX::UpdateInput
// 0x3efced (the nearest button in a direction) has no caller, MenuFX::SetFocusDefault 0x3ef4b9 is MenuFX::SetMenu's under
// input behaviour 1 (0x3ed4ba), and the game's is 4. The focus itself, RenderFX::SetFocus 0x3ef201 and MenuManager::
// clearFocus 0x2e44ed, is what a finger gives a button. This class moves that focus over the buttons
// that a finger could press now, and a press is a finger on the focused button. So the button's animation, its sound, its
// conditions and its effect are the original's; nothing here notifies a widget or changes a menu.
//
// One body for the retail session (ApplicationPlayInput), for CityRender's Menus::CopBribe and for the main menu of both
// (startup_loop.cpp). The owner hands over the keys and puts the fingers on its touch screen.
#include "retail_menu.h"

#include <array>
#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

class RetailMenuFX;
class RetailMenuState;

class MenuKeyNavigation {
public:
    // Normalized as Win32TouchInput::normalizedGamepad: dead zones out, y up, XINPUT_GAMEPAD_* bits.
    struct Gamepad {
        float leftX = 0, leftY = 0, rightX = 0, rightY = 0, leftTrigger = 0, rightTrigger = 0;
        uint16_t buttons = 0;
    };
    struct Frame {
        double elapsedMs = 1000.0 / 30;
        bool active = true;      // a menu is what the player operates now
        bool scrollOnly = false; // a caption: its text scrolls, its button is ApplicationPlayInput's confirm press
        bool pointer = false;    // a mouse button or a real finger is down: the menu is its own again
        bool wait = false;       // the Android Back key's touch is down
    };
    struct Finger {
        enum Kind { down, move, up } kind = down;
        int32_t id = 0; // 0, or 1 for the second finger of a pinch
        int16_t x = 0, y = 0;
    };
    struct Button {
        RetailFxRef character = nullptr;
        std::string path;
        std::array<float, 4> area{}; // left, top, right, bottom on the touch screen
        int16_t x = 0, y = 0;        // a finger here reaches the button
        std::string name() const { return path.substr(path.rfind('.') + 1); }
    };

    explicit MenuKeyNavigation(RetailMenuFX& menu) : menu(menu) {}

    void key(uint32_t virtualKey, bool down); // WM_KEYDOWN (repeats included) / WM_KEYUP
    void gamepad(const Gamepad& state);
    void releaseAll();                        // the window lost the focus: nothing is held any more
    // One frame's fingers, before MenuManager::update 0x2e4e7d reads the touch screen.
    std::vector<Finger> step(const Frame& frame);

    // Back belongs to the menu on top: a question, whose answer is No, or a menu that the original's Back key does not
    // know (Menus::InGameCarRental). In every other menu Back is the Android key's touch (RetailApplicationKeys).
    bool takesBack() const;
    void back(); // at most backPatience frames from now, while this menu stays on top

    // Every button of the menu on top that a finger can press now; `scrollers` instead gives the texts and lists that a
    // finger drags (btnScroll, btnTexts).
    std::vector<Button> buttons(bool scrollers = false) const;
    // The focused button's path; empty while keys do not show one.
    const std::string& focus() const { return shown; }
    // Where the picture needs a frame around the focused button (left, top, right, bottom on the touch screen): newmenu.swf
    // has no focus_in frames for it (shop items, sliders, the close cross), or keeps its own (the button of the page that
    // is up).
    std::optional<std::array<float, 4>> frame() const { return shown.empty() || !framed ? std::nullopt : std::optional(touchArea); }
    bool fingerDown() const { return tap.has_value() || drag.has_value(); }

private:
    enum Action : size_t { up, down, left, right, accept, previousPage, nextPage, actionCount };
    struct Held {
        bool now = false;
        bool stale = false; // held since before this menu came up: it counts again after it was let go
        double ms = 0;      // how long, for the repeat of a direction
        int edges = 0;      // presses that no step has used yet
    };
    struct Tap {
        int16_t x = 0, y = 0;
        std::optional<std::array<int16_t, 2>> to; // a slider's finger moves before it lifts
        int frames = 0;
    };
    struct Drag {
        int fingers = 1;
        std::array<float, 2> at{};
        float spread = 0; // between the two fingers of a pinch
        RetailFxRef scroller = nullptr;
    };
    static constexpr int backPatience = 60;
    static constexpr double repeatDelayMs = 400, repeatMs = 130;

    static std::optional<Action> actionOf(uint32_t key);
    void press(uint32_t key, bool isDown);
    void forgetPresses();
    int take(Action action);
    bool held(uint32_t key) const { return keys.at(key); }
    std::array<float, 2> toScreen(float twipsX, float twipsY) const;
    RetailFxRef characterAt(float x, float y) const;
    bool freeAt(float x, float y, RetailFxRef scroller) const;
    int32_t activePage() const;
    const Button* current(const std::vector<Button>& all) const;
    const Button* startButton(const std::vector<Button>& all) const;
    static const Button* neighbour(const std::vector<Button>& all, const Button& from, Action direction);
    static const Button* sibling(const std::vector<Button>& all, const Button& from, Action direction);
    bool slide(const Button& slider, Action direction, std::vector<Finger>& out);
    void startTap(const Button& button, std::vector<Finger>& out);
    void show(const Button& button);
    void hide();
    bool stepTap(bool cancel, std::vector<Finger>& out);
    bool stepDrag(const Frame& frame, bool cancel, std::vector<Finger>& out);
    void liftDrag(std::vector<Finger>& out);
    std::array<float, 3> dragKeys() const; // where the view goes: right, down, closer

    RetailMenuFX& menu;
    std::array<bool, 256 + 16 + 4> keys{}; // virtual keys, gamepad buttons, the left stick's four directions
    Gamepad pad;
    std::array<Held, actionCount> actions{};
    bool visible = false;       // keys were used, and no mouse button since
    std::string wanted;         // the button the player chose; empty: the menu's first one
    std::array<float, 4> area{}; // where the focus is or was, for a button that goes away
    std::array<float, 4> touchArea{}; // the part of it that a finger reaches
    bool framed = false;
    std::string shown;
    RetailFxRef marked = nullptr; // the character RenderFX's focus was put on, to compare only
    bool replay = false;        // a press took the focus picture away
    std::optional<Tap> tap;
    std::optional<Drag> drag;
    bool dragStale = false; // dragKeys are held since before this menu, as Held::stale
    int backWaits = 0;
    const RetailMenuState* backFor = nullptr;
    const RetailMenuState* top = nullptr;
    int32_t depth = 0;
    std::map<const RetailMenuState*, std::string> chosen; // the way back out of a page
};
