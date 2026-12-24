// OG-684: the error log, who gets a dialog, and that no failure of a test program opens a window. No dialog is opened
// here: the hook is a recorder or errorDialogPrint, and a child process checks its own settings before it fails.
#include "../error_report.h"
#include "../quiet_crt.h"
#include "../retail_game_object_list.h"

#include <cassert>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <string>
#include <vector>

#include <process.h>

namespace {
int checks = 0;

void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
    ++checks;
}

std::string read(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}

size_t count(const std::string& text, const std::string& part)
{
    size_t found = 0;
    for (size_t at = text.find(part); at != std::string::npos; at = text.find(part, at + part.size())) ++found;
    return found;
}

bool has(const std::string& text, const std::string& part) { return count(text, part) != 0; }

// ---------------------------------------------------------------- the command line decides
void plans(const std::filesystem::path& scratch)
{
    const auto saves = scratch / "default";
    const auto plan = [&](std::vector<const wchar_t*> arguments, const wchar_t* setting = L"", bool automated = false,
                          bool redirected = false) {
        arguments.insert(arguments.begin(), L"gangstar-wch.exe");
        return planErrorReport(int(arguments.size()), arguments.data(), saves, setting, automated, redirected);
    };
    using Plan = ErrorReportPlan;
    const auto log = saves / errorLogName;
    // A player: a double click, the data folder dropped on the program, or the switch.
    require(plan({}).dialog == Plan::box && plan({}).log == log, "a double click gets no dialog or log");
    require(plan({L"data"}).dialog == Plan::box && plan({L"data"}).log == log, "the game data alone gets no dialog or log");
    require(plan({L"data", L"--retail-session", L"--error-dialog"}).dialog == Plan::box, "--error-dialog gets no dialog");
    // A script or the Launcher that takes the output: no dialog without the switch, and the log as before.
    require(plan({}, L"", false, true).dialog == Plan::none && plan({L"data"}, L"", false, true).dialog == Plan::none &&
                plan({L"data"}, L"", false, true).log == log,
            "a run with redirected output gets a dialog");
    require(plan({L"data", L"--error-dialog"}, L"", false, true).dialog == Plan::box, "redirected output turns --error-dialog off");
    // Everything else gets none, and the default save directory is no place for a smoke test's log.
    require(plan({L"data", L"--retail-session"}).dialog == Plan::none, "an option alone gets a dialog");
    require(plan({L"--unknown"}).dialog == Plan::none, "an option in the place of the data gets a dialog");
    for (const auto* smoke : {L"--smoke-test", L"--opening-smoke-test", L"--session-keys-smoke-test", L"--a-later-smoke-test"}) {
        const auto automated = plan({L"data", L"--error-dialog", smoke});
        require(automated.dialog == Plan::none && automated.log.empty(), "a smoke test gets a dialog or the player's log");
    }
    require(plan({L"data", L"--texture", L"a.pvr"}).log.empty(), "--texture gets a log");
    require(plan({L"data"}, L"0").dialog == Plan::none && plan({L"data", L"--error-dialog"}, L"0").dialog == Plan::none,
            "OPENGANGSTAR_ERROR_DIALOG=0 leaves the dialog");
    require(plan({L"data"}, L"", true).dialog == Plan::none && plan({}, L"print", true).dialog == Plan::none,
            "a background run gets a dialog");
    require(plan({L"data"}, L"print").dialog == Plan::print && plan({L"data", L"--smoke-test"}, L"print").dialog == Plan::none,
            "OPENGANGSTAR_ERROR_DIALOG=print does more than replace the dialog");
    // --save-dir takes the log along, for a smoke test too.
    const auto own = scratch / "own";
    require(plan({L"data", L"--save-dir", own.c_str(), L"--smoke-test"}).log == own / errorLogName, "--save-dir has no log");
    // Never into the game data.
    const auto data = scratch / "data", within = data / "saves";
    require(plan({data.c_str(), L"--save-dir", within.c_str()}).log.empty(), "the log lies in the game data");
}

// ---------------------------------------------------------------- the log and the hook
std::vector<std::wstring> shown;
void record(const wchar_t* text) noexcept { shown.emplace_back(text); }

void logAndDialog(const std::filesystem::path& scratch)
{
    const auto log = scratch / "new" / "saves" / errorLogName;
    startErrorReport(log, record);
    require(!std::filesystem::exists(scratch / "new"), "the log's directory was made without an error");
    reportFatalError("Could not read Stra\xc3\x9f"
                     "e.bin\nof the game data.\n");
    const auto text = read(log);
    require(count(text, "\n") == 1 && has(text, " Could not read Stra\xc3\x9f" "e.bin of the game data.\r\n") && text.size() > 20 &&
                text[4] == '-' && text[10] == ' ' && text[13] == ':',
            "the log is not one line with the time and the reason: " + text);
    require(shown.size() == 1 && shown[0].find(L"Could not read Stra\u00dfe.bin") != std::wstring::npos &&
                shown[0].find(log.native()) != std::wstring::npos,
            "the dialog does not hold the reason and the log's path");
    recordFatalError("a later reason");
    require(shown.size() == 1 && !has(read(log), "later"), "a second reason was reported");
    // A second start adds a line. Without a hook there is no dialog.
    startErrorReport(log, nullptr);
    reportFatalError("The second start's reason.");
    require(count(read(log), "\n") == 2 && shown.size() == 1, "a second start does not add a line, or shows a dialog");
    // No log: the dialog names none.
    startErrorReport({}, record);
    reportFatalError("No log.");
    require(shown.size() == 2 && shown[1].find(L"also in") == std::wstring::npos, "a missing log is named");
    // A log that cannot be written (its directory is a file) is not named either.
    std::ofstream(scratch / "file") << "x";
    startErrorReport(scratch / "file" / errorLogName, record);
    reportFatalError("No place.");
    require(shown.size() == 3 && shown[2].find(L"also in") == std::wstring::npos, "a log that was not written is named");

    // The size is limited: a full log becomes the old one, which the next full log replaces.
    require(emptyButForErrorLog(log.parent_path()), "the log alone makes a save directory used");
    const auto old = log.parent_path() / errorLogOldName;
    for (int round = 0; round < 2; ++round) {
        std::ofstream(log, std::ios::binary | std::ios::trunc) << std::string(size_t(errorLogLimit), char('a' + round));
        startErrorReport(log, nullptr);
        reportFatalError("After a full log.");
        require(count(read(log), "\n") == 1 && read(old).size() == size_t(errorLogLimit) && read(old)[0] == char('a' + round),
                "a full log was not set aside");
    }
    startErrorReport(log, nullptr);
    recordFatalError(std::string(100000, 'x').c_str());
    require(read(log).size() < 8192, "a long reason is not cut");
    require(emptyButForErrorLog(log.parent_path()), "the two logs make a save directory used");
    std::ofstream(log.parent_path() / "Gangstar2.sav") << "x";
    require(!emptyButForErrorLog(log.parent_path()), "a save does not make a save directory used");
}

// ---------------------------------------------------------------- how a process ends
// Exit code 90 instead of a failure that would open a window.
void requireQuiet()
{
    bool quiet = _set_error_mode(_REPORT_ERRMODE) == _OUT_TO_STDERR && (GetErrorMode() & SEM_NOGPFAULTERRORBOX);
    const unsigned abortFlags = _set_abort_behavior(0, 0);
    quiet = quiet && !(abortFlags & (_WRITE_ABORT_MSG | _CALL_REPORTFAULT));
#ifdef _DEBUG
    for (const int type : {_CRT_ASSERT, _CRT_ERROR}) quiet = quiet && !(_CrtSetReportMode(type, _CRTDBG_REPORT_MODE) & _CRTDBG_MODE_WNDW);
#endif
    if (!quiet) _exit(90);
}

void throws() noexcept(false) { throw std::runtime_error("a reason nobody caught"); }
void letsItOut() noexcept { throws(); }

int child(const std::string& way, const wchar_t* log)
{
    if (log[0]) startErrorReport(log, errorDialogPrint);
    requireQuiet();
    if (way == "teardown") retailTeardownAbort("~Thing", "it is still linked");
    if (way == "terminate") letsItOut();
    if (way == "abort") std::abort();
    if (way == "crash") {
        volatile int* volatile nowhere = nullptr;
        *nowhere = 1;
    }
#ifdef _DEBUG
    if (way == "assert") assert(!"a failed assertion");
    if (way == "report") _ASSERTE(!"a failed runtime check");
#endif
    return 91;
}

struct Ended {
    DWORD code = 0;
    std::string errors, log;
};

Ended run(const std::filesystem::path& scratch, const std::string& way, bool withLog)
{
    const auto directory = scratch / (way + (withLog ? "" : "-plain"));
    std::filesystem::create_directories(directory);
    const auto errors = directory / "stderr.txt", log = directory / "saves" / errorLogName;
    wchar_t self[MAX_PATH];
    GetModuleFileNameW(nullptr, self, MAX_PATH);
    std::wstring command = L"\"" + std::wstring(self) + L"\" --child " + std::wstring(way.begin(), way.end()) + L" \"" +
                           (withLog ? log.native() : L"") + L"\"";
    SECURITY_ATTRIBUTES inherit{sizeof inherit, nullptr, TRUE};
    const HANDLE file = CreateFileW(errors.c_str(), GENERIC_WRITE, FILE_SHARE_READ, &inherit, CREATE_ALWAYS, 0, nullptr);
    STARTUPINFOW start{sizeof start};
    start.dwFlags = STARTF_USESTDHANDLES;
    start.hStdOutput = start.hStdError = file;
    PROCESS_INFORMATION process{};
    const bool started = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &start, &process);
    CloseHandle(file);
    require(started, "the child process did not start");
    const bool ended = WaitForSingleObject(process.hProcess, 60000) == WAIT_OBJECT_0;
    if (!ended) TerminateProcess(process.hProcess, 92);
    Ended result;
    GetExitCodeProcess(process.hProcess, &result.code);
    CloseHandle(process.hThread);
    CloseHandle(process.hProcess);
    require(ended, way + ": the process did not end");
    result.errors = read(errors);
    result.log = read(log);
    return result;
}

void endings(const std::filesystem::path& scratch)
{
    struct Case {
        const char* way;
        DWORD code;
        const char* reason;
        bool dialog;
    };
    std::vector<Case> cases{{"teardown", 3, "Teardown failure in ~Thing: it is still linked", true},
                            {"terminate", 3, "a reason nobody caught", true},
                            {"abort", 3, "abort() without a reason", true},
                            {"crash", EXCEPTION_ACCESS_VIOLATION, "Crash: exception 0xC0000005 at the program + 0x", false}};
#ifdef _DEBUG
    cases.push_back({"assert", 3, "abort() without a reason", true}); // the assertion's own text is on stderr
    cases.push_back({"report", 3, "a failed runtime check", true});
#endif
    for (const auto& c : cases) {
        const auto ended = run(scratch, c.way, true);
        const std::string where = std::string(c.way) + " (exit " + std::to_string(ended.code) + "): " + ended.errors + ended.log;
        require(ended.code == c.code, "wrong exit code, " + where);
        require(count(ended.log, "\n") == 1 && has(ended.log, c.reason), "the log holds no single reason, " + where);
        require(count(ended.errors, "Error dialog: ") == (c.dialog ? 1u : 0u), "the dialog was wrongly chosen, " + where);
        require(!ended.errors.empty(), "stderr holds nothing, " + where);
        // A test program without any setting of its own (tests/quiet_crt.cpp is linked into each).
        const auto plain = run(scratch, c.way, false);
        require(plain.code == c.code && plain.log.empty(), std::string(c.way) + " in a plain test program: exit " + std::to_string(plain.code));
    }
    require(has(run(scratch, "crash", true).log, ", writing 0x0\r\n"), "the crash line has no address");
}
} // namespace

int wmain(int argc, wchar_t** argv)
{
    if (argc == 4 && std::wcscmp(argv[1], L"--child") == 0) {
        return child(std::filesystem::path(argv[2]).string(), argv[3]);
    }
    const auto scratch = std::filesystem::temp_directory_path() / ("opengangstar_error_report_" + std::to_string(_getpid()));
    int result = 0;
    try {
        std::filesystem::remove_all(scratch);
        std::filesystem::create_directories(scratch);
        plans(scratch);
        endings(scratch);
        logAndDialog(scratch);
        std::cout << "Error report checks passed (" << checks << ").\n";
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        result = 1;
    }
    std::error_code ignored;
    std::filesystem::remove_all(scratch, ignored);
    return result;
}
