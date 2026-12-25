#pragma once

#include "retail_sprite.h"
#include "retail_sprite_globals.h"
#include "texture.h"

#include <cstdint>
#include <optional>
#include <vector>

class FileSystemBase;

struct StartupLogo {
    Image atlas;
    // OG-337: Application::LogoDraw 0x2d4a6c's PaintFrame(0, sWindowWidth / 3, 165, 0) (0x2d4adc) module draw2DImage calls,
    // unclipped (retailSpritePaintFrameImages over gameloft_logo_01.bsprite; ASprite +0x21 is 0 after StartLogo).
    std::vector<RetailSpriteImageDraw> images;
};

// PaintFrame(0, windowWidth / 3, 165, 0)'s images. OG-508: LogoDraw reads sWindowWidth (GOT +0x35f8, 0x2d4b04), the surface
// width, not the device's: at the 854 x 480 default the logo's x is 284 on the 569 x 320 device screen (its centre). Throws for
// an empty frame and for a module with a negative width or height.
std::vector<RetailSpriteImageDraw> startupLogoImages(const RetailSprite& sprite, uint32_t windowWidth);
StartupLogo readStartupLogo(FileSystemBase& assets, uint32_t windowWidth);

// OG-337: one Application::LogoDraw 0x2d4a6c frame on the width x height screen. beginSpriteFrame(device, 255)
// clears to SColor(255, 255, 255, 255) (setClearColor, beginScene, clearBuffers(3), beginScene2D), then
// PaintFrame(0, sWindowWidth / 3, 165, 0) (readStartupLogo's paints) issues each module's draw2DImage under ASprite::s_global_transform: appInit
// 0x2d27e2 runs InitWin32 -> Application::Init before any LogoUpdate, so the logo is painted under Init's
// (-0.375, -0.375, 0) translation (RetailApplication::spriteGlobals) through the driver's 2D quad path
// (retailDriverDraw2DImage: GL_LINEAR, the w / (w - 1) projection). orthoOrientation is the driver's +0x4bc. A set
// s_global_color throws (not ported), as does whatever retailDriverDraw2DImage refuses.
// OG-755: `screen` is the width x height device screen the projection is made from; the target is the surface, cleared white.
void drawStartupLogo(const StartupLogo& logo, RetailDriver2DTarget target, const RetailSpriteGlobals& spriteGlobals,
                     const std::optional<int32_t>& orthoOrientation, const RetailDriver2DScreen& screen);
// The same on the CPU, on a surface of the device screen's own size, for the tests.
Image rasterStartupLogo(const StartupLogo& logo, uint32_t width, uint32_t height,
                        const RetailSpriteGlobals& spriteGlobals, const std::optional<int32_t>& orthoOrientation);
