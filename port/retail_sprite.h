#pragma once

#include "texture.h"
#include "retail_text.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

class IFileStream;
class FileSystemBase;

struct RetailSpriteImage { uint32_t width, height; };
struct RetailSpriteModule { uint8_t image; uint16_t x, y, width, height; };
struct RetailSpritePart { uint16_t index; int16_t x, y; uint8_t palette, flags; };
struct RetailSpriteBounds { int32_t left, right, top, bottom; };
struct RetailSpriteFrame {
    uint16_t first, count;
    std::string name;
    RetailSpriteBounds bounds{};
};
struct RetailSpriteAnimationFrame { uint16_t frame; std::array<uint8_t, 7> parameters; };
struct RetailSprite {
    std::vector<RetailSpriteImage> images;
    std::vector<RetailSpriteModule> modules;
    std::vector<RetailSpritePart> parts;
    std::vector<RetailSpriteFrame> frames, animations;
    std::vector<RetailSpriteAnimationFrame> animationFrames;
};

struct RetailSpriteDraw {
    uint16_t module;
    int32_t x, y;
    bool flipX, flipY;
};

struct RetailHudGauge {
    struct Layer {
        Image image;
        int32_t x, y;
    };
    std::array<Layer, 3> layers;
};

// OG-506: carGauge is CHudManager +148 CarBar(sprite, 112, 113, 114): its background, fill and overlay frames, loaded by
// frame index (retailStatusCarGaugeFrames) as the other two by name.
enum RetailStatusGauge { lifeGauge, armorGauge, carGauge, statusGaugeCount };
inline constexpr std::array<size_t, 3> retailStatusCarGaugeFrames{112, 113, 114};
inline constexpr std::string_view retailCashCharacters = "0123456789$,.";

struct RetailStatusHud {
    std::array<RetailHudGauge, statusGaugeCount> gauges;
    std::array<RetailHudGauge::Layer, 4> spyLayers;
    std::array<RetailHudGauge::Layer, 5> wantedStars;
    std::array<Image, retailCashCharacters.size()> cashGlyphs;
};
RetailStatusHud loadRetailStatusHud(FileSystemBase& assets);
std::string formatRetailCash(int32_t amount, RetailLanguage language);
// The Reward cash on a transparent width x height screen layer (OG-508: the device screen).
Image rasterRetailMissionCash(FileSystemBase& assets, int32_t amount, RetailLanguage language, uint32_t width,
                              uint32_t height);
uint32_t retailGaugeFillLeft(uint32_t width, int32_t value, int32_t maximum);

struct RetailHealthBlink {
    double elapsedMs = 0;
    bool hideFill = false;
    void update(int32_t health, double deltaMs);
};
RetailSprite readRetailSprite(IFileStream& source);
Image loadRetailSpriteAtlas(FileSystemBase& assets, const std::string& spritePath, const RetailSprite& sprite,
                           bool keepBitmapAlpha = false);
Image rasterRetailSpriteFrame(FileSystemBase& assets, const std::string& spritePath, const std::string& frameName,
                              uint32_t width, uint32_t height, int32_t x = 0, int32_t y = 0);
// A dialogue portrait on a transparent width x height screen layer (OG-508: the device screen).
Image rasterRetailDialoguePortrait(FileSystemBase& assets, uint32_t animation, uint32_t width, uint32_t height);
struct RetailSpriteRasterStep {
    Image image;
    uint32_t duration;
};
std::vector<RetailSpriteRasterStep> rasterRetailSpriteAnimation(FileSystemBase& assets,
    const std::string& spritePath, const std::string& animationName, uint32_t width, uint32_t height,
    bool keepBitmapAlpha = false);
void paintRetailSpriteDraws(const RetailSprite& sprite, const Image& atlas,
                           const std::vector<RetailSpriteDraw>& draws, Image& target);
// ASprite::PaintFrame 0x34a0f1 / PaintFModule 0x34a015 module placement: the frame's parts at (x, y), nested
// frames (part flag 8) expanded, flags 1 / 2 the frame flips (PaintFrame flags 0x10 / 0x20). The frame's part
// count is the sign-extended halfword (ldrh, lsls / asrs #16, 0x34a112..0x34a132): 0x8000 and above paint
// nothing. Its first part is ldrsh (0x34a02e): a negative one throws (the original reads before the part
// table). A flipped part subtracts the module's ldrsh width / height (0x34a076, 0x34a08e).
std::vector<RetailSpriteDraw> composeRetailSpriteFrame(const RetailSprite& sprite, size_t frame,
                                                      int32_t x = 0, int32_t y = 0, uint8_t flags = 0);
std::vector<RetailSpriteDraw> composeRetailSpriteAnimationFrame(const RetailSprite& sprite, size_t animation,
                                                               size_t frame, int32_t x = 0, int32_t y = 0,
                                                               uint8_t flags = 0);

// ASprite::GetModule's rectangle as PaintModule 0x349e15 reads it: x (+2) and y (+4) are ldrh, then
// sign-extended (lsls / asrs #16, 0x349f02..0x349f08) for the source rectangle; width (+6) and height (+8)
// are ldrsh (0x349e5e, 0x349e68). RetailSpriteModule keeps the file's unsigned halfwords.
struct RetailSpriteModuleRect {
    int32_t x, y, width, height;
};
inline RetailSpriteModuleRect retailSpriteModuleRect(const RetailSpriteModule& module)
{
    return {int16_t(module.x), int16_t(module.y), int16_t(module.width), int16_t(module.height)};
}

// One ASprite::PaintModule 0x349e15 draw2DImage call (driver vt+0xc4), issued between
// setTransform(1, s_global_transform) and setTransform(0, IdentityMatrix). Rectangles are
// irr::core::rect<s32> (left, top, right, bottom).
struct RetailSpriteImageDraw {
    std::uint16_t module = 0;                // the sprite module (rasterize's atlas region)
    bool flipX = false, flipY = false;       // PaintModule flags 0x10 / 0x20: the source rectangle is swapped
    std::array<std::int32_t, 4> dest{};      // (x, y, x + |width|, y + |height|)
    std::array<std::int32_t, 4> source{};    // module (x, y, x + width, y + height) signed, swapped by the flips
    std::array<std::int32_t, 4> clip{};      // (x + left, y + top, x + clip width, y + clip height); the
                                             // constructor's: (x, y, x + width, y + height), signed extents
};
bool operator==(const RetailSpriteImageDraw &, const RetailSpriteImageDraw &);
inline bool operator!=(const RetailSpriteImageDraw &a, const RetailSpriteImageDraw &b) { return !(a == b); }

// ASprite::PaintFrame(frame, x, y, flags) 0x34a0f1 over PaintFModule 0x34a015 and PaintModule 0x349e15
// for an ASprite in its paint mode (+0x20 == 0) with a texture (+0xc != NULL). spriteClip is the ASprite's
// clip rectangle +0x24..+0x30 (left, top, width, height), the constructor's 0, 0, -1, -1 by default: a negative
// width / height is the module's. It is relative to each module's own position, and width / height are the
// right / bottom edge's distance from it, not from left / top (0x349eda..0x349f00). unknown33 is
// ASprite +0x21: PaintModule adds (165, -80) to every module position while it is set (0x349ec4..0x349ed8).
// flags: PaintFrame's 0x10 / 0x20 flips; any other bit throws (not ported). An out-of-range frame throws
// (the original reads past the frame table). Module rectangles are retailSpriteModuleRect's (signed).
std::vector<RetailSpriteImageDraw> retailSpritePaintFrameImages(const RetailSprite &, std::int32_t frame,
                                                                std::int32_t x, std::int32_t y, std::int32_t flags,
                                                                bool unknown33,
                                                                const std::array<std::int32_t, 4> &spriteClip = {
                                                                    0, 0, -1, -1});
