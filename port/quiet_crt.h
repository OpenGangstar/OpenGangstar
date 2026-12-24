#pragma once

// OG-684: a failed assertion, abort() or heap check of the C runtime writes to stderr and ends the process with exit
// code 3. By default the Debug runtime opens a message box for each, which stops an automated run until someone clicks.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <crtdbg.h>
#include <cstdio>
#include <cstdlib>
#include <initializer_list>

// The game's error log takes a Debug runtime report here before the process ends (error_report.cpp).
inline void (*quietCrtReport)(const char* text) noexcept = nullptr;

#ifdef _DEBUG
inline int __cdecl quietCrtHook(int type, char* message, int*)
{
    if (type == _CRT_WARN) return 0;
    // The runtime itself would go on after a report that no message box shows.
    std::fputs(message, stderr);
    std::fflush(stderr);
    if (quietCrtReport) quietCrtReport(message);
    std::abort();
}
#endif

inline void quietCrt() noexcept
{
    _set_error_mode(_OUT_TO_STDERR); // assert()
    _set_abort_behavior(0, _WRITE_ABORT_MSG | _CALL_REPORTFAULT);
#ifdef _DEBUG
    for (const int type : {_CRT_ASSERT, _CRT_ERROR}) {
        _CrtSetReportMode(type, _CRTDBG_MODE_FILE | _CRTDBG_MODE_DEBUG);
        _CrtSetReportFile(type, _CRTDBG_FILE_STDERR);
    }
    _CrtSetReportHook2(_CRT_RPTHOOK_INSTALL, quietCrtHook);
#endif
}

// Windows' own boxes: a crash, a missing DLL of a library loaded later, an empty drive.
inline void quietWindowsErrors() noexcept
{
    SetErrorMode(GetErrorMode() | SEM_FAILCRITICALERRORS | SEM_NOGPFAULTERRORBOX | SEM_NOOPENFILEERRORBOX);
}
