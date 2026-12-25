#include "startup_logo.h"
#include "retail_sprite.h"

#include "FileSystemBase.h"
#include "IFileStream.h"

#include <cstddef>
#include <memory>
#include <stdexcept>
#include <string>

std::vector<RetailSpriteImageDraw> startupLogoImages(const RetailSprite& sprite, uint32_t windowWidth)
{
    // ASprite uses absolute table offsets and paints frame zero for the logo.
    if (sprite.frames.empty() || !sprite.frames.front().count)
        throw std::runtime_error("The startup sprite frame has invalid parts.");
    // ASprite::PaintFrame(0, sWindowWidth / 3, 165, 0) 0x34a0f1: one PaintModule 0x349e15 draw2DImage per module.
    auto images = retailSpritePaintFrameImages(sprite, 0, int32_t(windowWidth / 3), 165, 0, false);
    // A negative (sign-extended) module width / height leaves the clip rectangle short of the destination;
    // what the video driver then draws is not reproduced here.
    for (const auto& image : images)
        if (image.clip != image.dest)
            throw std::runtime_error("ASprite::PaintModule 0x349e15: startup sprite module " +
                                     std::to_string(image.module) +
                                     " has a negative width or height; its clipped draw2DImage is not ported.");
    return images;
}

StartupLogo readStartupLogo(FileSystemBase& assets, uint32_t windowWidth)
{
    const char path[] = "gameloft_logo_01.bsprite";
    const std::unique_ptr<IFileStream> spriteFile(assets.openResource(path));
    if (!spriteFile) throw std::runtime_error("Could not open the Gameloft startup sprite.");

    const auto sprite = readRetailSprite(*spriteFile);
    return {loadRetailSpriteAtlas(assets, path, sprite), startupLogoImages(sprite, windowWidth)};
}

void drawStartupLogo(const StartupLogo& logo, RetailDriver2DTarget target, const RetailSpriteGlobals& spriteGlobals,
                     const std::optional<int32_t>& orthoOrientation, const RetailDriver2DScreen& screen)
{
    // PaintModule 0x349e15 reads s_global_color (literal 0x34a00c) for each module; nothing in LogoDraw sets it.
    if (spriteGlobals.color)
        throw std::logic_error("Application::LogoDraw 0x2d4a6c: ASprite::PaintModule 0x349e15's draw2DImage with "
                               "ASprite::s_global_color set is not rasterised.");
    for (const auto& image : logo.images)
        retailDriverDraw2DImage(logo.atlas, image, spriteGlobals.transform, orthoOrientation, target, std::nullopt,
                                RetailSpriteGlobals::identity, screen);
}

Image rasterStartupLogo(const StartupLogo& logo, uint32_t width, uint32_t height,
                        const RetailSpriteGlobals& spriteGlobals, const std::optional<int32_t>& orthoOrientation)
{
    // beginSpriteFrame(device, 255): setClearColor(SColor(255, 255, 255, 255)), clearBuffers(3).
    Image frame{width, height, std::vector<uint32_t>(size_t(width) * height, 0xffffffffu)};
    drawStartupLogo(logo, frame, spriteGlobals, orthoOrientation, {});
    return frame;
}
