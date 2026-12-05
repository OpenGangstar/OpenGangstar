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
// draw2DImage calls (the module-level paint, retailSpritePaintFrameImages in retail_sprite.h; rasterised by
// rasterize()). OG-284b: RetailApplication owns the screen (RetailApplication::loadingScreen) next to the
// ASprite statics it paints under (RetailSpriteGlobals, retail_sprite_globals.h), and vulkan.cpp presents a
// completed list on the frame whose StateMachine::draw ran GSLoading::draw.

#include "retail_hud.h"
#include "retail_sprite.h"
#include "retail_sprite_globals.h"
#include "retail_state_machine.h"
#include "texture.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class FileSystemBase;

// One GSLoading::draw 0x2e2d45.
struct RetailLoadingDrawList {
    bool begun = false;                         // driver beginScene2D (vt+0x28)
    bool ended = false;                         // driver endScene2D (vt+0x2c)
    // The ASprite::PaintFrame calls, in order, each with the ASprite::s_global_color / s_global_transform it
    // ran under (RetailHudCommand tinted / color, transformed / transform).
    RetailHudDrawList paints;
    std::vector<RetailSpriteImageDraw> images;  // their PaintModule draw2DImage calls, in order
    std::vector<std::size_t> imagePaints;       // images[i] is a module of paints[imagePaints[i]]
};

class RetailApplicationLoadingScreen final : public RetailLoadingScreen {
  public:
    // files: the application's FileSystemBase (Application::GetFileSystem, read by ASprite::ASprite(const char*)).
    // spriteGlobals: ASprite::s_global_color / s_global_transform (RetailApplication::spriteGlobals), read by
    // every PaintModule 0x349e15 of paintFrame.
    RetailApplicationLoadingScreen(FileSystemBase &files, const RetailSpriteGlobals &spriteGlobals);
    RetailApplicationLoadingScreen(const RetailApplicationLoadingScreen &) = delete;
    RetailApplicationLoadingScreen &operator=(const RetailApplicationLoadingScreen &) = delete;

    RetailLoadingBackground *background() override { return value.get(); }
    // GSLoading::ctor 0x2e2d22: m_background = new ASprite("./splash.bsprite"). ASprite::ASprite 0x349ac1 also
    // takes the video driver's texture "./splash.bmp" (then .png, .tga, .psd; loadRetailSpriteAtlas, the bitmap
    // alpha kept as for huds.bsprite). GSLoading::ctor only calls it while m_background is NULL: a second
    // call throws.
    RetailLoadingBackground &createBackground() override;
    void beginDraw() override; // driver beginScene2D: a new draw list (throws inside an open one)
    // ASprite::PaintFrame on m_background (throws outside beginDraw / endDraw or for another sprite). The command
    // records the spriteGlobals PaintModule reads: s_global_color (NULL outside the widgets' own draw2d) and
    // s_global_transform (Application::Init's (-0.375, -0.375, 0) translation until a TargetMarker::draw /
    // Wheel::draw2d restores the identity; retail_sprite_globals.h).
    void paintFrame(const RetailLoadingBackground &, std::int32_t frame, std::int32_t x, std::int32_t y,
                    std::int32_t flags) override;
    void endDraw() override; // driver endScene2D: the list becomes lastDraw() (throws without beginDraw)
    // The number of completed GSLoading::draw calls (endDraw): the renderer presents lastDraw() when a
    // StateMachine::draw changed it.
    std::uint64_t completedDraws() const { return drawCount; }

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
    // background's clip is the constructor's). So do a tinted paint (s_global_color set), a destination of
    // another size than its source, and any s_global_transform other than the identity, Application::Init's
    // (-0.375, -0.375, 0) translation included: the splash texture is a file texture, whose magnification filter
    // is GL_LINEAR (CCommonGLTexture(IReadFile*) 0x2cf66e..0x2cf682, updateParameters 0x2cea30, table
    // 0x412f6c), so the original's sub-pixel move blends neighbouring texels; paintRetailSpriteDraws copies texels
    // unfiltered. The bilinear quad path (CCommonGLDriver::draw2DImage 0x2c5a91 -> draw2DRectangle 0x2c77c5,
    // drawQuads 0x2c5b3c) and its 2D projection are not ported.
    void rasterize(Image &target) const;

  private:
    FileSystemBase &files;
    const RetailSpriteGlobals &globals;
    std::uint64_t drawCount = 0;
    std::unique_ptr<RetailLoadingBackground> value;
    std::optional<Image> texture;
    std::optional<RetailLoadingDrawList> open, last;
};
