// OG-749: an automated run's window on a desktop of its own (private_desktop.h). Every window of this test is on one, so
// the test itself cannot take the user's foreground.
#include "../private_desktop.h"

#include <cstdlib>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>

namespace {
void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

bool exists(const std::wstring& name)
{
    const HDESK desktop = OpenDesktopW(name.c_str(), 0, FALSE, DESKTOP_READOBJECTS);
    if (desktop) CloseDesktop(desktop);
    return desktop != nullptr;
}

// Windows takes a desktop away some time after its last handle is closed: a test beside others saw it for a moment more.
void gone(const std::wstring& name, const char* otherwise)
{
    for (int waited = 0; exists(name); ++waited) {
        require(waited < 100, otherwise);
        Sleep(20);
    }
}

bool holds(HDESK desktop, HWND window)
{
    struct Search {
        HWND window;
        bool found = false;
    } search{window};
    EnumDesktopWindows(desktop, [](HWND each, LPARAM data) -> BOOL {
        auto& search = *reinterpret_cast<Search*>(data);
        search.found |= each == search.window;
        return TRUE;
    }, reinterpret_cast<LPARAM>(&search));
    return search.found;
}

HWND openWindow(DWORD extended)
{
    const HWND window = CreateWindowExW(extended, L"STATIC", L"OG-749", WS_CAPTION | WS_SYSMENU, 0, 0, 320, 240, nullptr, nullptr,
                                        GetModuleHandleW(nullptr), nullptr);
    require(window != nullptr, "Could not create a window.");
    return window;
}

// A run that is ended in the middle: by exit code 7 of TerminateProcess, or by an access violation.
int stopped(const std::wstring& how)
{
    const PrivateDesktop desktop(PrivateDesktop::processName());
    const HWND window = openWindow(WS_EX_NOACTIVATE);
    ShowWindow(window, SW_SHOWNOACTIVATE);
    const HANDLE ready = OpenEventW(EVENT_MODIFY_STATE, FALSE, L"OG-749 ready"), go = OpenEventW(SYNCHRONIZE, FALSE, L"OG-749 go");
    if (!ready || !go || !SetEvent(ready) || WaitForSingleObject(go, 60000) != WAIT_OBJECT_0) return 1;
    if (how == L"--crash") {
        SetErrorMode(SEM_NOGPFAULTERRORBOX | SEM_FAILCRITICALERRORS);
        RaiseException(EXCEPTION_ACCESS_VIOLATION, EXCEPTION_NONCONTINUABLE, 0, nullptr);
    }
    TerminateProcess(GetCurrentProcess(), 7);
    return 1;
}

void afterStop(const wchar_t* how, DWORD code)
{
    const HANDLE ready = CreateEventW(nullptr, FALSE, FALSE, L"OG-749 ready"), go = CreateEventW(nullptr, FALSE, FALSE, L"OG-749 go");
    require(ready && go, "Could not create the events.");
    wchar_t program[1024]{};
    GetModuleFileNameW(nullptr, program, 1024);
    std::wstring command = L"\"" + std::wstring(program) + L"\" " + how;
    STARTUPINFOW start{sizeof start};
    PROCESS_INFORMATION child{};
    require(CreateProcessW(nullptr, command.data(), nullptr, nullptr, FALSE, 0, nullptr, nullptr, &start, &child),
            "Could not start the child.");
    const std::wstring name = privateDesktopPrefix + std::to_wstring(child.dwProcessId);
    const HANDLE either[] = {ready, child.hProcess};
    const bool began = WaitForMultipleObjects(2, either, FALSE, 60000) == WAIT_OBJECT_0;
    const bool there = began && exists(name);
    SetEvent(go);
    const bool ended = WaitForSingleObject(child.hProcess, 60000) == WAIT_OBJECT_0;
    DWORD result = 0;
    GetExitCodeProcess(child.hProcess, &result);
    for (const HANDLE handle : {child.hProcess, child.hThread, ready, go}) CloseHandle(handle);
    require(began && there, "The child has no desktop of its own.");
    require(ended && result == code, "The child ended with " + std::to_string(result) + ".");
    gone(name, "The desktop outlived its process.");
}
}

int wmain(int argc, wchar_t** argv)
try {
    if (argc == 2) return stopped(argv[1]);
    const HDESK before = GetThreadDesktop(GetCurrentThreadId());
    const auto name = PrivateDesktop::processName();
    require(!onPrivateDesktop(), "The test starts on a private desktop.");

    std::string refusal;
    try {
        const PrivateDesktop impossible(L"OpenGangstar\\no name");
    } catch (const std::runtime_error& error) {
        refusal = error.what();
    }
    require(refusal.find("CreateDesktopW failed (Windows error ") != std::string::npos, "A refused desktop: \"" + refusal + "\".");
    require(GetThreadDesktop(GetCurrentThreadId()) == before, "A refused desktop moved the thread.");

    {
        std::optional<PrivateDesktop> desktop(std::in_place, name);
        require(onPrivateDesktop() && exists(name), "The thread is not on its desktop."); // before any window
        const HWND window = openWindow(WS_EX_NOACTIVATE), active = openWindow(0);
        for (const HWND each : {window, active}) {
            for (const int show : {SW_SHOWNOACTIVATE, SW_SHOWMINNOACTIVE, SW_SHOWNOACTIVATE, SW_MINIMIZE, SW_RESTORE, SW_SHOW}) {
                ShowWindow(each, show);
                require(GetForegroundWindow() != each, "A window of the private desktop has the foreground.");
            }
            SetForegroundWindow(each);
            require(GetForegroundWindow() != each, "SetForegroundWindow gave the private desktop the foreground.");
            require(IsWindowVisible(each) && !IsIconic(each), "The window is not shown.");
            require(holds(GetThreadDesktop(GetCurrentThreadId()), each) && !holds(before, each),
                    "The window is among the user's.");
        }
        DestroyWindow(window);
        DestroyWindow(active);
    }
    require(GetThreadDesktop(GetCurrentThreadId()) == before && !onPrivateDesktop(), "The thread did not come back.");
    gone(name, "The desktop outlived its owner.");

    afterStop(L"--kill", 7);
    afterStop(L"--crash", EXCEPTION_ACCESS_VIOLATION);
    std::cout << "private_desktop: passed\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << "private_desktop: " << error.what() << '\n';
    return 1;
}
