#pragma once

// OG-695: RetroEffect (RetroEffect.cpp), CHudManager +0x84: the flickering full-screen film over the game while the
// Player's context is 1 (the prison). CHudManager::retroEffect 0x3235fc shows and hides its HudElement (RetailHud
// retroEffectElement); this file is the rest of the class.
//
// Evidence: llvm-objdump --mcpu=arm1136jf-s of libsanangeles.so (SHA256 b322b642...4386ea8a) and the unicorn oracle
// port/build/reviews/OG-695/arm/og695_oracle.py (tests/retail_retro_effect_original.inc), which runs the original
// constructor, draw2d and the driver's 2D setters under it. In order:
//
//   RetroEffect::RetroEffect 0x32aa98  HudElement(NULL, 0, true); +0x38 = driver->getTexture("./effect.tga") (vt+0x54);
//                                      SMaterial +0x3c: type 13, texture 0 = +0x38, flags 0x1000 on and 0x80, 0x100, 2,
//                                      0x200 off
//   RetroEffect::~RetroEffect 0x32ab68 driver->removeTexture(+0x38) (vt+0x7c)
//   RetroEffect::draw2d 0x32abe8       (0x32abd4 is its thunk for the IDrawable base at +4)
//     widget = MenuManager +0x1a8 > 29 ? +0x1a4[29] : NULL (widgetRetroEffect, menu_runtime_fx.h)
//     hidden:  if (widget->IsVisible()) widget->Hide(true)
//     visible: if (!widget->IsVisible()) widget->Show()
//              driver->set2DMaterial(+0x3c) (vt+0x48); getViewPort() (vt+0xa4), its result unused
//              x = lrand48() % 4 - 2, then y = lrand48() % 4 - 2
//              draw2DImage(+0x38, (x, y), rect(0, 0, 854, 480), NULL, SColor 0xffffffff, true) (vt+0xbc)
//              set2DMaterial(SMaterial()) (vt+0x48)
//
// The material decides the blending. set2DMaterial 0x2c8134 leaves a material without the flags 0x382 as it is, so type
// 13 becomes the current 2D material. draw2DImage 0x2c470c then calls set2DTexture 0x2c6b58 and set2DUseVertexAlpha
// 0x2c6ac4, which store type 0x1a (2D_ALPHA) only when the texture or one of the two alpha flags changes. Neither does:
// the texture is the material's, 0x1000 is the alpha channel flag and the colour is opaque. The quad is therefore drawn
// with type 13, TRANSPARENT_ADD_COLOR 0x2cbfc4: glBlendFunc(GL_SRC_ALPHA, GL_ONE) (literals 0x302, 1), MODULATE.
// The effect owns its texture: +0x38 is the only holder of ./effect.tga, so getTexture's findTexture and removeTexture
// come down to this object's lifetime. It is not loaded through RetailVideoDriverTextures, because that records the name
// in the load order that numbers the session's texture words (RetailTextureIdentities, HUD.md "OG-535"). Those numbers
// stand in for heap addresses, and no session material holds this texture. The HUD's atlas stays out in the same way.
//
// The quad is 854 x 480 units on every screen: the original has no other size here, and never scales it.

#include "retail_random_position.h"
#include "retail_sprite_globals.h"
#include "texture.h"

#include <array>
#include <cstdint>
#include <optional>

class FileSystemBase;
class RetailMenuFX;
class RetailVideoDriver2D;
class RetailHudElement;

// The words of an irr::video::SMaterial the driver's 2D setters read and write. The defaults are SMaterial() 0x20e7ec.
struct RetailDriver2DMaterial {
    std::int32_t type = 0;         // +0x4
    std::uint64_t texture = 0;     // +0x8, layer 0 (an identity; 0 is NULL)
    std::uint32_t flags = 0x387;   // +0x28

    // SMaterial::setFlag 0x20fb1c for the flags of +0x28 this file uses. Flag 4 also writes +0 and throws.
    void setFlag(std::uint32_t flag, bool value);
    // set2DMaterial 0x2c8134: what it makes of this material before it becomes the driver's current one.
    void normalise2D();
    // set2DTexture 0x2c6b58 / set2DUseVertexAlpha 0x2c6ac4 on the current material.
    void set2DTexture(std::uint64_t value, bool alphaChannel);
    void set2DUseVertexAlpha(bool value);
};
bool operator==(const RetailDriver2DMaterial &, const RetailDriver2DMaterial &);

// What draw2d calls, in the original's order.
struct RetailRetroEffectHost {
    virtual ~RetailRetroEffectHost() = default;
    virtual std::int32_t widgetCount() = 0;                      // MenuManager +0x1a8
    virtual bool widgetPresent(std::int32_t index) = 0;          // +0x1a4[index] is not NULL
    virtual bool widgetVisible(std::int32_t index) = 0;          // MenuWidget::IsVisible 0x2ebe34
    virtual void widgetShow(std::int32_t index) = 0;             // vt+4
    virtual void widgetHide(std::int32_t index, bool animate) = 0; // vt+8
    virtual std::int32_t lrand48() = 0;                          // the application's one stream
    // The quad draw2DImage 0x2c470c issues with `material` current: position, texels of the source, colour.
    virtual void drawImage(const RetailDriver2DMaterial &material, const std::array<std::int32_t, 2> &position,
                           const std::array<std::int32_t, 4> &source, std::uint32_t color) = 0;
};

class RetailRetroEffect {
  public:
    static constexpr const char *texturePath = "./effect.tga";
    static constexpr std::int32_t menuWidget = 29;

    static constexpr std::uint64_t textureIdentity = 1; // +0x38 when the file loaded

    // The constructor's texture and material. As getTexture 0x2b8665, a file that does not open or decode is NULL and
    // is reported on stderr.
    explicit RetailRetroEffect(FileSystemBase &files);
    RetailRetroEffect(const RetailRetroEffect &) = delete;
    RetailRetroEffect &operator=(const RetailRetroEffect &) = delete;

    const RetailDriver2DMaterial &material() const { return ownMaterial; }
    const Image *texture() const { return image ? &*image : nullptr; }

    // draw2d 0x32abe8 for the element CHudManager +0x84. A NULL widget throws: the original reads its +0x10.
    void draw2d(const RetailHudElement &element, RetailRetroEffectHost &host) const;
    // The same over the application's owners: `menus` the MenuManager's widgets, `driver` the 2D state between
    // beginScene2D and endScene2D, `ortho` its orientation (+0x4bc) and `frame` the screen it draws into.
    void draw2d(const RetailHudElement &element, RetailMenuFX &menus, RetailRandomPositionSource &random,
                const RetailVideoDriver2D &driver, std::int32_t ortho, RetailDriver2DTarget frame) const;

  private:
    std::optional<Image> image;
    RetailDriver2DMaterial ownMaterial;
};

// draw2DImage(texture, position, source, NULL, color, true) with a type 13 material, rasterised into `frame` under the
// driver's world and texture matrices: destination + source * source alpha on all four channels, clamped to 255. The
// coverage and the texel filter are retailDriver2DDrawQuad's (retail_sprite_globals.h).
void retailRetroEffectAddImage(const Image &texture, const std::array<std::int32_t, 2> &position,
                               const std::array<std::int32_t, 4> &source, std::uint32_t color,
                               const RetailVideoDriver2D &driver, std::int32_t ortho, RetailDriver2DTarget frame);
