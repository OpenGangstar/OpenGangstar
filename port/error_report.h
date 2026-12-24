#pragma once

// OG-684: why the game ended. A fatal error goes to stderr, to a log file beside the save data, and, for a player, into a
// dialog (README.md "When the game stops with an error").
#include <filesystem>

struct ErrorReportPlan {
    enum Dialog { none, box, print };
    std::filesystem::path log; // empty: no log file
    Dialog dialog = none;
};

constexpr wchar_t errorLogName[] = L"OpenGangstar-errors.log";
constexpr wchar_t errorLogOldName[] = L"OpenGangstar-errors.old.log"; // the log before it reached errorLogLimit
constexpr long long errorLogLimit = 64 * 1024;

// The command line alone decides, before it is parsed, so that a wrong option is reported too.
//  * The log lies in --save-dir, else in the default save directory where the game would use that one: not for a smoke
//    test and not for --texture. A save directory inside the game data gets none.
//  * The dialog is for a player: --error-dialog, or a command line without any option (a double click, or the game data
//    folder dropped on the program) whose output is not `redirected`: a script or the Launcher that takes the output has
//    the reason from stderr. Never with a smoke test option, and never when `automated` (the environment asks for a
//    background window) or `setting` (OPENGANGSTAR_ERROR_DIALOG) is "0". With "print" its text goes to stderr instead,
//    for tests.
ErrorReportPlan planErrorReport(int argc, const wchar_t* const* argv, const std::filesystem::path& defaultSaves,
                                const wchar_t* setting, bool automated, bool redirected);

// Standard output or standard error goes to a file, a pipe or NUL instead of a console.
bool outputRedirected() noexcept;

// Shows the text to the player and returns when it was read. One hook, so that no test needs to open a window.
using ErrorDialog = void (*)(const wchar_t* text) noexcept;
void errorDialogBox(const wchar_t* text) noexcept;   // MessageBoxW
void errorDialogPrint(const wchar_t* text) noexcept; // stderr

// From here on abort(), std::terminate, retailTeardownAbort and a crash leave their reason too.
void startErrorReport(const std::filesystem::path& log, ErrorDialog dialog) noexcept;

// The reason to stderr, the log and the dialog. Only the first reason of a process is logged and shown.
void reportFatalError(const char* reason) noexcept;
// The same without stderr, for a caller that has written it there.
void recordFatalError(const char* reason) noexcept;

// True when the directory holds nothing, or nothing but the error log of an earlier start.
bool emptyButForErrorLog(const std::filesystem::path& directory);
