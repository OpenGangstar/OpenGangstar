#pragma once

// The automated runs of the program over the world session: --opening-smoke-test, --continue-smoke-test and the others.
#include "application_world.h"
#include "session_frame_renderer.h"
#include "session_script_checks.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>

class IntroMovie;
class RetailSimulatedClock;
class StartupMovieSkip;
class WindowPause;
struct SplashFrames;

// Which smokes a run plays (main.cpp reads the options and refuses what does not go together).
struct SessionSmokeOptions {
    bool openingSmokeTest = false;
    bool continueFallbackTest = false;
    bool sessionContinueTest = false;
    bool quitToMenuTest = false;
    bool pauseResumeTest = false;
    bool missionStartTest = false;
    bool driveRadioTest = false;
    bool savedOptionsTest = false;
    bool skipAimTest = false;
    bool prisonTest = false;
    bool sessionKeysTest = false;
    bool menuKeysTest = false;
    bool focusPauseTest = false;
    bool carDamageTest = false;
    bool achievementTest = false; // OG-581: with quitToMenuTest
    const SessionScriptCheckRequest* scriptCheck = nullptr;
};

// What the smokes need of presentImages (startup_loop.cpp): its objects, and the steps of its message loop.
struct SessionSmokeLoop {
    HWND window;
    Vulkan& vk;
    SessionPicture& picture;
    RetailSimulatedClock& smokeClock;
    StateMachine& machine;
    ResourceFileSystem* assets;
    const SplashFrames* splash;
    Win32TouchInput* touch;
    IntroMovie* movie;
    WindowPause* windowPause;
    std::optional<RetailApplication>& application;
    std::optional<ApplicationHud>& applicationHud;
    std::optional<RetailAudio>& applicationSound;
    std::unique_ptr<MenuRuntime>& menu;
    std::unique_ptr<ApplicationWorld>& applicationWorld;
    std::unique_ptr<ApplicationWorld>& retiredWorld;
    std::unique_ptr<SessionFrameRenderer>& sessionFrame;
    SessionFrameRenderer::Result& sessionFrameResult;
    double logoDuration;
    double& applicationClock;
    bool& introFinished;
    bool& skipSmokeDraws;
    std::chrono::steady_clock::time_point& lastTick;
    std::chrono::steady_clock::duration& dispatched;
    std::function<void()> drawState;
    std::function<void(const char* dump)> drawMainMenu;
    std::function<void()> quitApplication;
    std::function<void()> closeApplication;
    std::function<void()> applicationKeyEvents;
    std::function<void(double milliseconds)> stepMainMenu;
    std::function<bool(double milliseconds)> updateWorld;
    std::function<bool(double milliseconds)> update;
    std::function<bool()> moviePlays;
    std::function<bool()> pausedTick;
    StartupMovieSkip& movieSkip;
};

// Plays them from the logo on. Throws at the first thing that is not as it should be.
void runSessionSmokes(const SessionSmokeOptions& options, const SessionSmokeLoop& loop);
