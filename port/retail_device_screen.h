#pragma once

// OG-508: the original's surface size and device screen, the one definition every 2D, touch, camera-ray and HUD site
// of the port reads (llvm-objdump --mcpu=arm1136jf-s of the pinned libsanangeles.so).
//
// sWindowWidth / sWindowHeight (.data 0x4b538c / 0x4b5390, GOT +0x35f8 / +0xec4; ELF default 0x356 / 0x1e0 = 854 x 480):
//   GameRenderer.onSurfaceCreated passes Display.getWidth / getHeight to GameRenderer.nativeInit(1, w, h) 0x2d144c,
//   which on the first init stores them and runs appInit; nativeResize 0x2d1420 (onSurfaceChanged) stores the surface
//   size and calls glViewport(0, 0, w, h). Later readers: CCommonGLDriver::genericDriverInit 0x2c7c05 and setViewPort
//   0x2c636d (glViewport(x0, H - y1, sWindowWidth, sWindowHeight): every device viewport is shown on the whole
//   surface), Application::LogoDraw 0x2d4a6d (PaintFrame(0, sWindowWidth / 3, 165, 0)), CLowResCitySceneManager::
//   drawAll 0x2d809d (never run: the class is never constructed, VISIBILITY.md OG-517) and CCustomSceneManager::drawAll
//   0x2d87a9 (the list sorts when > 800), the CHudManager ctor 0x324c85 (huds.bsprite when > 800, else huds_2.bsprite,
//   0x3253e0) and ScriptManager::setup 0x33ea89 (cinematics_hud.bsprite when > 800, else cinematics_hud_2.bsprite).
//   The port has no Android display: its window's client area is created at the .data default (main.cpp createWindow).
// appInit 0x2d2758: createDevice(9, dimension2d(d2iz(sWindowWidth / 1.5), d2iz(sWindowHeight / 1.5)), 16, ...)
//   (__aeabi_ddiv by the double 1.5 at 0x2d279c / 0x2d27b4, d2iz at 0x2d27a0 / 0x2d27b8; createDevice 0x2d27ce): the
//   device screen, 569 x 320 at the default. Application::GetScreenDimensions 0x2d483d returns its viewport size.
// appOnTouch 0x2d2510: each surface coordinate times the double 0.6666 (0x3fe554c985f06f69, __aeabi_dmul at 0x2d2544 /
//   0x2d2558), d2iz: the device's touch point. The device has no other screen mapping: nothing shifts or anchors a
//   HUD element (OG-503's port-only anchor shift is gone).
//
// OPENGANGSTAR_OG508_LEGACY_480=1 (diagnostic only, off in every normal run) restores the pre-OG-508 port screen: a
// 480 x 320 window, device screen and touch space, sWindowWidth 480 (drawAll unsorted, cinematics_hud_2 in the
// retail session's ScriptManager), huds.bsprite whatever the width, and OG-503's anchor shifts of huds.bsprite's
// 568-wide canvas onto the 480-wide screen. It exists only to show which pins OG-508 moves.

#include <cstdint>
#include <cstdlib>
#include <string_view>

inline constexpr std::int32_t retailDefaultWindowWidth = 854;  // sWindowWidth .data 0x4b538c
inline constexpr std::int32_t retailDefaultWindowHeight = 480; // sWindowHeight .data 0x4b5390
inline constexpr double retailAppInitScreenDivisor = 1.5;      // appInit 0x2d27f0 literal 0x3ff80000_00000000
inline constexpr double retailAppOnTouchScale = 0.6666;        // appOnTouch 0x2d2590 literal 0x3fe554c9_85f06f69
inline constexpr std::int32_t retailWideScreenMinimumWidth = 800; // `movs #0xc8; lsls #2` (CHudManager, ScriptManager)

// huds.bsprite (568 x 320 canvas) / cinematics_hud.bsprite are the sWindowWidth > 800 layouts.
inline constexpr bool retailWideScreen(std::int32_t windowWidth) { return windowWidth > retailWideScreenMinimumWidth; }

struct RetailDeviceScreen {
    std::int32_t windowWidth = 0, windowHeight = 0; // sWindowWidth / sWindowHeight
    std::int32_t width = 0, height = 0;             // the device (Application::GetScreenDimensions)
    bool legacy480 = false;                         // OPENGANGSTAR_OG508_LEGACY_480=1
    float halfWidth() const { return static_cast<float>(width) / 2.f; }
    float halfHeight() const { return static_cast<float>(height) / 2.f; }
};

// __aeabi_d2iz: truncation toward zero (the values here are in int range).
inline constexpr std::int32_t retailDeviceD2iz(double value) { return static_cast<std::int32_t>(value); }

// appInit 0x2d2758's device size for a surface of windowWidth x windowHeight.
inline constexpr RetailDeviceScreen retailDeviceScreen(std::int32_t windowWidth, std::int32_t windowHeight)
{
    return {windowWidth, windowHeight,
            retailDeviceD2iz(static_cast<double>(windowWidth) / retailAppInitScreenDivisor),
            retailDeviceD2iz(static_cast<double>(windowHeight) / retailAppInitScreenDivisor), false};
}

// appOnTouch 0x2d2510: one surface coordinate to the device's.
inline constexpr std::int32_t retailAppOnTouchCoordinate(std::int32_t surface)
{
    return retailDeviceD2iz(static_cast<double>(surface) * retailAppOnTouchScale);
}

inline bool retailOg508Legacy480()
{
    static const bool legacy = [] {
        char* value = nullptr;
        std::size_t length = 0;
#ifdef _MSC_VER
        if (_dupenv_s(&value, &length, "OPENGANGSTAR_OG508_LEGACY_480") != 0 || !value) return false;
        const bool on = std::string_view(value) == "1";
        std::free(value);
        return on;
#else
        (void)length;
        value = std::getenv("OPENGANGSTAR_OG508_LEGACY_480");
        return value && std::string_view(value) == "1";
#endif
    }();
    return legacy;
}

// The process's surface and device screen: the .data default surface (854 x 480, device 569 x 320), or the
// OPENGANGSTAR_OG508_LEGACY_480 diagnostic's 480 x 320.
inline const RetailDeviceScreen& retailProcessDeviceScreen()
{
    static const RetailDeviceScreen screen = retailOg508Legacy480()
                                                 ? RetailDeviceScreen{480, 320, 480, 320, true}
                                                 : retailDeviceScreen(retailDefaultWindowWidth, retailDefaultWindowHeight);
    return screen;
}

// OG-515: OPENGANGSTAR_OG515_UNSORTED_480=1 (diagnostic only, off in every normal run) makes the retail session's runtime
// CCustomSceneManager::drawAll 0x2d87a9 read sWindowWidth 480 for its `> 800` sort gate (unsorted lists), OG-508's
// former PORT DEVIATION, while every other sWindowWidth reader keeps the process's surface. It exists only to show which
// pins OG-515's sorted drawAll moves (RetailWorldSessionOwners::diagnosticDrawAllWindowWidth).
inline bool retailOg515Unsorted480()
{
    static const bool unsorted = [] {
        char* value = nullptr;
        std::size_t length = 0;
#ifdef _MSC_VER
        if (_dupenv_s(&value, &length, "OPENGANGSTAR_OG515_UNSORTED_480") != 0 || !value) return false;
        const bool on = std::string_view(value) == "1";
        std::free(value);
        return on;
#else
        (void)length;
        value = std::getenv("OPENGANGSTAR_OG515_UNSORTED_480");
        return value && std::string_view(value) == "1";
#endif
    }();
    return unsorted;
}
