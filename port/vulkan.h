#pragma once

#include "texture.h"
#include "retail_text.h"

#include <windows.h>

struct StartupLogo;
struct SplashFrames;
class IntroMovie;
class Win32TouchInput;
class WindowPause;
class ResourceFileSystem;
struct SessionScriptCheckRequest;

// Keep the swapchain alive until the window closes.
void presentImage(HWND window, const Image& image, bool smokeTest);
void presentStartup(HWND window, const StartupLogo& logo, IntroMovie& movie, const SplashFrames& splash,
                    Win32TouchInput& touch, ResourceFileSystem& assets, bool smokeTest,
                    RetailLanguage language = RetailLanguage::english, bool openingSmokeTest = false,
                    bool retailSession = false, bool openingRetryTest = false, bool lostRaceTest = false,
                    bool continueFallbackTest = false, bool sessionContinueTest = false,
                    bool quitToMenuTest = false, bool pauseResumeTest = false, bool missionStartTest = false,
                    bool pedestrianHitTest = false, bool explosionVictimsTest = false, bool leaveCarTest = false,
                    bool drivingControlsTest = false, bool arrestTest = false, bool deathTest = false,
                    bool arrestRefusedTest = false, bool playerGunTest = false, bool playerSniperTest = false,
                    bool driveRadioTest = false, bool savedOptionsTest = false, bool arriveSeatedTest = false, bool skipAimTest = false,
                    bool parkCarTest = false, bool takeCarTest = false, bool prisonTest = false, bool sessionKeysTest = false,
                    bool menuKeysTest = false, WindowPause* windowPause = nullptr, bool focusPauseTest = false,
                    const SessionScriptCheckRequest* scriptCheck = nullptr);
// OG-284: the run-time switch of the MainMenu Continue / New Game start (STATE_MACHINE.md "OG-284"): true when
// OPENGANGSTAR_RETAIL_SESSION is "1" (main.cpp's --retail-session sets the same switch).
bool retailSessionRequested();
