#include "startup_logo.h"
#include "retail_sprite.h"

#include "FileSystemBase.h"
#include "IFileStream.h"

#include <algorithm>
#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>

std::vector<SpriteRegion> startupLogoRegions(const RetailSprite& sprite, uint32_t width, uint32_t height,
                                             uint32_t windowWidth)
{
    // ASprite uses absolute table offsets and paints frame zero for the logo.
    if (sprite.frames.empty() || !sprite.frames.front().count)
        throw std::runtime_error("The startup sprite frame has invalid parts.");
    std::vector<SpriteRegion> regions;
    // ASprite::PaintFrame(0, sWindowWidth / 3, 165, 0) 0x34a0f1: one PaintModule 0x349e15 draw2DImage per module.
    const uint32_t surfaceWidth = windowWidth ? windowWidth : width;
    for (const auto& image : retailSpritePaintFrameImages(sprite, 0, int32_t(surfaceWidth / 3), 165, 0, false)) {
        // A negative (sign-extended) module width / height leaves the clip rectangle short of the destination;
        // what the video driver then draws is not reproduced here.
        if (image.clip != image.dest)
            throw std::runtime_error("ASprite::PaintModule 0x349e15: startup sprite module " +
                                     std::to_string(image.module) +
                                     " has a negative width or height; its clipped draw2DImage is not ported.");
        const int x = image.dest[0], y = image.dest[1];
        const int left = std::max(0, x), top = std::max(0, y);
        const int right = std::min(int(width), image.dest[2]);
        const int bottom = std::min(int(height), image.dest[3]);
        // The source rectangle's flips swap its edges; its top-left corner is the smaller edge of each pair.
        const int sourceX = std::min(image.source[0], image.source[2]);
        const int sourceY = std::min(image.source[1], image.source[3]);
        if (left < right && top < bottom)
            regions.push_back({uint32_t(sourceX + (image.flipX ? image.dest[2] - right : left - x)),
                               uint32_t(sourceY + (image.flipY ? image.dest[3] - bottom : top - y)),
                               uint32_t(left), uint32_t(top), uint32_t(right - left), uint32_t(bottom - top),
                               image.flipX, image.flipY});
    }
    return regions;
}

StartupLogo readStartupLogo(FileSystemBase& assets, uint32_t width, uint32_t height, uint32_t windowWidth)
{
    const char path[] = "gameloft_logo_01.bsprite";
    const std::unique_ptr<IFileStream> spriteFile(assets.openResource(path));
    if (!spriteFile) throw std::runtime_error("Could not open the Gameloft startup sprite.");

    const auto sprite = readRetailSprite(*spriteFile);
    StartupLogo logo{loadRetailSpriteAtlas(assets, path, sprite), {}, {}};
    logo.regions = startupLogoRegions(sprite, width, height, windowWidth);
    const uint32_t surfaceWidth = windowWidth ? windowWidth : width; // sWindowWidth (OG-508)
    logo.images = retailSpritePaintFrameImages(sprite, 0, int32_t(surfaceWidth / 3), 165, 0, false);
    return logo;
}

Image rasterStartupLogo(const StartupLogo& logo, uint32_t width, uint32_t height,
                        const RetailSpriteGlobals& spriteGlobals, const std::optional<int32_t>& orthoOrientation)
{
    // PaintModule 0x349e15 reads s_global_color (literal 0x34a00c) for each module; nothing in LogoDraw sets it.
    if (spriteGlobals.color)
        throw std::logic_error("Application::LogoDraw 0x2d4a6c: ASprite::PaintModule 0x349e15's draw2DImage with "
                               "ASprite::s_global_color set is not rasterised.");
    // beginSpriteFrame(device, 255): setClearColor(SColor(255, 255, 255, 255)), clearBuffers(3).
    Image frame{width, height, std::vector<uint32_t>(size_t(width) * height, 0xffffffffu)};
    for (const auto& image : logo.images)
        retailDriverDraw2DImage(logo.atlas, image, spriteGlobals.transform, orthoOrientation, frame);
    return frame;
}
