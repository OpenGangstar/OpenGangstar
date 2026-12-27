#pragma once

// The program from the logo, the intro movie and the menu to the message loop, over the world session.
#include "texture.h"
#include "retail_text.h"

#include <windows.h>

struct StartupLogo;
struct SplashFrames;
class IntroMovie;
class Win32TouchInput;
class WindowPause;
class ResourceFileSystem;
struct SessionSmokeOptions;

// Keep the swapchain alive until the window closes.
void presentImage(HWND window, const Image& image, bool smokeTest);
void presentStartup(HWND window, const StartupLogo& logo, IntroMovie& movie, const SplashFrames& splash,
                    Win32TouchInput& touch, ResourceFileSystem& assets, bool smokeTest,
                    RetailLanguage language, const SessionSmokeOptions& smokes, WindowPause* windowPause);
