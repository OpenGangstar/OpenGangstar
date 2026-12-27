#pragma once

// OG-361: IVideoDriver::draw2DRectangle(SColor color, const rect<s32> &pos, const rect<s32> *clip) (vt+0xc8) and the
// driver's 2D state the overlays of Application::_Draw 0x2d4fe1 draw under, on the native paint path.
//
// The game's video driver is irr::video::COpenGLESDriver (vtable 0x4a5268); its vt+0xc8 is
// CCommonGLDriver::draw2DRectangle(SColor, rect, clip) 0x2c47c9, which overrides CNullDriver's 0x2bf6f1 (that one
// forwards to the four-colour vt+0xcc overload and is not reached on this driver). Evidence:
// llvm-objdump --mcpu=arm1136jf-s of libsanangeles.so (SHA256 b322b642...4386ea8a) and the Unicorn oracle
// port/build/reviews/OG-361/og361_oracle.py (tests/retail_video_rect_original.inc). The body, in order:
//   set2DTexture(NULL, false)                 vt+0x4c (0x2c47f8): the 2D material's texture is NULL, its alpha-channel
//                                             flag (+0x28 bit 12) clear
//   set2DUseVertexAlpha(alpha != 0xff)        vt+0x50 (0x2c47fe..0x2c480c: (alpha ^ 0xff) != 0); with the alpha
//                                             channel off, material type 0x1a (2D_ALPHA) when set, 0 (SOLID) when not
//   colors[4] = the SColor's four bytes       0x2c480e..0x2c4840, each corner the same byte for byte
//   draw2DRectangle(pos, rect(0, 0, 0, 0), colors, clip)  vt+0xd8 = 0x2c77c5, whose NULL-texture branch
//                                             (0x2c78c0..0x2c790e) intersects pos with a non-NULL clip
//                                             (rect::clipAgainst: LR = min, UL = max, then UL.y = min(UL.y, LR.y) and
//                                             UL.x = min(UL.x, LR.x)) and always calls drawQuads 0x2c5b3c with uv 0
// drawQuads' vertices (retailDriver2DQuad's order) are rasterised by retailDriver2DDrawQuad (retail_sprite_globals.h),
// the one 2D quad rasteriser, under the driver's current world matrix (setTransform(ETS_WORLD) persists: beginScene2D
// 0x2c9400 resets it to the identity and every ASprite::PaintModule 0x349e15 sets it to s_global_transform).

#include "retail_hud.h"
#include "retail_sprite.h"
#include "retail_sprite_globals.h"
#include "texture.h"

#include <array>
#include <cstdint>
#include <optional>

// The drawQuads 0x2c5b3c call of draw2DRectangle(SColor, rect, clip) 0x2c47c9: the destination after the clip and
// the 2D material it is drawn with.
struct RetailDriverColorRectangle {
    std::array<std::int32_t, 4> dest{}; // rect<s32> (UL.x, UL.y, LR.x, LR.y)
    std::uint32_t color = 0;            // the SColor, copied byte for byte into the four corners
    bool vertexAlpha = false;           // set2DUseVertexAlpha's argument: material 0x1a (blend) else 0 (SOLID)
};
bool operator==(const RetailDriverColorRectangle &, const RetailDriverColorRectangle &);

// 0x2c47c9 -> 0x2c77c5's NULL-texture branch over pos and clip (nullptr is NULL).
RetailDriverColorRectangle retailDriverColorRectangle(std::uint32_t color, const std::array<std::int32_t, 4> &pos,
                                                      const std::array<std::int32_t, 4> *clip);
// drawQuads 0x2c5b3c's four vertices for it: 0 (x2, y2), 1 (x2, y1), 2 (x1, y2), 3 (x1, y1), uv 0, the colour.
std::array<RetailDriver2DVertex, 4> retailDriverColorRectangleQuad(const RetailDriverColorRectangle &);

// The IVideoDriver 2D state between Application::_Draw's beginScene2D (vt+0x28) and endScene2D (vt+0x2c): the screen
// it draws into, the world matrix (setTransform(ETS_WORLD) vt+0x3c) and the ortho orientation (+0x4bc). Every 2D draw
// of the native overlays goes through one instance (application_world.cpp ApplicationWorld): the HUD drawables, the GS* states'
// draw2d (RetailApplicationGSMenus) and ScriptManager::draw (RetailWorldScriptManagerDraw). A draw outside
// beginScene2D / endScene2D throws std::logic_error naming its caller.
class RetailVideoDriver2D {
  public:
    explicit RetailVideoDriver2D(const std::int32_t &orthoOrientation) : ortho(orthoOrientation) {}
    RetailVideoDriver2D(const RetailVideoDriver2D &) = delete;
    RetailVideoDriver2D &operator=(const RetailVideoDriver2D &) = delete;

    // beginScene2D 0x2c9400: the view, world and texture matrices are the identity; the draws go into `frame`. OG-740:
    // `frame` is the surface the original's glViewport covers and `screen` the size of its projection (the device screen,
    // GetScreenDimensions); a zero screen is a frame of the screen's own size (RetailDriver2DScreen).
    void beginScene2D(RetailDriver2DTarget frame, const RetailDriver2DScreen &screen = {});
    // endScene2D: no further 2D draw until the next beginScene2D.
    void endScene2D() { target.reset(); }
    bool inScene2D() const { return target.has_value(); }
    const RetailDriver2DScreen &screenSize() const { return size; }

    // setTransform(ETS_WORLD, matrix) (vt+0x3c).
    void setWorldTransform(const std::array<float, 16> &matrix) { world = matrix; }
    const std::array<float, 16> &worldTransform() const { return world; }
    // OG-407: setTransform(ETS_TEXTURE_0, matrix) (vt+0x3c, CCommonGLDriver::setTransform 0x2c7688 state 3). Every
    // textured draw after it maps its texture coordinates through it (retailTextureMatrixCoordinates).
    void setTextureTransform(const std::array<float, 16> &matrix) { texture0 = matrix; }
    const std::array<float, 16> &textureTransform() const { return texture0; }

    // draw2DImage(texture, dest, source, clip, colors, true) 0x2c5a91 (vt+0xc4) under the current world matrix.
    // OG-666: image.clip cuts the quad as CNullDriver::clip 0x2c0a85 does (retailDriverClip).
    void draw2DImage(const Image &texture, const RetailSpriteImageDraw &image,
                     const std::optional<std::array<std::uint32_t, 4>> &colors, const char *caller);
    // OG-407: draw2DImage(texture, const position2d<s32> &pos, const rect<s32> &source, NULL clip, SColor color,
    // useAlphaChannel) (vt+0xbc), CCommonGLDriver::draw2DImage 0x2c470d, as Map::draw 0x328c49 calls it:
    //   set2DTexture(texture, useAlphaChannel)   vt+0x4c (0x2c473a)
    //   set2DUseVertexAlpha(alpha != 0xff)       vt+0x50 (0x2c473c..0x2c474c)
    //   dest = (pos.X, pos.Y, pos.X + |source width|, pos.Y + |source height|)  0x2c474e..0x2c4770, 0x2c47ba..0x2c47c4
    //   colors[4] = the colour's four bytes      0x2c4772..0x2c4798
    //   draw2DRectangle(dest, source, colors, NULL) vt+0xd8 = 0x2c77c5, whose texture branch with a NULL clip calls
    //                                            drawQuads 0x2c5b3c directly (0x2c787a..0x2c7898)
    // The material is 0x1a (2D_ALPHA, blended) when either flag is set, else SOLID (retail_sprite_globals.h). Only a
    // NULL clip is ported: every original caller passes one (Map::draw's 0x328d20 stores 0; OG-666 checked them all).
    // The texture is a file texture (+0x38 bit 9 clear). Draws
    // under the current world and texture matrices.
    void draw2DImage(const Image &texture, const std::array<std::int32_t, 2> &pos,
                     const std::array<std::int32_t, 4> &source, std::uint32_t color, bool useAlphaChannel,
                     const char *caller);
    // draw2DRectangle(SColor color, pos, clip) 0x2c47c9 (vt+0xc8) under the current world matrix. An
    // inverted pos covers the pixels between its edges: the 2D material does not cull (OG-666, retailDriver2DDrawQuad).
    void draw2DRectangle(std::uint32_t color, const std::array<std::int32_t, 4> &pos,
                         const std::array<std::int32_t, 4> *clip, const char *caller);

    // One RetailHudCommand over `sprite` and its texture `atlas`, as the original issues it:
    //   paintFrame           ASprite::PaintFrame 0x34a0f1: per PaintModule 0x349e15, setTransform(ETS_WORLD,
    //                        s_global_transform) then draw2DImage(..., s_global_color, true). OG-666: `clip` is the
    //                        ASprite clip rectangle (+0x24..+0x30) the paint runs under: Gauge::draw2d 0x327ff9's
    //                        (fillLeft, 0, fillRight, -1) for the bars' fill, else the constructor's (0, 0, -1, -1)
    //   resetWorldTransform  setTransform(ETS_WORLD, identity) (Ammo::draw2d, Cash::draw2d 0x327be9, Map::draw)
    //   drawRectangle        draw2DRectangle(color[0], rectangle, NULL) (Background::draw2d 0x327568)
    //   setTextureTransform  OG-407, Map::draw 0x328c49: setTransform(ETS_TEXTURE_0, transform, or the identity when
    //                        `transformed` is false)
    //   drawMapImage         OG-407, Map::draw: draw2DImage(Map +0, (x, y), clip, NULL, 0xffffffff, true) over
    //                        `mapTexture`, the image of the command's texture identity (nullptr: that identity is
    //                        NULL or no driver texture, which throws: the original's NULL texture is Map::Map's
    //                        setMap(1), not composed)
    // An external command throws naming `caller`.
    void execute(const RetailSprite &sprite, const Image &atlas, const RetailHudCommand &command, const char *caller,
                 const Image *mapTexture = nullptr);

  private:
    RetailDriver2DTarget screen(const char *caller);
    const std::int32_t &ortho; // the application driver's +0x4bc (RetailVideoDriverOrientation::ortho)
    std::optional<RetailDriver2DTarget> target;
    RetailDriver2DScreen size;
    std::array<float, 16> world = RetailSpriteGlobals::identity;
    std::array<float, 16> texture0 = RetailSpriteGlobals::identity; // ETS_TEXTURE_0 (OG-407)
};
