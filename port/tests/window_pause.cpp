// OG-724: which window messages pause and resume the application (window_pause.h).
#include "../window_pause.h"

#include <iostream>
#include <stdexcept>
#include <string>

namespace {
int checks = 0;
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
    ++checks;
}

struct Pair {
    const char* name;
    UINT type;
    WPARAM lose, back;
    unsigned reason;
};
const Pair pairs[] = {
    {"activation", WM_ACTIVATE, WA_INACTIVE, WA_ACTIVE, WindowPause::inactive},
    {"activation by a click", WM_ACTIVATE, MAKEWPARAM(WA_INACTIVE, 1), WA_CLICKACTIVE, WindowPause::inactive},
    {"minimised", WM_SIZE, SIZE_MINIMIZED, SIZE_RESTORED, WindowPause::minimised},
    {"minimised, then maximised", WM_SIZE, SIZE_MINIMIZED, SIZE_MAXIMIZED, WindowPause::minimised},
    {"session lock", WM_WTSSESSION_CHANGE, WTS_SESSION_LOCK, WTS_SESSION_UNLOCK, WindowPause::locked},
    {"sleep", WM_POWERBROADCAST, PBT_APMSUSPEND, PBT_APMRESUMEAUTOMATIC, WindowPause::suspended},
    {"sleep, woken by the user", WM_POWERBROADCAST, PBT_APMSUSPEND, PBT_APMRESUMESUSPEND, WindowPause::suspended},
};

void eachReason()
{
    for (const auto& pair : pairs) {
        const std::string name = pair.name;
        WindowPause pause;
        pause.message(pair.type, pair.lose);
        require(!pause.reasons() && !pause.takePause() && !pause.paused(), name + ": a deaf window paused.");
        pause.listen(true);
        require(!pause.takePause() && !pause.paused(), name + ": paused at the start.");
        pause.message(pair.type, pair.lose);
        require(pause.reasons() == pair.reason && !pause.paused(), name + ": the reason is not held.");
        require(pause.takePause() && pause.paused() && !pause.wantsResume(), name + ": no pause.");
        pause.message(pair.type, pair.lose);
        require(!pause.takePause() && pause.paused(), name + ": paused twice.");
        pause.message(pair.type, pair.back);
        require(!pause.reasons() && pause.paused() && pause.wantsResume(), name + ": no resume.");
        pause.resumed();
        require(!pause.paused() && !pause.wantsResume() && !pause.takePause(), name + ": still paused after the resume.");
        // Lost and back before the frame loop looked: one pause and one resume.
        pause.message(pair.type, pair.lose);
        pause.message(pair.type, pair.back);
        require(pause.takePause() && pause.wantsResume(), name + ": a short loss is no pause.");
        pause.resumed();
        require(!pause.takePause(), name + ": a short loss paused twice.");
    }
}

void together()
{
    // Every pair of reasons, ending in both orders.
    for (const auto& first : pairs)
        for (const auto& second : pairs) {
            if (first.reason == second.reason) continue;
            for (const bool firstEnds : {true, false}) {
                WindowPause pause;
                pause.listen(true);
                pause.message(first.type, first.lose);
                require(pause.takePause(), "no pause");
                pause.message(second.type, second.lose);
                require(!pause.takePause(), "The second reason paused again.");
                const auto& early = firstEnds ? first : second;
                const auto& late = firstEnds ? second : first;
                pause.message(early.type, early.back);
                require(pause.paused() && !pause.wantsResume(), "Resumed while a reason holds.");
                pause.message(late.type, late.back);
                require(pause.wantsResume(), "No resume after the last reason.");
            }
        }
    // Lost again before the resume could run (the display device is not back yet): still the one pause.
    WindowPause pause;
    pause.listen(true);
    pause.message(WM_ACTIVATE, WA_INACTIVE);
    require(pause.takePause(), "no pause");
    pause.message(WM_ACTIVATE, WA_ACTIVE);
    pause.message(WM_ACTIVATE, WA_INACTIVE);
    require(!pause.takePause() && pause.paused() && !pause.wantsResume(), "A second loss before the resume.");
    pause.message(WM_ACTIVATE, WA_ACTIVE);
    require(pause.wantsResume() && !pause.takePause(), "No resume after the second loss.");
}

void others()
{
    WindowPause pause;
    pause.listen(true);
    // Moving, sizing and covering the window, its focus alone, and what the same messages say about something else.
    const std::pair<UINT, WPARAM> messages[] = {
        {WM_ENTERSIZEMOVE, 0}, {WM_MOVING, 0}, {WM_EXITSIZEMOVE, 0}, {WM_SIZE, SIZE_RESTORED}, {WM_SIZE, SIZE_MAXIMIZED},
        {WM_SIZE, SIZE_MAXSHOW}, {WM_SIZE, SIZE_MAXHIDE}, {WM_KILLFOCUS, 0}, {WM_ACTIVATEAPP, FALSE}, {WM_CANCELMODE, 0},
        {WM_ACTIVATE, WA_ACTIVE}, {WM_WTSSESSION_CHANGE, WTS_CONSOLE_DISCONNECT}, {WM_WTSSESSION_CHANGE, WTS_SESSION_UNLOCK},
        {WM_POWERBROADCAST, PBT_APMPOWERSTATUSCHANGE}, {WM_POWERBROADCAST, PBT_APMRESUMEAUTOMATIC}, {WM_ENTERMENULOOP, 0}};
    for (const auto& [type, parameter] : messages) {
        pause.message(type, parameter);
        require(!pause.reasons() && !pause.takePause(), "Message " + std::to_string(type) + " paused the application.");
    }
    // A minimised window stays so through the size messages about other windows.
    pause.message(WM_SIZE, SIZE_MINIMIZED);
    pause.message(WM_SIZE, SIZE_MAXHIDE);
    require(pause.reasons() == WindowPause::minimised, "SIZE_MAXHIDE restored the window.");
    pause.listen(false);
    require(!pause.reasons() && !pause.takePause(), "A window that listens no more keeps its reasons.");
}
}

namespace {
// OG-750: the end of the Windows session.
void sessionEnd()
{
    int calls = 0;
    const auto count = [&] { ++calls; };
    WindowPause pause;
    pause.onSessionEnd(count);
    pause.message(WM_ENDSESSION, TRUE);
    require(calls == 0, "A window that does not listen saved at the end of the session.");
    pause.listen(true);
    pause.message(WM_QUERYENDSESSION, 0);
    pause.message(WM_ENDSESSION, FALSE);
    require(calls == 0, "Windows' question, or a session that goes on, saved the game.");
    pause.message(WM_ENDSESSION, TRUE);
    require(calls == 1, "The end of the session did not save the game in the message.");
    pause.message(WM_ENDSESSION, TRUE);
    require(calls == 1, "The end of the session saved twice.");
    require(!pause.reasons() && !pause.takePause(), "The end of the session is a reason to pause.");
    pause.onSessionEnd(count);
    pause.onSessionEnd(nullptr);
    pause.message(WM_ENDSESSION, TRUE);
    require(calls == 1, "A forgotten call ran.");
    pause.onSessionEnd([] { throw std::runtime_error("the test's own error"); });
    pause.message(WM_ENDSESSION, TRUE); // reported, and not thrown through Windows
    // The paused game: the call comes all the same.
    pause.message(WM_ACTIVATE, WA_INACTIVE);
    require(pause.takePause(), "no pause");
    pause.onSessionEnd(count);
    pause.message(WM_ENDSESSION, TRUE);
    require(calls == 2, "The end of the session did not reach a paused game.");
}
}

int main()
try {
    eachReason();
    together();
    others();
    sessionEnd();
    std::cout << "window_pause: " << checks << " checks passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "window_pause: " << error.what() << '\n';
    return 1;
}
