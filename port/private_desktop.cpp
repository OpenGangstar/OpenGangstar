#include "private_desktop.h"

#include <stdexcept>

namespace {
[[noreturn]] void refused(const char* what)
{
    throw std::runtime_error(std::string("An automated run needs a desktop of its own, so that it cannot take the foreground: ") +
                             what + " failed (Windows error " + std::to_string(GetLastError()) + "). The run is not started.");
}
}

std::wstring PrivateDesktop::processName() { return privateDesktopPrefix + std::to_wstring(GetCurrentProcessId()); }

PrivateDesktop::PrivateDesktop(const std::wstring& name) : before(GetThreadDesktop(GetCurrentThreadId())), desktop(nullptr)
{
    if (!before) refused("GetThreadDesktop");
    desktop = CreateDesktopW(name.c_str(), nullptr, nullptr, 0, GENERIC_ALL, nullptr);
    if (!desktop) refused("CreateDesktopW");
    if (!SetThreadDesktop(desktop)) {
        const DWORD error = GetLastError();
        CloseDesktop(desktop);
        SetLastError(error);
        refused("SetThreadDesktop");
    }
}

PrivateDesktop::~PrivateDesktop()
{
    SetThreadDesktop(before);
    CloseDesktop(desktop); // refused while the thread is on it
}

bool onPrivateDesktop()
{
    wchar_t name[256]{};
    const std::wstring prefix = privateDesktopPrefix;
    return GetUserObjectInformationW(GetThreadDesktop(GetCurrentThreadId()), UOI_NAME, name, sizeof name - sizeof *name, nullptr) &&
           std::wstring(name).compare(0, prefix.size(), prefix) == 0;
}
