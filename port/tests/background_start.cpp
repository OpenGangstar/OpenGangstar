// OG-746: gangstar-wch.exe started without a smoke option and with OPENGANGSTAR_BACKGROUND_WINDOW=1, as an automated check
// starts it: the logo, the movie, the splash, the main menu and a New Game, on the run's own desktop.
//  * It is silent. The peak of its audio session at the output device (IAudioMeterInformation) is 0 all the time, while the
//    session is active, so its players do run.
//  * The save folder holds an OpenGangstar.sav, the save of the shorter game that older versions had, and no Gangstar2.sav.
//    The main menu's first button then starts a New Game, not Continue, and the file keeps its bytes.
// background_start_test <gangstar-wch.exe> <game data> <scratch folder>
#include "../private_desktop.h"

#include <audiopolicy.h>
#include <mmdeviceapi.h>
#include <endpointvolume.h>
#include <mmsystem.h>
#include <wrl/client.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iostream>
#include <iterator>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;

void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
}

// The loudest sample that Windows has seen from the audio sessions of a process, and whether one was running.
class Meter {
public:
    explicit Meter(DWORD process) : process(process)
    {
        ComPtr<IMMDeviceEnumerator> devices;
        ComPtr<IMMDevice> device;
        if (SUCCEEDED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL, IID_PPV_ARGS(&devices))) &&
            SUCCEEDED(devices->GetDefaultAudioEndpoint(eRender, eConsole, &device)))
            device->Activate(__uuidof(IAudioSessionManager2), CLSCTX_ALL, nullptr, &manager);
    }
    bool available() const { return manager != nullptr; }
    void read()
    {
        ComPtr<IAudioSessionEnumerator> sessions;
        int count = 0;
        require(SUCCEEDED(manager->GetSessionEnumerator(&sessions)) && SUCCEEDED(sessions->GetCount(&count)),
                "Windows does not list the audio sessions.");
        for (int i = 0; i < count; ++i) {
            ComPtr<IAudioSessionControl> session;
            ComPtr<IAudioSessionControl2> owner;
            ComPtr<IAudioMeterInformation> meter;
            DWORD id = 0;
            if (FAILED(sessions->GetSession(i, &session)) || FAILED(session.As(&owner)) || FAILED(owner->GetProcessId(&id)) ||
                id != process || FAILED(session.As(&meter)))
                continue;
            AudioSessionState state{};
            float now = 0;
            require(SUCCEEDED(session->GetState(&state)) && SUCCEEDED(meter->GetPeakValue(&now)), "The meter cannot be read.");
            active += state == AudioSessionStateActive;
            peak = std::max(peak, now);
        }
    }
    int active = 0;
    float peak = 0;

private:
    DWORD process;
    ComPtr<IAudioSessionManager2> manager;
};

// The meter sees the smallest sound there is: samples of 1 and -1, which nobody can hear.
void checkMeter()
{
    std::vector<int16_t> samples(22050);
    for (size_t i = 0; i < samples.size(); ++i) samples[i] = i / 25 % 2 ? 1 : -1;
    const WAVEFORMATEX format{WAVE_FORMAT_PCM, 1, 22050, 44100, 2, 16, 0};
    HWAVEOUT device = nullptr;
    require(waveOutOpen(&device, WAVE_MAPPER, &format, 0, 0, CALLBACK_NULL) == MMSYSERR_NOERROR, "waveOutOpen failed.");
    WAVEHDR header{};
    header.lpData = reinterpret_cast<LPSTR>(samples.data());
    header.dwBufferLength = DWORD(samples.size() * 2);
    waveOutPrepareHeader(device, &header, sizeof header);
    waveOutWrite(device, &header, sizeof header);
    Meter meter(GetCurrentProcessId());
    for (int i = 0; i < 40 && meter.peak == 0; ++i, Sleep(25)) meter.read();
    waveOutReset(device);
    waveOutUnprepareHeader(device, &header, sizeof header);
    waveOutClose(device);
    require(meter.peak > 0 && meter.peak < 0.001f, "The meter does not see samples of 1: " + std::to_string(meter.peak));
}

class Game {
public:
    Game(const std::wstring& program, const std::wstring& data, const std::wstring& saves)
    {
        SetEnvironmentVariableW(L"OPENGANGSTAR_BACKGROUND_WINDOW", L"1");
        SetEnvironmentVariableW(L"OPENGANGSTAR_ERROR_DIALOG", L"0");
        for (const wchar_t* other : {L"OPENGANGSTAR_FRAME_DUMP", L"OPENGANGSTAR_VULKAN_FAULTS"})
            SetEnvironmentVariableW(other, nullptr);
        SECURITY_ATTRIBUTES inherited{sizeof inherited, nullptr, TRUE};
        HANDLE write = nullptr;
        require(CreatePipe(&output, &write, &inherited, 0) && SetHandleInformation(output, HANDLE_FLAG_INHERIT, 0), "No pipe.");
        std::wstring command = L"\"" + program + L"\" \"" + data + L"\" --save-dir \"" + saves + L"\"";
        STARTUPINFOW start{sizeof start};
        start.dwFlags = STARTF_USESTDHANDLES; // a pipe, no file: the variable alone makes the run an automated one
        start.hStdOutput = start.hStdError = write;
        const bool started = CreateProcessW(nullptr, command.data(), nullptr, nullptr, TRUE, CREATE_NO_WINDOW, nullptr, nullptr, &start,
                                            &process);
        CloseHandle(write);
        require(started, "Could not start the game.");
        reader = std::thread([this] {
            char bytes[4096];
            for (DWORD count = 0; ReadFile(output, bytes, sizeof bytes, &count, nullptr) && count;) {
                const std::lock_guard<std::mutex> lock(mutex);
                said.append(bytes, count);
            }
        });
    }
    ~Game()
    {
        TerminateProcess(process.hProcess, 9); // nothing when it has ended
        reader.join();
        for (const HANDLE handle : {process.hProcess, process.hThread, output}) CloseHandle(handle);
    }
    DWORD id() const { return process.dwProcessId; }
    std::string text()
    {
        const std::lock_guard<std::mutex> lock(mutex);
        return said;
    }
    bool says(const char* words) { return text().find(words) != std::string::npos; }
    bool runs() const { return WaitForSingleObject(process.hProcess, 0) == WAIT_TIMEOUT; }

    // The window, from a thread on the game's desktop.
    HWND window()
    {
        if (found) return found;
        const std::wstring name = privateDesktopPrefix + std::to_wstring(id());
        const HDESK desktop = OpenDesktopW(name.c_str(), 0, FALSE, GENERIC_ALL);
        require(desktop && SetThreadDesktop(desktop), "The game has no desktop of its own.");
        EnumDesktopWindows(desktop, [](HWND each, LPARAM data) -> BOOL {
            wchar_t type[64]{};
            GetClassNameW(each, type, 64);
            if (std::wstring(type) != L"OpenGangstar") return TRUE;
            *reinterpret_cast<HWND*>(data) = each;
            return FALSE;
        }, reinterpret_cast<LPARAM>(&found));
        require(found != nullptr, "The game has no window.");
        return found;
    }
    DWORD end()
    {
        require(PostMessageW(window(), WM_CLOSE, 0, 0), "The game's window takes no message.");
        require(WaitForSingleObject(process.hProcess, 30000) == WAIT_OBJECT_0, "The game does not end.");
        DWORD code = 0;
        GetExitCodeProcess(process.hProcess, &code);
        return code;
    }

private:
    HANDLE output = nullptr;
    PROCESS_INFORMATION process{};
    std::thread reader;
    std::mutex mutex;
    std::string said;
    HWND found = nullptr;
};

std::string bytesOf(const std::filesystem::path& path)
{
    std::ifstream file(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(file), {}};
}
}

int wmain(int argc, wchar_t** argv)
try {
    require(argc == 4, "background_start_test <gangstar-wch.exe> <game data> <scratch folder>");
    const PrivateDesktop own(L"OpenGangstar-test-" + std::to_wstring(GetCurrentProcessId()));
    // What tells an automated run's window from a player's, whose sound stays on.
    for (const DWORD style : {DWORD(0), DWORD(WS_EX_NOACTIVATE)}) {
        const HWND window = CreateWindowExW(style, L"STATIC", L"OG-746", WS_CAPTION, 0, 0, 64, 64, nullptr, nullptr,
                                            GetModuleHandleW(nullptr), nullptr);
        require(window && automatedWindow(window) == (style != 0), "automatedWindow is wrong.");
        DestroyWindow(window);
    }

    // The retail save's bytes under the old name: a program that read it would offer Continue.
    const std::filesystem::path data = argv[2], saves = std::filesystem::path(argv[3]) / "saves";
    std::filesystem::remove_all(saves);
    std::filesystem::create_directories(saves);
    const std::string old = bytesOf(data / "Gangstar2.sav");
    require(!old.empty(), "The game data has no Gangstar2.sav.");
    std::ofstream(saves / "OpenGangstar.sav", std::ios::binary) << old;

    // The rest runs in a thread without windows, which can move to the game's desktop.
    std::string error, skipped;
    std::thread([&] {
        try {
            require(SUCCEEDED(CoInitializeEx(nullptr, COINIT_MULTITHREADED)), "CoInitializeEx failed.");
            if (!Meter(0).available() || waveOutGetNumDevs() == 0) {
                skipped = "there is no audio output.";
                return;
            }
            checkMeter();
            Game game(argv[1], data.wstring(), saves.wstring());
            Meter meter(game.id());
            const auto until = [&](const char* what, int seconds, const std::function<bool()>& done) {
                meter.active = 0;
                const auto limit = GetTickCount64() + 1000ull * seconds;
                while (!done()) {
                    require(game.runs(), std::string("The game ended before ") + what + ":\n" + game.text());
                    require(GetTickCount64() < limit, std::string("The game did not reach ") + what + ":\n" + game.text());
                    meter.read();
                    require(meter.peak == 0, std::string("The game is not silent before ") + what + ": peak " +
                                                 std::to_string(meter.peak));
                    Sleep(20);
                }
                std::cout << "Silent until " << what << ", its audio session active in " << meter.active << " readings.\n"
                          << std::flush;
                return meter.active;
            };
            const auto wait = [&](const char* what, int milliseconds) {
                return until(what, 1000, [end = GetTickCount64() + milliseconds] { return GetTickCount64() >= end; });
            };
            const int movie = until("the end of the movie", 180, [&] { return game.says("intro video frames."); });
            const int splash = wait("the splash's tap", 2000);
            PostMessageW(game.window(), WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(427, 240));
            PostMessageW(game.window(), WM_LBUTTONUP, 0, MAKELPARAM(427, 240));
            until("the main menu", 60, [&] { return game.says("Presented the GameSWF menu"); });
            const int menu = wait("the main menu's first key", 3000);
            for (int press = 0; press < 20 && !game.says("Entered GSLoading"); ++press) {
                PostMessageW(game.window(), WM_KEYDOWN, VK_RETURN, 0);
                wait("the key's release", 150);
                PostMessageW(game.window(), WM_KEYUP, VK_RETURN, 0);
                wait("the next key", 1000);
            }
            require(game.says("(New Game)") && !game.says("(Continue)"),
                    "The main menu's first button did not start a New Game:\n" + game.text());
            const int opening = wait("the end of the game's first 15 seconds", 15000);
            require(movie && splash && menu && opening, "The game plays nothing, so its silence says nothing:\n" + game.text());
            const DWORD code = game.end();
            require(code == 0, "The game ended with " + std::to_string(code) + ":\n" + game.text());
        } catch (const std::exception& exception) {
            error = exception.what();
        }
    }).join();
    require(error.empty(), error);
    if (!skipped.empty()) {
        std::cout << "OG-746 skip: " << skipped << '\n';
        return 0;
    }
    require(bytesOf(saves / "OpenGangstar.sav") == old, "The old save was changed.");
    std::filesystem::remove_all(saves);
    std::cout << "A background start is silent, and starts a New Game beside an OpenGangstar.sav that keeps its bytes.\n";
    return 0;
} catch (const std::exception& error) {
    std::cerr << error.what() << '\n';
    return 1;
}
