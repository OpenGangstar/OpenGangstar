#pragma once

// OG-284a: the application's GSLoading screen (RetailLoadingScreen, retail_state_machine.h).
//
// GSLoading::m_background 0x4b6ee8 is the ASprite GSLoading::ctor 0x2e2ce5 creates on the first entry
// (operator new(0x34), ASprite::ASprite("./splash.bsprite") 0x349ac1); only the static
// GSLoading::LoadingPaused 0x2e2bb4 deletes it and LoadingResumed 0x2e2b70 recreates it. It outlives every
// GSLoading, so the native owner is the application's RetailApplicationLoadingScreen (one per application,
// lent to every RetailWorldSession through RetailWorldSessionOwners::loadingScreen).
//
// GSLoading::draw 0x2e2d45 (RetailGSLoading::draw) brackets its three ASprite::PaintFrame 0x34a0f1 calls
// with the video driver's beginScene2D (Application +0x24 device vt+0x18, driver vt+0x28) and endScene2D
// (driver vt+0x2c). PaintFrame runs PaintFModule 0x34a015 per frame module and PaintModule 0x349e15 per
// sprite module; PaintModule's driver calls are setTransform(1, ASprite::s_global_transform) (vt+0x3c),
// draw2DImage(texture, dest, source, clip, ASprite::s_global_color, true) (vt+0xc4) and
// setTransform(0, irr::core::IdentityMatrix). Verified by original execution over the retail
// ./splash.bsprite (tests/retail_loading_screen_original.inc, port/build/reviews/OG-284a/og284a_oracle.py).
//
// The screen records each GSLoading::draw as a RetailLoadingDrawList: the three PaintFrame calls as
// RetailHudCommand paintFrame commands (the form the renderer's HUD layers consume) and PaintModule's
// draw2DImage calls (the module-level paint, rasterised by rasterize()). The Vulkan presentation of the
// list is the renderer feed's (OG-286 / OG-288).

#include "retail_hud.h"
#include "retail_sprite.h"
#include "retail_state_machine.h"
#include "texture.h"

#include <array>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class FileSystemBase;

// One ASprite::PaintModule 0x349e15 draw2DImage call (driver vt+0xc4), issued between
// setTransform(1, s_global_transform) and setTransform(0, IdentityMatrix). Rectangles are
// irr::core::rect<s32> (left, top, right, bottom).
struct RetailSpriteImageDraw {
    std::uint16_t module = 0;                // the sprite module (rasterize's atlas region)
    bool flipX = false, flipY = false;       // PaintModule flags 0x10 / 0x20: the source rectangle is swapped
    std::array<std::int32_t, 4> dest{};      // (x, y, x + |source width|, y + |source height|)
    std::array<std::int32_t, 4> source{};    // module (x, y, x + width, y + height), swapped by the flips
    std::array<std::int32_t, 4> clip{};      // (x + clip left, y + clip top, x + clip width, y + clip height)
};
bool operator==(const RetailSpriteImageDraw &, const RetailSpriteImageDraw &);
inline bool operator!=(const RetailSpriteImageDraw &a, const RetailSpriteImageDraw &b) { return !(a == b); }

// ASprite::PaintFrame(frame, x, y, flags) 0x34a0f1 over PaintFModule 0x34a015 and PaintModule 0x349e15
// for an ASprite in its paint mode (+0x20 == 0) with a texture (+0xc != NULL) and the ASprite constructor's
// clip rectangle (+0x24..+0x30 = 0, 0, -1, -1: a negative width / height is the module's). unknown33 is
// ASprite +0x21: PaintModule adds (165, -80) to every module position while it is set (0x349ec4..0x349ed8).
// flags: PaintFrame's 0x10 / 0x20 flips; any other bit throws (not ported). An out-of-range frame throws
// (the original reads past the frame table).
std::vector<RetailSpriteImageDraw> retailSpritePaintFrameImages(const RetailSprite &, std::int32_t frame,
                                                                std::int32_t x, std::int32_t y, std::int32_t flags,
                                                                bool unknown33);

// One GSLoading::draw 0x2e2d45.
struct RetailLoadingDrawList {
    bool begun = false;                         // driver beginScene2D (vt+0x28)
    bool ended = false;                         // driver endScene2D (vt+0x2c)
    RetailHudDrawList paints;                   // the ASprite::PaintFrame calls, in order
    std::vector<RetailSpriteImageDraw> images;  // their PaintModule draw2DImage calls, in order
};

class RetailApplicationLoadingScreen final : public RetailLoadingScreen {
  public:
    // files: the application's FileSystemBase (Application::GetFileSystem, read by ASprite::ASprite(const char*)).
    explicit RetailApplicationLoadingScreen(FileSystemBase &files);

    RetailLoadingBackground *background() override { return value.get(); }
    // GSLoading::ctor 0x2e2d22: m_background = new ASprite("./splash.bsprite"). ASprite::ASprite 0x349ac1 also
    // takes the video driver's texture "./splash.bmp" (then .png, .tga, .psd; loadRetailSpriteAtlas, the bitmap
    // alpha kept as for huds.bsprite). GSLoading::ctor only calls it while m_background is NULL: a second
    // call throws.
    RetailLoadingBackground &createBackground() override;
    void beginDraw() override; // driver beginScene2D: a new draw list (throws inside an open one)
    // ASprite::PaintFrame on m_background (throws outside beginDraw / endDraw or for another sprite).
    // ASprite::s_global_color / s_global_transform have no native owner: the decompiled writers (HudElement,
    // HitWarning, AnalogStick, AnimatedButton draw2d) restore s_global_color to NULL after their paints and
    // s_global_transform is the static identity, so the commands are untinted with the identity transform
    // (the RetailHudCommand defaults, as the HUD ports record outside their own tinted paints).
    void paintFrame(const RetailLoadingBackground &, std::int32_t frame, std::int32_t x, std::int32_t y,
                    std::int32_t flags) override;
    void endDraw() override; // driver endScene2D: the list becomes lastDraw() (throws without beginDraw)

    // GSLoading::LoadingPaused 0x2e2bb4 (static): delete m_background (ASprite vt+4, ~ASprite removes the
    // driver texture) when not NULL; m_background = NULL; MenuManager::setText(7, (const char*)NULL, NULL)
    // 0x2e51fd through menu.
    void loadingPaused(RetailGSLoadingHost &menu);
    // GSLoading::LoadingResumed 0x2e2b70 (static): m_background = new ASprite("./splash.bsprite")
    // unconditionally; +0x21 = 0; MenuManager::setText(7, 0x5000, NULL) 0x2e564d through menu. Native
    // deviation (documented): a still-set m_background is destroyed instead of leaked.
    void loadingResumed(RetailGSLoadingHost &menu);

    // The last completed GSLoading::draw (throws before the first).
    const RetailLoadingDrawList &lastDraw() const;
    // ./splash.bmp (throws before createBackground).
    const Image &atlas() const;
    // Paints lastDraw()'s draw2DImage calls into target (screen pixels, alpha blended in issue order;
    // paintRetailSpriteDraws). A clip rectangle other than the destination throws (not ported: the
    // background's clip is the constructor's).
    void rasterize(Image &target) const;

  private:
    FileSystemBase &files;
    std::unique_ptr<RetailLoadingBackground> value;
    std::optional<Image> texture;
    std::optional<RetailLoadingDrawList> open, last;
};
