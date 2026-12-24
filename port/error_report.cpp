#include "error_report.h"

#include "quiet_crt.h"
#include "retail_game_object_list.h"

#include <atomic>
#include <csignal>
#include <cstdio>
#include <cwchar>
#include <exception>
#include <iterator>
#include <string>
#include <system_error>

namespace {
// Fixed buffers and plain Win32 calls: the crash filter writes its line through the same code, when the heap may be
// broken and any lock may be held.
constexpr size_t pathLimit = 1024, reasonLimit = 4096;
wchar_t logPath[pathLimit], logOldPath[pathLimit], logDirectory[pathLimit], logParent[pathLimit];
ErrorDialog showDialog = nullptr;
std::atomic<bool> recorded{false};
LPTOP_LEVEL_EXCEPTION_FILTER previousFilter = nullptr;

size_t appendText(char* line, size_t at, size_t limit, const char* text) noexcept
{
    for (; *text && at < limit; ++text) line[at++] = *text;
    return at;
}

size_t appendNumber(char* line, size_t at, size_t limit, unsigned long long value, unsigned base, int digits) noexcept
{
    char text[24];
    int count = 0;
    do text[count++] = "0123456789ABCDEF"[value % base];
    while ((value /= base) != 0 || count < digits);
    while (count > 0 && at < limit) line[at++] = text[--count];
    return at;
}

// Appends "<local time> <reason>" as one line of UTF-8.
bool writeLog(const char* reason) noexcept
{
    if (!logPath[0]) return false;
    CreateDirectoryW(logParent, nullptr); // both exist, or the game had not made its save directory yet
    CreateDirectoryW(logDirectory, nullptr);
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (GetFileAttributesExW(logPath, GetFileExInfoStandard, &data) &&
        (static_cast<long long>(data.nFileSizeHigh) << 32 | data.nFileSizeLow) >= errorLogLimit)
        MoveFileExW(logPath, logOldPath, MOVEFILE_REPLACE_EXISTING);
    const HANDLE file = CreateFileW(logPath, FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
                                    FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file == INVALID_HANDLE_VALUE) return false;
    char line[reasonLimit + 64];
    SYSTEMTIME now;
    GetLocalTime(&now);
    size_t at = 0;
    const auto number = [&](unsigned value, int digits, const char* after) {
        at = appendNumber(line, at, sizeof line, value, 10, digits);
        at = appendText(line, at, sizeof line, after);
    };
    number(now.wYear, 4, "-");
    number(now.wMonth, 2, "-");
    number(now.wDay, 2, " ");
    number(now.wHour, 2, ":");
    number(now.wMinute, 2, ":");
    number(now.wSecond, 2, " ");
    const size_t start = at;
    at = appendText(line, at, sizeof line - 2, reason);
    while (at > start && (line[at - 1] == '\n' || line[at - 1] == '\r')) --at;
    for (size_t i = start; i < at; ++i)
        if (line[i] == '\n' || line[i] == '\r') line[i] = ' ';
    line[at++] = '\r';
    line[at++] = '\n';
    DWORD written = 0;
    const bool done = WriteFile(file, line, static_cast<DWORD>(at), &written, nullptr) && written == at;
    CloseHandle(file);
    return done;
}

// what() is UTF-8 from the game's own code and the system code page from Windows' messages.
void widen(const char* text, wchar_t* wide, int limit) noexcept
{
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, text, -1, wide, limit) > 0) return;
    if (MultiByteToWideChar(CP_ACP, 0, text, -1, wide, limit) > 0) return;
    wide[limit - 1] = L'\0'; // longer than the buffer: its start is there
}

LONG WINAPI crashed(EXCEPTION_POINTERS* info) noexcept
{
    const auto& record = *info->ExceptionRecord;
    // A C++ exception that nothing caught: the runtime's own filter calls std::terminate, which reports it.
    if (record.ExceptionCode != 0xe06d7363u && !recorded.exchange(true)) {
        char line[256];
        constexpr size_t limit = sizeof line - 3;
        size_t at = appendText(line, 0, limit, "Crash: exception 0x");
        at = appendNumber(line, at, limit, record.ExceptionCode, 16, 8);
        at = appendText(line, at, limit, " at ");
        // The module's start by VirtualQuery: GetModuleHandleEx would wait for the loader lock.
        MEMORY_BASIC_INFORMATION memory{};
        const auto address = reinterpret_cast<ULONG_PTR>(record.ExceptionAddress);
        const auto program = reinterpret_cast<ULONG_PTR>(GetModuleHandleW(nullptr));
        VirtualQuery(record.ExceptionAddress, &memory, sizeof memory);
        const auto base = reinterpret_cast<ULONG_PTR>(memory.AllocationBase);
        at = appendText(line, at, limit, base == program ? "the program + 0x" : base ? "another module + 0x" : "0x");
        at = appendNumber(line, at, limit, address - base, 16, 1);
        if (record.ExceptionCode == EXCEPTION_ACCESS_VIOLATION && record.NumberParameters >= 2) {
            const auto kind = record.ExceptionInformation[0];
            at = appendText(line, at, limit, kind == 0 ? ", reading 0x" : kind == 1 ? ", writing 0x" : ", executing 0x");
            at = appendNumber(line, at, limit, record.ExceptionInformation[1], 16, 1);
        }
        line[at] = '\0';
        writeLog(line);
        line[at++] = '\r';
        line[at++] = '\n';
        DWORD written = 0;
        const HANDLE stream = GetStdHandle(STD_ERROR_HANDLE);
        if (stream && stream != INVALID_HANDLE_VALUE) WriteFile(stream, line, static_cast<DWORD>(at), &written, nullptr);
        // No dialog: the process is not in a state to run a message loop.
    }
    return previousFilter ? previousFilter(info) : EXCEPTION_CONTINUE_SEARCH;
}

[[noreturn]] void terminated()
{
    try {
        if (const auto error = std::current_exception()) std::rethrow_exception(error);
        reportFatalError("The game stopped: std::terminate without an exception.");
    } catch (const std::exception& error) {
        reportFatalError(error.what());
    } catch (...) {
        reportFatalError("The game stopped: an exception without a message.");
    }
    std::abort();
}

void aborted(int)
{
    recordFatalError("The game stopped: abort() without a reason.");
}

void teardownFailed(const char* where, const char* what) noexcept
{
    char reason[reasonLimit];
    std::snprintf(reason, sizeof reason, "Teardown failure in %s: %s", where, what);
    recordFatalError(reason);
}

bool isOption(const wchar_t* argument) { return argument[0] == L'-'; }

bool inside(const std::filesystem::path& path, const std::filesystem::path& directory)
{
    const auto relative = std::filesystem::weakly_canonical(path).lexically_relative(std::filesystem::weakly_canonical(directory));
    return !relative.empty() && *relative.begin() != "..";
}
} // namespace

ErrorReportPlan planErrorReport(int argc, const wchar_t* const* argv, const std::filesystem::path& defaultSaves,
                                const wchar_t* setting, bool automated, bool redirected)
{
    bool smokeTest = false, texture = false, asked = false, options = false;
    std::filesystem::path saves;
    for (int i = 1; i < argc; ++i) {
        const std::wstring argument = argv[i];
        options |= isOption(argv[i]);
        smokeTest |= isOption(argv[i]) && argument.find(L"-smoke-test") != std::wstring::npos;
        texture |= argument == L"--texture";
        asked |= argument == L"--error-dialog";
        if (argument == L"--save-dir" && i + 1 < argc) saves = argv[++i];
    }
    ErrorReportPlan plan;
    if (saves.empty() && !smokeTest && !texture) saves = defaultSaves;
    std::error_code error;
    if (!saves.empty()) saves = std::filesystem::absolute(saves, error).lexically_normal();
    try {
        if (!error && !saves.empty() && !(argc > 1 && !isOption(argv[1]) && inside(saves, argv[1]))) plan.log = saves / errorLogName;
    } catch (const std::filesystem::filesystem_error&) {
        plan.log.clear(); // a path that Windows cannot read is no place for a log; the game reports the path itself
    }
    const bool off = automated || smokeTest || (setting && std::wcscmp(setting, L"0") == 0);
    if (!off && (asked || (!options && argc <= 2 && !redirected)))
        plan.dialog = setting && std::wcscmp(setting, L"print") == 0 ? ErrorReportPlan::print : ErrorReportPlan::box;
    return plan;
}

bool outputRedirected() noexcept
{
    for (const DWORD handle : {STD_OUTPUT_HANDLE, STD_ERROR_HANDLE}) {
        const HANDLE stream = GetStdHandle(handle);
        DWORD mode = 0;
        if (stream && stream != INVALID_HANDLE_VALUE && !GetConsoleMode(stream, &mode)) return true;
    }
    return false;
}

void errorDialogBox(const wchar_t* text) noexcept
{
    MessageBoxW(nullptr, text, L"OpenGangstar", MB_OK | MB_ICONERROR | MB_SETFOREGROUND);
}

void errorDialogPrint(const wchar_t* text) noexcept
{
    std::fprintf(stderr, "Error dialog: %ls\n", text);
    std::fflush(stderr);
}

void startErrorReport(const std::filesystem::path& log, ErrorDialog dialog) noexcept
{
    logPath[0] = L'\0';
    const auto copy = [](wchar_t* to, const std::wstring& from) { wmemcpy(to, from.c_str(), from.size() + 1); };
    if (!log.empty() && log.native().size() + 8 < pathLimit) {
        copy(logOldPath, (log.parent_path() / errorLogOldName).native());
        copy(logDirectory, log.parent_path().native());
        copy(logParent, log.parent_path().parent_path().native());
        copy(logPath, log.native());
    }
    showDialog = dialog;
    recorded = false;
    quietCrtReport = recordFatalError;
    quietCrt();
    if (dialog != errorDialogBox) quietWindowsErrors();
    retailTeardownReport = teardownFailed;
    std::set_terminate(terminated);
    std::signal(SIGABRT, aborted);
    if (const auto previous = SetUnhandledExceptionFilter(crashed); previous != crashed) previousFilter = previous;
    ULONG reserve = 32 * 1024; // for the filter after a stack overflow
    SetThreadStackGuarantee(&reserve);
}

void reportFatalError(const char* reason) noexcept
{
    std::fprintf(stderr, "%s\n", reason);
    std::fflush(stderr);
    recordFatalError(reason);
}

void recordFatalError(const char* reason) noexcept
{
    if (recorded.exchange(true)) return;
    static wchar_t wide[reasonLimit], text[reasonLimit + pathLimit + 128];
    static char utf8[reasonLimit * 3];
    widen(reason, wide, static_cast<int>(reasonLimit));
    if (WideCharToMultiByte(CP_UTF8, 0, wide, -1, utf8, sizeof utf8, nullptr, nullptr) <= 0) utf8[0] = '\0';
    const bool logged = writeLog(utf8);
    if (!showDialog) return;
    _snwprintf_s(text, std::size(text), _TRUNCATE, L"OpenGangstar stopped because of an error.\n\n%ls%ls%ls", wide,
                 logged ? L"\n\nThe message is also in this file:\n" : L"", logged ? logPath : L"");
    showDialog(text);
}

bool emptyButForErrorLog(const std::filesystem::path& directory)
{
    for (const auto& entry : std::filesystem::directory_iterator(directory))
        if (entry.path().filename() != errorLogName && entry.path().filename() != errorLogOldName) return false;
    return true;
}
