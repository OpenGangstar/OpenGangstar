#include "window_pause.h"

#include <wtsapi32.h>

#include <exception>
#include <iostream>
#include <utility>

void WindowPause::listen(bool value)
{
    on = value;
    if (on) return;
    lost = false;
    held = 0;
}

void WindowPause::message(UINT type, WPARAM parameter)
{
    if (!on) return;
    const unsigned before = held;
    const auto set = [&](Reason reason, bool holds) { held = holds ? held | reason : held & ~unsigned(reason); };
    switch (type) {
    case WM_ACTIVATE:
        set(inactive, LOWORD(parameter) == WA_INACTIVE);
        break;
    case WM_SIZE: // SIZE_MAXSHOW and SIZE_MAXHIDE are about another window
        if (parameter == SIZE_MINIMIZED) set(minimised, true);
        else if (parameter == SIZE_RESTORED || parameter == SIZE_MAXIMIZED) set(minimised, false);
        break;
    case WM_WTSSESSION_CHANGE:
        if (parameter == WTS_SESSION_LOCK) set(locked, true);
        else if (parameter == WTS_SESSION_UNLOCK) set(locked, false);
        break;
    case WM_POWERBROADCAST:
        if (parameter == PBT_APMSUSPEND) set(suspended, true);
        else if (parameter == PBT_APMRESUMEAUTOMATIC || parameter == PBT_APMRESUMESUSPEND) set(suspended, false);
        break;
    case WM_ENDSESSION: // FALSE: another program kept the session
        if (parameter && sessionEnd) {
            try {
                std::exchange(sessionEnd, nullptr)();
            } catch (const std::exception& error) { // no exception may leave a window procedure
                std::cerr << "The game could not be closed in order at the end of the Windows session: " << error.what() << '\n';
            }
        }
        break;
    default:
        break;
    }
    if (!before && held) lost = true;
}

bool WindowPause::takePause()
{
    if (!std::exchange(lost, false) || stopped) return false;
    stopped = true;
    return true;
}

WindowPauseNotices::WindowPauseNotices(HWND window) : window(window)
{
    session = WTSRegisterSessionNotification(window, NOTIFY_FOR_THIS_SESSION) != 0;
    if (!session)
        std::cerr << "The game will not pause when Windows is locked (error " << GetLastError() << ").\n";
    power = RegisterSuspendResumeNotification(window, DEVICE_NOTIFY_WINDOW_HANDLE);
    if (!power)
        std::cerr << "The game may not pause when the computer goes to sleep (error " << GetLastError() << ").\n";
}

WindowPauseNotices::~WindowPauseNotices()
{
    if (power) UnregisterSuspendResumeNotification(power);
    if (session) WTSUnRegisterSessionNotification(window);
}
