#pragma once

// OG-724: which Win32 messages pause and resume the application (STATE_MACHINE.md "Pause and resume"). The original's
// activity is paused when its window loses the focus or is hidden (GameGLSurfaceView.onWindowFocusChanged(false),
// Gangstar.onPause) and resumed when it has it again. Here:
//   inactive   WM_ACTIVATE       another window became the active one (Alt+Tab, a click beside the game)
//   minimised  WM_SIZE           SIZE_MINIMIZED until SIZE_RESTORED or SIZE_MAXIMIZED
//   locked     WM_WTSSESSION_CHANGE  the Windows session is locked
//   suspended  WM_POWERBROADCAST the computer goes to sleep
// The application stands still while any of them holds. This class only keeps the state: the frame loop asks it once a
// frame, outside every message handler.
#include <windows.h>

#include <functional>
#include <utility>

class WindowPause {
public:
    enum Reason : unsigned { inactive = 1, minimised = 2, locked = 4, suspended = 8 };

    // Off (the start value) the messages mean nothing. Automated runs stay off: their windows never have the focus.
    void listen(bool on);
    bool listening() const { return on; }
    void message(UINT type, WPARAM parameter);
    unsigned reasons() const { return held; }

    // True once when a reason came up and the application is not paused yet, also when the reason is already gone again:
    // the original gets its onPause and onResume however short the loss was.
    bool takePause();
    bool paused() const { return stopped; }
    // The application is paused and nothing holds it any more.
    bool wantsResume() const { return stopped && !held; }
    void resumed() { stopped = false; }

    // OG-750: Windows ends the session (WM_ENDSESSION TRUE) and may end the process as soon as the message is answered, so
    // `call` saves the game inside the handler, once. It runs between two frames, or in a frame that waits for the
    // display device: never inside an update. An exception of it is reported on stderr.
    void onSessionEnd(std::function<void()> call) { sessionEnd = std::move(call); }

private:
    bool on = false;
    bool lost = false;    // a reason came up since the last takePause
    bool stopped = false; // between takePause's true and resumed()
    unsigned held = 0;
    std::function<void()> sessionEnd;
};

// Asks Windows for the messages that a window does not get by itself: the session lock, and the sleep of a computer with
// Modern Standby. What Windows refuses is reported on stderr and the game goes on without it.
class WindowPauseNotices {
public:
    explicit WindowPauseNotices(HWND window);
    ~WindowPauseNotices();
    WindowPauseNotices(const WindowPauseNotices&) = delete;
    WindowPauseNotices& operator=(const WindowPauseNotices&) = delete;

private:
    HWND window;
    bool session = false;
    HPOWERNOTIFY power = nullptr;
};
