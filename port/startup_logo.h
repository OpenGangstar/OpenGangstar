#pragma once

#include "texture.h"

class FileSystemBase;

struct SpriteRegion {
    uint32_t sourceX;
    uint32_t sourceY;
    uint32_t targetX;
    uint32_t targetY;
    uint32_t width;
    uint32_t height;
    bool flipX = false;
    bool flipY = false;
};

struct StartupLogo {
    Image atlas;
    std::vector<SpriteRegion> regions;
};

struct RetailSprite;

// The screen regions of the logo's frame 0 painted at (width / 3, 165), clipped to the width x height screen.
std::vector<SpriteRegion> startupLogoRegions(const RetailSprite& sprite, uint32_t width, uint32_t height);
StartupLogo readStartupLogo(FileSystemBase& assets, uint32_t width, uint32_t height);
