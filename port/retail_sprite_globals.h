#pragma once

// OG-284b: ASprite's two paint statics, owned in one place.
//
//   ASprite::s_global_color      .bss 0x4bb778 (irr::video::SColor*, 4 bytes; GOT +0x44f0)
//   ASprite::s_global_transform  .bss 0x4bb734 (irr::core::matrix4, 0x44 bytes: M[16] and the
//                                definitelyIdentityMatrix byte at +0x40; GOT +0x2334)
//
// PaintModule 0x349e15 is their only reader (literals 0x34a008 / 0x34a00c): setTransform(1, s_global_transform)
// (driver vt+0x3c) before and draw2DImage(..., s_global_color, true) (vt+0xc4) for every module. The writers,
// from every GOT +0x2334 / +0x44f0 literal in libsanangeles.so (llvm-objdump --mcpu=arm1136jf-s; the decompiled
// sources agree):
//
//   s_global_transform
//     static initialiser 0x34a184 (via 0x34a21c)  new (&s_global_transform) matrix4: the identity
//     Application::Init 0x2d55c2..0x2d55f6         memcpy 0x41 bytes of a stack matrix4: the identity with
//                                                  M[12] = M[13] = -0.375f (literal 0x2d57dc = 0xbec00000),
//                                                  M[14] = 0 (0x2d57e0) and the +0x40 byte 0 (setTranslation)
//     TargetMarker::draw 0x32be75                  a rotation for its two paints, then matrix4() (identity)
//     Wheel::draw2d 0x32ccf5                       a rotation for its paint (flags & 2), then matrix4()
//   s_global_color
//     HudElement / HitWarning / AnalogStick / AnimatedButton / SlideControl draw2d set it to their colour array
//     around their paints and store NULL after them (0x3288a1, 0x328641, 0x326495, 0x327059, 0x32b42d).
//
// So s_global_color is NULL outside those widgets' own draw2d, and s_global_transform is Application::Init's
// (-0.375, -0.375, 0) translation from Init until the first TargetMarker::draw (enabled) or Wheel::draw2d
// (flags & 2) restores the identity. RetailApplication owns the instance (Application::Init's write); a
// component that paints an ASprite reads it from there (retail_loading_screen's GSLoading::draw).

#include "retail_integer.h"
#include "retail_sprite.h"
#include "texture.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

#include <emmintrin.h>

struct RetailSpriteGlobals {
    static constexpr std::array<float, 16> identity{1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1};

    // s_global_color: std::nullopt is NULL; otherwise the four SColor corners (ARGB) it points to.
    std::optional<std::array<std::uint32_t, 4>> color;
    // s_global_transform M[0..15] (column-major, irr::core::matrix4) and its +0x40 definitelyIdentityMatrix byte.
    // The default is the static initialiser's matrix4().
    std::array<float, 16> transform = identity;
    bool definitelyIdentity = true;

    // Application::Init 0x2d55c2..0x2d55f6: matrix4 m; m.setTranslation(vector3df(-0.375f, -0.375f, 0));
    // s_global_transform = m (memcpy 0x41 bytes from the stack matrix, +0x40 = 0).
    void applicationInit() {
        transform = identity;
        transform[12] = -0.375f;
        transform[13] = -0.375f;
        transform[14] = 0.0f;
        definitelyIdentity = false;
    }

    // OG-337: TargetMarker::draw 0x32be75 (enabled: 0x32c16e..0x32c18e) and Wheel::draw2d 0x32ccf5 (flags & 2:
    // 0x32ce92..0x32ceb6) end with s_global_transform = matrix4(): memset 0x40 of zero, the four diagonal 1.0f, the
    // +0x40 byte 1, memcpy 0x41 bytes (literals 0x32c1b0 / 0x32cee4 = GOT +0x2334). They are the only writers after
    // Application::Init, so once either has run, every later ASprite paint is untransformed.
    void restoreIdentity() {
        transform = identity;
        definitelyIdentity = true;
    }

    // The matrix's values are the identity (definitelyIdentityMatrix aside: Init's flag is 0 for any matrix).
    bool isIdentity() const { return transform == identity; }
};

// ---------------------------------------------------------------- OG-337: the driver's 2D quad path
//
// PaintModule 0x349e15's draw2DImage (driver vt+0xc4) is CCommonGLDriver::draw2DImage(texture, dest, source, clip,
// colors, useAlphaChannel) 0x2c5a91: set2DTexture(texture, true) (vt+0x4c: the 2D material is type 0x1a, 2D_ALPHA:
// glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA), texture env MODULATE; MATERIAL_RENDERERS.md), vt+0x50(1)
// (set2DUseVertexAlpha 0x2c6ac4, the same type 0x1a), then draw2DRectangle(dest, source, colors, or four 0xff SColor
// bytes when colors is NULL (0x2c5ad0..0x2c5af4), clip) 0x2c77c5 (vt+0xd8). draw2DRectangle reads the 2D material's
// texture (+0x4d8 vt+0x10, +8), its getSize (vt+8) and its +0x38 flags; u = i2f(source.x) * (1.0f / i2f(width)) and
// v likewise over the height, with no half-texel offset; +0x38 bit 9 (a render-target texture) takes v = 1 - v. A
// non-NULL clip goes through CNullDriver::clip 0x2c0a85 (retailDriverClip below), then drawQuads 0x2c5b3c stores four
// 24-byte vertices (x, y, 0, u, v, SColor) at driver +0x744 and draws the indices 0x410b18 {0, 1, 2, 2, 1, 3}. Verified
// by original execution (tests/retail_sprite_quad_original.inc, port/build/reviews/OG-337/og337_oracle.py).
//
// The 2D transforms: beginScene2D 0x2c9400 sets the view, world and texture matrices to the identity, then the
// projection buildProjectionMatrixOrtho(0.5, w - 0.5, h - 0.5, 0.5, -1, 1) 0x2c4641 over getCurrentRenderTargetSize
// 0x2c45f5 (the screen size). Screen pixel edges 0 and w therefore map to 0.5 and w - 0.5, a w / (w - 1) stretch.
// PaintModule's setTransform(1, s_global_transform) is the world matrix. applyMatricesChanges 0x2c81d4 loads that
// projection unrotated while CCommonGLDriver +0x4bc (setOrthoOrientation 0x2c460d) is 0; 1, 2 and 3 rotate it
// (0x2c8556..). The viewport is the render target (OnResize 0x2c51a4: glViewport(0, 0, w, h)).
//
// Texture sampling: a file texture (CTextureManager::loadTextureFromFile 0x2b7d30 -> createImageFromFile ->
// CCommonGLTexture(IImage*) 0x2cfcf4 for a BMP / PNG / TGA) keeps ITexture::ITexture 0x2b81ce..0x2b81de's
// parameters: min / mag filter index 1 and wrap S / T index 0, all dirty (+0x38 = 0xff). updateParameters 0x2ce9dc
// maps them through 0x412f6c {GL_NEAREST, GL_LINEAR, ...} and 0x412f84 {GL_REPEAT, GL_CLAMP_TO_EDGE, ...}, giving
// GL_LINEAR with GL_REPEAT. getImageData 0x2cee04 rescales a non-power-of-two image (copyToScaling) when the driver
// lacks feature 0x15; only power-of-two textures are rasterised here.
//
// The CPU model below follows the OpenGL ES 1.x rules for those states: a fragment for each pixel whose centre lies
// in the quad (half-open on its edges), attributes interpolated linearly (w = 1 under the orthographic projection),
// the GL_LINEAR 2 x 2 texel filter at (s * w - 0.5, t * h - 0.5) wrapped GL_REPEAT, MODULATE by the vertex colour,
// and SRC_ALPHA / ONE_MINUS_SRC_ALPHA blending of all four channels. The GPU's own sub-texel and blend precision is
// implementation-defined (OpenGL ES 1.1 sections 3.8.8 and 4.1.7). Here both are exact (double), rounded once per
// channel to the nearest 8-bit value. The device's texture colour format (getBestColorFormat 0x2ce030) and
// framebuffer depth are not modelled.

// OG-407: the texture matrix (setTransform(ETS_TEXTURE_0 + n) 0x2c7688, column-major irr::core::matrix4 M[0..15]) as
// CCommonGLDriver::applyMatricesChanges 0x2c81d4 loads it for a texture unit whose matrix is not definitely the identity
// (+0x40 clear) and whose texture is not a render target (+0x38 bit 9 clear): glLoadMatrixf (0x2c8506) of the 4 x 4
// {M0, M1, 0, 0, M4, M5, 0, 0, 0, 0, 1, 0, M8, M9, 0, 1} built at 0x2c84d4..0x2c8502 under glMatrixMode(GL_TEXTURE). So a
// texture coordinate (s, t) (r 0, q 1) is drawn at (M0 s + M4 t + M8, M1 s + M5 t + M9). It is applied in 2D too: the
// identity texture matrices of the batching flush (+0x4d4 set, 0x2c8336..) are not the 2D path's, and beginScene2D
// 0x2c9400 resets ETS_TEXTURE_0 and ETS_TEXTURE_1 to the identity (setTransform(3 / 4, identity), 0x2c949e / 0x2c94aa).
// T is float for a vertex attribute the caller computes in single precision, double for the CPU raster's fragments.
template <typename T>
inline std::array<T, 2> retailTextureMatrixCoordinates(const std::array<float, 16> &m, T s, T t) {
    return {T(m[0]) * s + T(m[4]) * t + T(m[8]), T(m[1]) * s + T(m[5]) * t + T(m[9])};
}

// One drawQuads 0x2c5b3c vertex (driver +0x744 + 24 * i).
struct RetailDriver2DVertex {
    float x, y, z, u, v;
    std::uint32_t color; // SColor: the four bytes memcpy'd from the colour array
};

// draw2DRectangle 0x2c77c5's texture coordinates (u1, v1, u2, v2) of source (texels) over a texture of textureWidth x
// textureHeight (getSize) whose +0x38 bit 9 is renderTargetFlip.
inline std::array<float, 4> retailDriver2DTextureRect(const std::array<std::int32_t, 4> &source,
                                                      std::int32_t textureWidth, std::int32_t textureHeight,
                                                      bool renderTargetFlip) {
    const float inverseWidth = 1.0f / static_cast<float>(textureWidth);   // 0x2c77fe..0x2c7806
    const float inverseHeight = 1.0f / static_cast<float>(textureHeight); // 0x2c780e..0x2c7816
    const float u1 = static_cast<float>(source[0]) * inverseWidth, u2 = static_cast<float>(source[2]) * inverseWidth;
    float v1 = static_cast<float>(source[1]) * inverseHeight, v2 = static_cast<float>(source[3]) * inverseHeight;
    if (renderTargetFlip) { // 0x2c78aa..0x2c78bc
        v1 = 1.0f - v1;
        v2 = 1.0f - v2;
    }
    return {u1, v1, u2, v2};
}

// OG-666: CNullDriver::clip(rect<s32> &dest, rect<f32> &uv, const rect<s32> &clip, SColor *colors) 0x2c0a85, whose one
// caller, draw2DRectangle 0x2c77c5 (0x2c7888), passes colors NULL (0x2c7886): the corner colours are not recomputed, the
// cut quad's corners keep the whole quad's. Returns false (nothing is drawn, 0x2c788e) when dest lies wholly beyond one
// edge of clip; touching edges pass (0x2c0aa4..0x2c0aca: ble / bge), leaving a quad without area. Otherwise the edges
// are cut in the order right, bottom, left, top. Each cut moves the texture edge by the cut's share of the extent dest
// still has (so left / top divide by the already cut width / height), in single precision, and stores the clip's edge:
// dest is never rounded. An edge of clip outside dest leaves dest's edge. An inverted clip (right < left or
// bottom < top) can leave an inverted dest, which is drawn between its edges (retailDriver2DDrawQuad); its texture edges
// are swapped with it, so each pixel keeps the texel of the uncut quad: the image is not mirrored.
// Verified by original execution (tests/retail_sprite_clip_original.inc, port/build/reviews/OG-666/og666_oracle.py).
inline bool retailDriverClip(std::array<std::int32_t, 4> &dest, std::array<float, 4> &uv,
                             const std::array<std::int32_t, 4> &clip) {
    if (dest[0] > clip[2] || dest[1] > clip[3] || dest[2] < clip[0] || dest[3] < clip[1])
        return false;
    const auto extent = [](std::int32_t to, std::int32_t from) {
        return static_cast<float>(retailSubtractInt32(to, from)); // subs, __aeabi_i2f
    };
    for (std::size_t axis = 0; axis < 2; ++axis) { // right 0x2c0acc..0x2c0b68, bottom 0x2c0b6a..0x2c0c06
        const auto low = axis, high = axis + 2;
        if (clip[high] >= dest[high])
            continue;
        const float share = extent(dest[high], clip[high]) / extent(dest[high], dest[low]);
        uv[high] = uv[high] + share * (uv[low] - uv[high]);
        dest[high] = clip[high];
    }
    for (std::size_t axis = 0; axis < 2; ++axis) { // left 0x2c0c08..0x2c0caa, top 0x2c0cac..0x2c0d4e
        const auto low = axis, high = axis + 2;
        if (clip[low] <= dest[low])
            continue;
        const float share = extent(clip[low], dest[low]) / extent(dest[high], dest[low]);
        uv[low] = uv[low] + share * (uv[high] - uv[low]);
        dest[low] = clip[low];
    }
    return true;
}

// drawQuads 0x2c5b3c's vertices for dest (x1, y1, x2, y2) and uv (u1, v1, u2, v2): 0 (x2, y2, u2, v2, colors[2]),
// 1 (x2, y1, u2, v1, colors[3]), 2 (x1, y2, u1, v2, colors[1]) and 3 (x1, y1, u1, v1, colors[0]).
inline std::array<RetailDriver2DVertex, 4> retailDriver2DQuad(const std::array<std::int32_t, 4> &dest,
                                                             const std::array<float, 4> &uv,
                                                             const std::array<std::uint32_t, 4> &colors) {
    const float u1 = uv[0], v1 = uv[1], u2 = uv[2], v2 = uv[3];
    const float x1 = static_cast<float>(dest[0]), y1 = static_cast<float>(dest[1]);
    const float x2 = static_cast<float>(dest[2]), y2 = static_cast<float>(dest[3]);
    return {{{x2, y2, 0.0f, u2, v2, colors[2]},
             {x2, y1, 0.0f, u2, v1, colors[3]},
             {x1, y2, 0.0f, u1, v2, colors[1]},
             {x1, y1, 0.0f, u1, v1, colors[0]}}};
}

// draw2DRectangle 0x2c77c5 with a NULL clip -> drawQuads 0x2c5b3c: the two above.
inline std::array<RetailDriver2DVertex, 4> retailDriver2DQuad(const std::array<std::int32_t, 4> &dest,
                                                             const std::array<std::int32_t, 4> &source,
                                                             std::int32_t textureWidth, std::int32_t textureHeight,
                                                             bool renderTargetFlip,
                                                             const std::array<std::uint32_t, 4> &colors) {
    return retailDriver2DQuad(
        dest, retailDriver2DTextureRect(source, textureWidth, textureHeight, renderTargetFlip), colors);
}

// beginScene2D 0x2c951a..0x2c9558: buildProjectionMatrixOrtho 0x2c4641(left 0.5, right i2f(width) - 0.5, bottom
// i2f(height) - 0.5, top 0.5, zNear -1, zFar 1) in single precision; definitelyIdentityMatrix 0.
inline std::array<float, 16> retailDriver2DProjection(std::int32_t width, std::int32_t height) {
    const float left = 0.5f, right = static_cast<float>(width) - 0.5f;
    const float bottom = static_cast<float>(height) - 0.5f, top = 0.5f, zNear = -1.0f, zFar = 1.0f;
    const float dx = right - left, dy = top - bottom;
    std::array<float, 16> m{};
    m[0] = 2.0f / dx;
    m[5] = 2.0f / dy;
    m[10] = 1.0f / (zFar - zNear);
    m[12] = -(left + right) / dx;
    m[13] = -(bottom + top) / dy;
    m[14] = zNear / (zNear - zFar);
    m[15] = 1.0f;
    return m;
}

// OG-361: the 2D material the quad is drawn with. draw2DImage 0x2c5a91 sets the texture with set2DTexture(texture,
// true) (vt+0x4c) and set2DUseVertexAlpha(true) (vt+0x50); draw2DRectangle(SColor, rect, clip) 0x2c47c9 sets
// set2DTexture(NULL, false) and set2DUseVertexAlpha(alpha != 0xff). Both setters (0x2c6b58 / 0x2c6ac4) store material
// type 0x1a (2D_ALPHA: glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA), texture env MODULATE) when either flag is
// set (+0x28 bit 12 the alpha channel, bit 11 the vertex alpha) and 0 (SOLID: no blending) otherwise.
//
// The vertex colour is drawQuads' SColor bytes as glColorPointer reads them (GL_UNSIGNED_BYTE, size 4, no swizzle:
// CCommonGLDriver::setupArrays 0x2c75f4): byte 0 is red, 1 green, 2 blue, 3 alpha. An SColor value 0xAARRGGBB
// therefore reaches the framebuffer with its BB byte as red and its RR byte as blue (the same literal-RGBA reading as
// the mesh primary colours, REMAINING_MATERIALS.md). Image::bgra channel c (0 blue .. 3 alpha) is SColor byte
// retailDriver2DColorByte[c].
inline constexpr std::array<unsigned, 4> retailDriver2DColorByte{2, 1, 0, 3};

// OG-740: `screen` is the driver's screen size, the size the projection is made from (569 x 320 at the default window).
// `target` is the surface: setViewPort 0x2c636d's glViewport covers all of it (854 x 480), so the original's 2D is drawn
// 1.5 times as large, at the surface's resolution and with GL_LINEAR texels. A zero screen is a target of the screen's
// own size.
struct RetailDriver2DScreen {
    std::int32_t width = 0, height = 0;
};

// OG-752: one drawQuads 0x2c5b3c call with the driver's state: what the session's renderer draws on the graphics device
// (session_ui_draws.h) and retailDriver2DRasterize on the CPU.
struct RetailDriver2DQuad {
    enum class Material { solid, alpha, additive }; // SOLID, 2D_ALPHA 0x1a, type 13 (GL_SRC_ALPHA, GL_ONE)
    const Image *texture = nullptr;                 // its pixels stay as they are until the frame has been drawn
    std::array<RetailDriver2DVertex, 4> corners{};  // retailDriver2DQuad's order
    Material material = Material::solid;
    std::array<float, 16> world = RetailSpriteGlobals::identity;
    std::array<float, 16> textureMatrix = RetailSpriteGlobals::identity;
    RetailDriver2DScreen screen;

    // A rectangle along the picture's rows in one colour. Which pixels it covers is computed (retailDriver2DCover), so a GPU
    // and the CPU reference agree on every one. The corners of any other quad go through the GPU's own rasteriser.
    bool wholePixels() const {
        return world[1] == 0.0f && world[4] == 0.0f && corners[0].color == corners[1].color &&
               corners[0].color == corners[2].color && corners[0].color == corners[3].color;
    }
};

// OG-752: by how many steps of 255 a GPU's picture may differ from the CPU reference at each pixel. Both store a byte after
// every draw and may round the same value to different sides: 1 step. The next draw keeps the share `kept` of what differed below
// it: nothing under an opaque draw, all of it under an additive one. A GPU may also round the source's colour and alpha to bytes
// before it blends them (a RTX 5070 does): half a step of the colour's share, 1 - kept, and half a step of what the alpha weighs.
// The test session_ui_renderer holds the device to it.
struct RetailRoundingSteps {
    static double blended(double kept) { return 1.0 - 0.5 * std::min(kept, 1.0); }
    std::vector<std::uint8_t> steps;
    void drawn(std::size_t pixel, double kept) {
        // The bytes of two values that differ by d differ by floor(d) + 1 at most.
        const double differ = steps[pixel] * kept + (kept > 0 ? blended(kept) : 1.0 / 16);
        steps[pixel] = static_cast<std::uint8_t>(std::min(255.0, differ + 1.0));
    }
};

// Where a quad lands on a picture of width x height pixels: the driver's projection and viewport over its world matrix.
struct RetailDriver2DMapping {
    double width, height;
    std::array<float, 16> projection;
    double a, b, c, d, moveX, moveY; // the world matrix's M0, M4, M1, M5, M12, M13
    double determinant;

    RetailDriver2DMapping(const RetailDriver2DQuad &quad, std::uint32_t pictureWidth, std::uint32_t pictureHeight)
        : width(pictureWidth), height(pictureHeight),
          projection(quad.screen.width && quad.screen.height
                         ? retailDriver2DProjection(quad.screen.width, quad.screen.height)
                         : retailDriver2DProjection(static_cast<std::int32_t>(pictureWidth),
                                                    static_cast<std::int32_t>(pictureHeight))),
          a(quad.world[0]), b(quad.world[4]), c(quad.world[1]), d(quad.world[5]), moveX(quad.world[12]),
          moveY(quad.world[13]), determinant(a * d - b * c) {}

    // Window coordinates of a quad corner (OpenGL's y points up: image row j's centre is height - (j + 0.5)).
    std::array<double, 2> window(double x, double y) const {
        const double wx = a * x + b * y + moveX, wy = c * x + d * y + moveY;
        return {(double(projection[0]) * wx + projection[12] + 1.0) * width / 2.0,
                (double(projection[5]) * wy + projection[13] + 1.0) * height / 2.0};
    }
    // A window coordinate's place on the screen before the world matrix's translation.
    double screenX(double windowX) const { return ((2.0 * windowX / width - 1.0) - projection[12]) / projection[0] - moveX; }
    double screenY(double windowY) const { return ((2.0 * windowY / height - 1.0) - projection[13]) / projection[5] - moveY; }
    // The quad's (dest) coordinates of a place of the picture, in pixels from its top left corner.
    std::array<double, 2> place(double x, double y) const {
        const double sx = screenX(x), sy = screenY(height - y);
        return {(d * sx - b * sy) / determinant, (a * sy - c * sx) / determinant};
    }
};

// The quad's four corners on the picture, in pixels from its top left corner.
inline std::array<std::array<double, 2>, 4> retailDriver2DWindowCorners(const RetailDriver2DQuad &quad, std::uint32_t width,
                                                                        std::uint32_t height) {
    const RetailDriver2DMapping map(quad, width, height);
    std::array<std::array<double, 2>, 4> out;
    for (std::size_t i = 0; i < 4; ++i) {
        const auto window = map.window(quad.corners[i].x, quad.corners[i].y);
        out[i] = {window[0], map.height - window[1]};
    }
    return out;
}

// The texture coordinates (before the texture matrix) at a place of the quad.
inline std::array<double, 2> retailDriver2DTexturePlace(const RetailDriver2DQuad &quad, double x, double y) {
    const double x1 = quad.corners[3].x, y1 = quad.corners[3].y, x2 = quad.corners[0].x, y2 = quad.corners[0].y;
    const double u1 = quad.corners[3].u, v1 = quad.corners[3].v, u2 = quad.corners[0].u, v2 = quad.corners[0].v;
    return {u1 + (x - x1) * (u2 - u1) / (x2 - x1), v1 + (y - y1) * (v2 - v1) / (y2 - y1)};
}

// The pixels (left, top, right, bottom; the last two excluded) whose centres a quad covers that the world matrix neither
// turns nor shears.
inline std::array<std::int64_t, 4> retailDriver2DCover(const RetailDriver2DQuad &quad, std::uint32_t width,
                                                       std::uint32_t height) {
    const RetailDriver2DMapping map(quad, width, height);
    const auto &q = quad.corners;
    const double left = std::min(q[3].x, q[0].x), right = std::max(q[3].x, q[0].x);
    const double top = std::min(q[3].y, q[0].y), bottom = std::max(q[3].y, q[0].y);
    const auto range = [](double from, double to, std::uint32_t limit, const auto &inside) {
        auto first = static_cast<std::int64_t>(std::clamp(std::floor(std::min(from, to)) - 1.0, 0.0, double(limit)));
        auto last = static_cast<std::int64_t>(std::clamp(std::ceil(std::max(from, to)) + 1.0, 0.0, double(limit)));
        while (first < last && !inside(first))
            ++first;
        while (last > first && !inside(last - 1))
            --last;
        return std::array<std::int64_t, 2>{first, last};
    };
    const auto from = map.window(left, top), to = map.window(right, bottom);
    const auto columns = range(from[0], to[0], width, [&](std::int64_t column) {
        const double x = (map.d * map.screenX(double(column) + 0.5)) / map.determinant;
        return x >= left && x < right;
    });
    const auto rows = range(map.height - from[1], map.height - to[1], height, [&](std::int64_t row) {
        const double y = (map.a * map.screenY(double(std::int64_t(height) - 1 - row) + 0.5)) / map.determinant;
        return y >= top && y < bottom;
    });
    return {columns[0], rows[0], columns[1], rows[1]};
}

inline void retailDriver2DRasterize(const RetailDriver2DQuad &quad, Image &target, RetailRoundingSteps *rounding = nullptr);

// Takes the quads that are drawn on the graphics device.
struct RetailDriver2DQuads {
    virtual void add(const RetailDriver2DQuad &quad) = 0;

  protected:
    ~RetailDriver2DQuads() = default;
};

// Where the driver's 2D draws go: the frame's list for the graphics device, or an Image that they are rasterised into at once
// (the tests, and the reference that the device's picture is compared with).
class RetailDriver2DTarget {
  public:
    RetailDriver2DTarget(Image &image) : image(&image) {}
    RetailDriver2DTarget(RetailDriver2DQuads &quads) : quads(&quads) {}
    bool valid() const {
        return quads || (image->width && image->height && std::uint64_t(image->width) * image->height == image->bgra.size());
    }
    void draw(const RetailDriver2DQuad &quad) const {
        if (quads)
            quads->add(quad);
        else
            retailDriver2DRasterize(quad, *image);
    }

  private:
    Image *image = nullptr;
    RetailDriver2DQuads *quads = nullptr;
};

// drawQuads 0x2c5b3c's quad (retailDriver2DQuad's vertex order) drawn into target under the world matrix and
// beginScene2D's projection, with the material above: a NULL texture takes the interpolated vertex colour as the
// fragment, a texture is sampled (GL_LINEAR, GL_REPEAT) and MODULATEd by it; blend is material 0x1a (SRC_ALPHA /
// ONE_MINUS_SRC_ALPHA on all four channels), else the fragment replaces the pixel (SOLID). The vertex colours are
// interpolated per triangle (the indices 0x410b18 {0, 1, 2, 2, 1, 3}: the split runs from vertex 1 (x2, y1) to vertex
// 2 (x1, y2)), GL_SMOOTH. `function` names the original draw in the refusals: an unset or rotated orientation, an
// invalid target, a world matrix with a perspective row (M3 / M7 / M15) or a depth that varies over the quad
// (M2 / M6). A quad with no area, one the world matrix collapses (zero determinant) or moves out of the depth range
// covers no pixel. OG-666: a quad with x2 < x1 or y2 < y1 (retailDriverClip with an inverted clip) covers the pixels
// between its edges: beginScene2D 0x2c9400 clears the 2D material's backface culling
// (SMaterial::setFlag(0x200, false), 0x2c94e8..0x2c94f0; the constructor's flags 0x387 leave frontface culling, 0x400,
// clear), so setBasicRenderStates 0x2c6661 disables GL_CULL_FACE (0x2c68ec); beginScene2D calls it with reset true
// (0x2c950c), so whatever a 3D draw left on. Its coordinates can be NaN or infinite (a
// cut of a side whose length was already cut to 0); that throws, as what the GPU samples there is undefined. OG-407:
// `textureMatrix` is the driver's ETS_TEXTURE_0 (retailTextureMatrixCoordinates): a fragment's interpolated (u, v) is
// mapped through it before the sample (the matrix is affine, so mapping the interpolated coordinate equals
// interpolating the mapped vertex coordinates); the identity leaves (u, v) as they are.
// OG-752: `material` may also be the retro effect's additive one, destination + source * source alpha
// (retail_retro_effect.h).
inline void retailDriver2DDrawQuad(const Image *texture, const std::array<RetailDriver2DVertex, 4> &quad,
                                   RetailDriver2DQuad::Material material, const std::array<float, 16> &world,
                                   const std::optional<std::int32_t> &orthoOrientation, RetailDriver2DTarget target,
                                   const char *function,
                                   const std::array<float, 16> &textureMatrix = RetailSpriteGlobals::identity,
                                   const RetailDriver2DScreen &screen = {}) {
    if (!orthoOrientation)
        throw std::logic_error("CCommonGLDriver::applyMatricesChanges 0x2c81d4: the driver's ortho orientation "
                               "(+0x4bc) before setOrthoOrientation 0x2c460d is not ported.");
    if (*orthoOrientation != 0)
        throw std::logic_error("CCommonGLDriver::applyMatricesChanges 0x2c8556: the rotated 2D projection of ortho "
                               "orientation " +
                               std::to_string(*orthoOrientation) + " is not ported.");
    if (!target.valid())
        throw std::logic_error(std::string(function) + ": invalid render target.");
    if (world[3] != 0.0f || world[7] != 0.0f || world[15] != 1.0f || world[2] != 0.0f || world[6] != 0.0f)
        throw std::logic_error(std::string(function) + ": a world matrix (setTransform(ETS_WORLD)) with a "
                                                       "perspective row or a depth varying over the quad is not "
                                                       "ported.");
    // z' = M14 (the vertices' z is 0); a projected depth M10 * z' + M14 outside [-1, 1] is clipped away. Neither depends on
    // the projection's size.
    const auto projection = retailDriver2DProjection(2, 2);
    const double depth = double(projection[10]) * world[14] + projection[14];
    if (depth < -1.0 || depth > 1.0)
        return;
    if (double(world[0]) * world[5] - double(world[4]) * world[1] == 0.0)
        return;
    if (quad[3].x == quad[0].x || quad[3].y == quad[0].y)
        return;
    if (!std::isfinite(quad[3].u) || !std::isfinite(quad[3].v) || !std::isfinite(quad[0].u) || !std::isfinite(quad[0].v))
        throw std::logic_error(std::string(function) + ": a texture coordinate that is not finite (CNullDriver::clip "
                                                       "0x2c0a85 divided by a zero extent) is not ported.");
    if (texture && (!texture->width || !texture->height ||
                    std::uint64_t(texture->width) * texture->height != texture->bgra.size()))
        throw std::logic_error(std::string(function) + ": an invalid texture.");
    target.draw({texture, quad, material, world, textureMatrix, screen});
}
inline void retailDriver2DDrawQuad(const Image *texture, const std::array<RetailDriver2DVertex, 4> &quad, bool blend,
                                   const std::array<float, 16> &world,
                                   const std::optional<std::int32_t> &orthoOrientation, RetailDriver2DTarget target,
                                   const char *function,
                                   const std::array<float, 16> &textureMatrix = RetailSpriteGlobals::identity,
                                   const RetailDriver2DScreen &screen = {}) {
    retailDriver2DDrawQuad(texture, quad, blend ? RetailDriver2DQuad::Material::alpha : RetailDriver2DQuad::Material::solid,
                           world, orthoOrientation, target, function, textureMatrix, screen);
}

// A quad that retailDriver2DDrawQuad passed on, on the CPU: the picture that the original's GL draws would leave, exact but
// for the last rounding of each channel (above). `rounding`, when it is given, has the picture's size and takes the draw in.
inline void retailDriver2DRasterize(const RetailDriver2DQuad &drawn, Image &target, RetailRoundingSteps *rounding) {
    if (drawn.material == RetailDriver2DQuad::Material::additive) {
        // Over a black, transparent screen SRC_ALPHA / ONE_MINUS_SRC_ALPHA leaves round(255 * source * source alpha), the
        // term GL_SRC_ALPHA adds. The destination is a whole number of 255ths, so adding it afterwards rounds once, like
        // the other 2D draws.
        Image added{target.width, target.height, std::vector<std::uint32_t>(target.bgra.size(), 0u)};
        auto term = drawn;
        term.material = RetailDriver2DQuad::Material::alpha;
        RetailRoundingSteps drawnHere;
        if (rounding)
            drawnHere.steps.resize(target.bgra.size());
        retailDriver2DRasterize(term, added, rounding ? &drawnHere : nullptr);
        for (std::size_t i = 0; i < target.bgra.size(); ++i) {
            if (rounding && drawnHere.steps[i])
                rounding->drawn(i, 1.0);
            const auto more = added.bgra[i], pixel = target.bgra[i];
            std::uint32_t sum = 0;
            for (unsigned shift = 0; shift < 32; shift += 8)
                sum |= std::min(255u, ((pixel >> shift) & 255u) + ((more >> shift) & 255u)) << shift;
            target.bgra[i] = sum;
        }
        return;
    }
    const auto *texture = drawn.texture;
    const auto &quad = drawn.corners;
    const bool blend = drawn.material == RetailDriver2DQuad::Material::alpha;
    const auto &textureMatrix = drawn.textureMatrix;
    const RetailDriver2DMapping map(drawn, target.width, target.height);
    const double a = map.a, b = map.b, c = map.c, d = map.d, determinant = map.determinant;
    const double x1 = quad[3].x, y1 = quad[3].y, x2 = quad[0].x, y2 = quad[0].y;
    const double u1 = quad[3].u, v1 = quad[3].v, u2 = quad[0].u, v2 = quad[0].v;
    const double left = std::min(x1, x2), right = std::max(x1, x2), top = std::min(y1, y2), bottom = std::max(y1, y2);
    // Corner colours, channel c of Image::bgra in [0, 1]: p00 (x1, y1) vertex 3, p10 (x2, y1) vertex 1, p01 (x1, y2)
    // vertex 2, p11 (x2, y2) vertex 0.
    const auto corner = [](std::uint32_t color) {
        std::array<double, 4> out{};
        for (unsigned channel = 0; channel < 4; ++channel)
            out[channel] = double((color >> (8 * retailDriver2DColorByte[channel])) & 255u) / 255.0;
        return out;
    };
    const auto p00 = corner(quad[3].color), p10 = corner(quad[1].color), p01 = corner(quad[2].color),
               p11 = corner(quad[0].color);
    const bool uniform = quad[0].color == quad[1].color && quad[0].color == quad[2].color &&
                         quad[0].color == quad[3].color;
    const double width = target.width, height = target.height;
    double minX = width, maxX = 0, minY = height, maxY = 0;
    for (const auto &point : {map.window(x1, y1), map.window(x2, y1), map.window(x1, y2), map.window(x2, y2)}) {
        minX = std::min(minX, point[0]);
        maxX = std::max(maxX, point[0]);
        minY = std::min(minY, point[1]);
        maxY = std::max(maxY, point[1]);
    }
    const auto columnFrom = static_cast<std::int64_t>(std::max(0.0, std::floor(minX - 0.5)));
    const auto columnTo = static_cast<std::int64_t>(std::min(width - 1.0, std::ceil(maxX)));
    const auto glRowFrom = static_cast<std::int64_t>(std::max(0.0, std::floor(minY - 0.5)));
    const auto glRowTo = static_cast<std::int64_t>(std::min(height - 1.0, std::ceil(maxY)));
    const bool textureTransformed = textureMatrix != RetailSpriteGlobals::identity;
    const auto textureWidth = texture ? static_cast<std::int64_t>(texture->width) : 0;
    const auto textureHeight = texture ? static_cast<std::int64_t>(texture->height) : 0;
    // OG-740: the picture may be the whole surface (854 x 480), so each step below does only the work a fragment needs. Every
    // value is the one the plain formula gives, bit for bit: a byte over 255 comes from a table, a coordinate that depends
    // on the column or the row alone is computed once, and rounding is std::lround's (half away from zero; no value is
    // below -0.5).
    static const auto unit = [] {
        std::array<double, 256> out{};
        for (std::size_t i = 0; i < out.size(); ++i)
            out[i] = double(i) / 255.0;
        return out;
    }();
    const auto rounded = [](double value) {
        const double scaled = value * 255.0;
        auto whole = static_cast<std::int32_t>(scaled);
        if (scaled - whole >= 0.5)
            ++whole;
        return static_cast<std::uint32_t>(std::clamp(whole, 0, 255));
    };
    // A fragment with this alpha goes over the pixel.
    const auto count = [&](const std::uint32_t &pixel, double alpha) {
        if (rounding)
            rounding->drawn(static_cast<std::size_t>(&pixel - target.bgra.data()), blend ? 1.0 - alpha : 0.0);
    };
    const auto write = [&](std::uint32_t &pixel, const std::array<double, 4> &fragment) {
        std::uint32_t written = 0;
        const double rest = 1.0 - fragment[3];
        count(pixel, fragment[3]);
        for (unsigned channel = 0; channel < 4; ++channel) {
            const double value = blend ? fragment[channel] * fragment[3] + unit[(pixel >> (8 * channel)) & 255u] * rest
                                       : fragment[channel];
            written |= rounded(value) << (8 * channel);
        }
        pixel = written;
    };
    // The two texels a GL_LINEAR sample takes along one axis (GL_REPEAT) and the weight of the second.
    struct Along {
        std::int64_t first = 0, second = 0;
        double weight = 0;
    };
    const auto along = [](double coordinate, std::int64_t size) {
        const double f = coordinate * double(size) - 0.5;
        auto index = static_cast<std::int64_t>(f); // std::floor
        if (double(index) > f)
            --index;
        const auto wrap = [size](std::int64_t i) {
            return size & (size - 1) ? ((i % size) + size) % size : i & (size - 1);
        };
        return Along{wrap(index), wrap(index + 1), f - double(index)};
    };
    const auto vertexColor = [&](double x, double y) {
        // Barycentric over the triangle {2, 1, 3} (s + t <= 1) or {0, 1, 2}.
        std::array<double, 4> color = p00;
        if (!uniform) {
            const double s = (x - x1) / (x2 - x1), t = (y - y1) / (y2 - y1);
            for (unsigned channel = 0; channel < 4; ++channel)
                color[channel] = s + t <= 1.0
                                     ? p00[channel] * (1.0 - s - t) + p10[channel] * s + p01[channel] * t
                                     : p11[channel] * (s + t - 1.0) + p10[channel] * (1.0 - t) + p01[channel] * (1.0 - s);
        }
        return color;
    };
    const auto shade = [&](std::uint32_t &pixel, double x, double y, const Along &s, const Along &t) {
        const auto *upper = texture->bgra.data() + t.first * textureWidth;
        const auto *lower = texture->bgra.data() + t.second * textureWidth;
        const std::uint32_t t00 = upper[s.first], t10 = upper[s.second], t01 = lower[s.first], t11 = lower[s.second];
        if (blend && !((t00 | t10 | t01 | t11) >> 24))
            return; // a fragment of alpha 0 leaves the pixel
        const auto color = vertexColor(x, y);
        const double alpha = s.weight, beta = t.weight;
        const __m128d w00 = _mm_set1_pd((1 - alpha) * (1 - beta)), w10 = _mm_set1_pd(alpha * (1 - beta)),
                      w01 = _mm_set1_pd((1 - alpha) * beta), w11 = _mm_set1_pd(alpha * beta);
        // B, G and R, A in [0, 1], two channels at a time (SSE2, the same double operations in the same order as `write`).
        const auto channels = [](std::uint32_t p, int first) {
            return _mm_set_pd(unit[(p >> (8 * first + 8)) & 255u], unit[(p >> (8 * first)) & 255u]);
        };
        const auto filtered = [&](int first) { // MODULATE: the filtered texel times the vertex colour.
            const auto sum = _mm_add_pd(_mm_add_pd(_mm_add_pd(_mm_mul_pd(w00, channels(t00, first)),
                                                             _mm_mul_pd(w10, channels(t10, first))),
                                                   _mm_mul_pd(w01, channels(t01, first))),
                                        _mm_mul_pd(w11, channels(t11, first)));
            return _mm_mul_pd(sum, _mm_loadu_pd(color.data() + first));
        };
        __m128d low = filtered(0), high = filtered(2);
        count(pixel, _mm_cvtsd_f64(_mm_unpackhi_pd(high, high)));
        if (blend) {
            const auto cover = _mm_unpackhi_pd(high, high), rest = _mm_sub_pd(_mm_set1_pd(1.0), cover);
            low = _mm_add_pd(_mm_mul_pd(low, cover), _mm_mul_pd(channels(pixel, 0), rest));
            high = _mm_add_pd(_mm_mul_pd(high, cover), _mm_mul_pd(channels(pixel, 2), rest));
        }
        const auto whole = [](__m128d value) { // `rounded` before its clamp
            const auto scaled = _mm_mul_pd(value, _mm_set1_pd(255.0));
            const auto cut = _mm_cvttpd_epi32(scaled);
            const auto up = _mm_cmpge_pd(_mm_sub_pd(scaled, _mm_cvtepi32_pd(cut)), _mm_set1_pd(0.5));
            return _mm_sub_epi32(cut, _mm_shuffle_epi32(_mm_castpd_si128(up), _MM_SHUFFLE(3, 3, 2, 0)));
        };
        const auto words = _mm_unpacklo_epi64(whole(low), whole(high));
        const auto bytes = _mm_packs_epi32(words, words); // saturates, as the clamp to 0..255 with the next line
        pixel = static_cast<std::uint32_t>(_mm_cvtsi128_si32(_mm_packus_epi16(bytes, bytes)));
    };
    // The fragment centre's place on the screen before the world matrix's translation, and the picture's row.
    const auto screenX = [&](std::int64_t column) { return map.screenX(double(column) + 0.5); };
    const auto screenY = [&](std::int64_t glRow) { return map.screenY(double(glRow) + 0.5); };
    const auto rowOf = [&](std::int64_t glRow) {
        return target.bgra.data() + static_cast<std::size_t>(std::int64_t(target.height) - 1 - glRow) * target.width;
    };
    const auto textureU = [&](double x) { return u1 + (x - x1) * (u2 - u1) / (x2 - x1); };
    const auto textureV = [&](double y) { return v1 + (y - y1) * (v2 - v1) / (y2 - y1); };
    if (columnTo < columnFrom)
        return;
    if (b != 0.0 || c != 0.0) {
        // The world matrix turns or shears the quad: every fragment has its own place in it.
        for (auto glRow = glRowFrom; glRow <= glRowTo; ++glRow) {
            const double sy = screenY(glRow);
            auto *row = rowOf(glRow);
            for (auto column = columnFrom; column <= columnTo; ++column) {
                const double sx = screenX(column);
                // The world matrix's inverse: the fragment centre in the quad's (dest) coordinates.
                const double x = (d * sx - b * sy) / determinant, y = (a * sy - c * sx) / determinant;
                if (!(x >= left && x < right && y >= top && y < bottom))
                    continue;
                if (!texture) {
                    write(row[column], vertexColor(x, y));
                    continue;
                }
                double u = textureU(x), v = textureV(y);
                if (textureTransformed) {
                    const auto mapped = retailTextureMatrixCoordinates(textureMatrix, u, v);
                    u = mapped[0];
                    v = mapped[1];
                }
                shade(row[column], x, y, along(u, textureWidth), along(v, textureHeight));
            }
        }
        return;
    }
    struct Column {
        std::int64_t index;
        double x, u;
        Along s;
    };
    std::vector<Column> columns;
    columns.reserve(static_cast<std::size_t>(columnTo - columnFrom + 1));
    for (auto column = columnFrom; column <= columnTo; ++column) {
        const double x = (d * screenX(column)) / determinant;
        if (!(x >= left && x < right))
            continue;
        const double u = texture ? textureU(x) : 0.0;
        columns.push_back({column, x, u, texture && !textureTransformed ? along(u, textureWidth) : Along{}});
    }
    // One colour over the whole quad: what it makes of each destination byte.
    std::array<std::array<std::uint32_t, 256>, 4> flat;
    if (!texture && uniform)
        for (unsigned channel = 0; channel < 4; ++channel)
            for (std::uint32_t byte = 0; byte < 256; ++byte)
                flat[channel][byte] =
                    rounded(blend ? p00[channel] * p00[3] + unit[byte] * (1.0 - p00[3]) : p00[channel]) << (8 * channel);
    for (auto glRow = glRowFrom; glRow <= glRowTo; ++glRow) {
        const double y = (a * screenY(glRow)) / determinant;
        if (!(y >= top && y < bottom))
            continue;
        auto *row = rowOf(glRow);
        if (!texture) {
            for (const auto &column : columns) {
                auto &pixel = row[column.index];
                if (uniform) {
                    count(pixel, p00[3]);
                    pixel = flat[0][pixel & 255u] | flat[1][(pixel >> 8) & 255u] | flat[2][(pixel >> 16) & 255u] |
                            flat[3][pixel >> 24];
                } else
                    write(pixel, vertexColor(column.x, y));
            }
            continue;
        }
        const double v = textureV(y);
        const auto t = textureTransformed ? Along{} : along(v, textureHeight);
        for (const auto &column : columns) {
            if (textureTransformed) {
                const auto mapped = retailTextureMatrixCoordinates(textureMatrix, column.u, v);
                shade(row[column.index], column.x, y, along(mapped[0], textureWidth), along(mapped[1], textureHeight));
            } else {
                shade(row[column.index], column.x, y, column.s, t);
            }
        }
    }
}

// PaintModule's draw2DImage(texture, image.dest, image.source, image.clip, colors, true) under the world matrix
// (s_global_transform), rasterised into target (the surface; `screen` as for retailDriver2DDrawQuad). colors is
// s_global_color: std::nullopt is NULL, which draw2DImage replaces with four 0xff SColor bytes (0x2c5ad0..0x2c5af4);
// otherwise the four corners (colors[0] at (x1, y1), [1] (x1, y2), [2] (x2, y2), [3] (x2, y1)) MODULATE the texture.
// OG-666: the quad is cut against image.clip (retailDriverClip) in the destination's coordinates, before the world
// matrix; a rejected one draws nothing. orthoOrientation is the driver's +0x4bc (RetailVideoDriverOrientation::ortho);
// only 0 is ported. Throws (not ported) for a texture whose sides are not powers of two and whatever
// retailDriver2DDrawQuad refuses. textureMatrix is the driver's ETS_TEXTURE_0 (OG-407).
inline void retailDriverDraw2DImage(const Image &texture, const RetailSpriteImageDraw &image,
                                    const std::array<float, 16> &world,
                                    const std::optional<std::int32_t> &orthoOrientation, RetailDriver2DTarget target,
                                    const std::optional<std::array<std::uint32_t, 4>> &colors = std::nullopt,
                                    const std::array<float, 16> &textureMatrix = RetailSpriteGlobals::identity,
                                    const RetailDriver2DScreen &screen = {}) {
    if (!orthoOrientation)
        throw std::logic_error("CCommonGLDriver::applyMatricesChanges 0x2c81d4: the driver's ortho orientation "
                               "(+0x4bc) before setOrthoOrientation 0x2c460d is not ported.");
    if (*orthoOrientation != 0)
        throw std::logic_error("CCommonGLDriver::applyMatricesChanges 0x2c8556: the rotated 2D projection of ortho "
                               "orientation " +
                               std::to_string(*orthoOrientation) + " is not ported.");
    const auto powerOfTwo = [](std::uint32_t n) { return n && !(n & (n - 1)); };
    if (!powerOfTwo(texture.width) || !powerOfTwo(texture.height) ||
        std::uint64_t(texture.width) * texture.height != texture.bgra.size())
        throw std::logic_error("CCommonGLTexture::getImageData 0x2cee04: a texture whose sides are not powers of two "
                               "(rescaled by copyToScaling without driver feature 0x15) is not ported.");
    auto dest = image.dest;
    auto uv = retailDriver2DTextureRect(image.source, static_cast<std::int32_t>(texture.width),
                                        static_cast<std::int32_t>(texture.height), false);
    if (!retailDriverClip(dest, uv, image.clip))
        return;
    const auto quad = retailDriver2DQuad(dest, uv,
                                         colors ? *colors
                                                : std::array<std::uint32_t, 4>{0xffffffffu, 0xffffffffu, 0xffffffffu,
                                                                               0xffffffffu});
    retailDriver2DDrawQuad(&texture, quad, true, world, orthoOrientation, target,
                           "CCommonGLDriver::draw2DImage 0x2c5a91", textureMatrix, screen);
}
