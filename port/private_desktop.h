#pragma once

// OG-749: an automated run's window lives on a Windows desktop of the run's own, which is never the one that the user
// sees. No call on it, by the game, Windows or a driver, can take the foreground, the keyboard or the mouse from the
// user's windows: a window that is only opened without activation can still get them, as after a minimise and a restore.
#include <windows.h>

#include <string>

class PrivateDesktop {
public:
    // Moves the calling thread to a new desktop. The thread must have no window yet. Throws std::runtime_error when Windows
    // refuses: the run must then end instead of opening its window among the user's.
    explicit PrivateDesktop(const std::wstring& name);
    // Moves the thread back and closes the desktop. When a hidden window of Windows' own still holds the thread there, the
    // end of the process frees it, as it does after a crash.
    ~PrivateDesktop();
    PrivateDesktop(const PrivateDesktop&) = delete;
    PrivateDesktop& operator=(const PrivateDesktop&) = delete;

    static std::wstring processName(); // the name for this process: the prefix below and the process identifier

private:
    HDESK before, desktop;
};

constexpr wchar_t privateDesktopPrefix[] = L"OpenGangstar-";

// main.cpp opens an automated run's window with WS_EX_NOACTIVATE. Such a run has no picture that anybody sees, so it plays
// no sound either (startup_loop.cpp).
inline bool automatedWindow(HWND window) { return (GetWindowLongPtrW(window, GWL_EXSTYLE) & WS_EX_NOACTIVATE) != 0; }

// The calling thread is on a desktop that PrivateDesktop made, in this process or in the one that started it.
bool onPrivateDesktop();
