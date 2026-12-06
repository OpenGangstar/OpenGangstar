#include "retail_video_rect.h"

#include <algorithm>
#include <stdexcept>
#include <string>

bool operator==(const RetailDriverColorRectangle &a, const RetailDriverColorRectangle &b)
{
    return a.dest == b.dest && a.color == b.color && a.vertexAlpha == b.vertexAlpha;
}

RetailDriverColorRectangle retailDriverColorRectangle(std::uint32_t color, const std::array<std::int32_t, 4> &pos,
                                                      const std::array<std::int32_t, 4> *clip)
{
    RetailDriverColorRectangle out;
    out.color = color;                         // 0x2c480e..0x2c4840: the four corners, byte for byte
    out.vertexAlpha = (color >> 24) != 0xffu;  // 0x2c47fe..0x2c480c: (alpha ^ 0xff) != 0
    out.dest = pos;                            // 0x2c78c0..0x2c78d0
    if (clip) {
        const auto &c = *clip;
        if (out.dest[2] > c[2]) out.dest[2] = c[2]; // 0x2c78d6 LR.x = min
        if (out.dest[3] > c[3]) out.dest[3] = c[3]; // 0x2c78e0 LR.y = min
        if (out.dest[0] < c[0]) out.dest[0] = c[0]; // 0x2c78ea UL.x = max
        if (out.dest[1] < c[1]) out.dest[1] = c[1]; // 0x2c78f4 UL.y = max
        if (out.dest[1] > out.dest[3]) out.dest[1] = out.dest[3]; // 0x2c78fc
        if (out.dest[0] > out.dest[2]) out.dest[0] = out.dest[2]; // 0x2c7906
    }
    return out;
}

std::array<RetailDriver2DVertex, 4> retailDriverColorRectangleQuad(const RetailDriverColorRectangle &rectangle)
{
    // drawQuads 0x2c5b3c: i2f of each edge, uv the literal 0 (0x2c792c), the colour memcpy'd per vertex.
    const float x1 = static_cast<float>(rectangle.dest[0]), y1 = static_cast<float>(rectangle.dest[1]);
    const float x2 = static_cast<float>(rectangle.dest[2]), y2 = static_cast<float>(rectangle.dest[3]);
    const std::uint32_t c = rectangle.color;
    return {{{x2, y2, 0.0f, 0.0f, 0.0f, c},
             {x2, y1, 0.0f, 0.0f, 0.0f, c},
             {x1, y2, 0.0f, 0.0f, 0.0f, c},
             {x1, y1, 0.0f, 0.0f, 0.0f, c}}};
}

// ---------------------------------------------------------------- RetailVideoDriver2D
void RetailVideoDriver2D::beginScene2D(Image &frame)
{
    target = &frame;
    world = RetailSpriteGlobals::identity; // beginScene2D 0x2c9400: setTransform(ETS_WORLD, identity)
    texture0 = RetailSpriteGlobals::identity; // 0x2c949e: setTransform(ETS_TEXTURE_0, identity)
}

Image &RetailVideoDriver2D::screen(const char *caller)
{
    if (!target)
        throw std::logic_error(std::string(caller) + ": a 2D draw outside Application::_Draw 0x2d4fe1's "
                                                     "beginScene2D (vt+0x28) / endScene2D (vt+0x2c).");
    return *target;
}

void RetailVideoDriver2D::draw2DImage(const Image &texture, const RetailSpriteImageDraw &image,
                                      const std::optional<std::array<std::uint32_t, 4>> &colors, const char *caller)
{
    retailDriverDraw2DImage(texture, image, world, ortho, screen(caller), colors, texture0);
}

void RetailVideoDriver2D::draw2DImage(const Image &texture, const std::array<std::int32_t, 2> &pos,
                                      const std::array<std::int32_t, 4> &source, std::uint32_t color,
                                      bool useAlphaChannel, const char *caller)
{
    auto &frame = screen(caller);
    const auto powerOfTwo = [](std::uint32_t n) { return n && !(n & (n - 1)); };
    if (!powerOfTwo(texture.width) || !powerOfTwo(texture.height) ||
        std::uint64_t(texture.width) * texture.height != texture.bgra.size())
        throw std::logic_error(std::string(caller) + ": CCommonGLTexture::getImageData 0x2cee04: a texture whose sides "
                                                     "are not powers of two (rescaled by copyToScaling without driver "
                                                     "feature 0x15) is not ported.");
    // 0x2c474e..0x2c4770: the source's width and height, negated when negative (0x2c47ba / 0x2c47c2).
    std::int32_t width = source[2] - source[0], height = source[3] - source[1];
    if (height < 0) height = -height;
    if (width < 0) width = -width;
    const std::array<std::int32_t, 4> dest{pos[0], pos[1], width + pos[0], height + pos[1]};
    // set2DTexture(texture, useAlphaChannel) and set2DUseVertexAlpha(alpha != 0xff): material 0x1a when either is set.
    const bool blend = useAlphaChannel || (color >> 24) != 0xffu;
    const std::array<std::uint32_t, 4> colors{color, color, color, color};
    retailDriver2DDrawQuad(&texture,
                           retailDriver2DQuad(dest, source, static_cast<std::int32_t>(texture.width),
                                              static_cast<std::int32_t>(texture.height), false, colors),
                           blend, world, ortho, frame, "CCommonGLDriver::draw2DImage 0x2c470d", texture0);
}

void RetailVideoDriver2D::draw2DRectangle(std::uint32_t color, const std::array<std::int32_t, 4> &pos,
                                          const std::array<std::int32_t, 4> *clip, const char *caller)
{
    auto &frame = screen(caller);
    const auto rectangle = retailDriverColorRectangle(color, pos, clip);
    if (rectangle.dest[0] > rectangle.dest[2] || rectangle.dest[1] > rectangle.dest[3])
        throw std::logic_error(std::string(caller) + ": CCommonGLDriver::draw2DRectangle 0x2c47c9 over the inverted "
                                                     "rectangle (" +
                               std::to_string(rectangle.dest[0]) + ", " + std::to_string(rectangle.dest[1]) + ", " +
                               std::to_string(rectangle.dest[2]) + ", " + std::to_string(rectangle.dest[3]) +
                               "): the 2D material's face culling over a reversed quad is not ported.");
    // set2DTexture(NULL, false), set2DUseVertexAlpha(alpha != 0xff): no texture, material 0x1a or SOLID.
    retailDriver2DDrawQuad(nullptr, retailDriverColorRectangleQuad(rectangle), rectangle.vertexAlpha, world, ortho,
                           frame, "CCommonGLDriver::draw2DRectangle 0x2c47c9");
}

void RetailVideoDriver2D::execute(const RetailSprite &sprite, const Image &atlas, const RetailHudCommand &command,
                                  const char *caller, const Image *mapTexture)
{
    using Op = RetailHudCommand::Op;
    switch (command.op) {
    case Op::paintFrame: {
        if (command.clip != std::array<std::int32_t, 4>{0, 0, -1, -1})
            throw std::logic_error(std::string(caller) + ": ASprite::PaintModule 0x349e15 with an ASprite clip "
                                                         "rectangle other than the constructor's is not rasterised.");
        const auto &transform = command.transformed ? command.transform : RetailSpriteGlobals::identity;
        std::optional<std::array<std::uint32_t, 4>> colors;
        if (command.tinted)
            colors = command.color;
        for (const auto &image :
             retailSpritePaintFrameImages(sprite, command.frame, command.x, command.y, command.flags, false)) {
            setWorldTransform(transform); // PaintModule: setTransform(ETS_WORLD, s_global_transform) (vt+0x3c)
            draw2DImage(atlas, image, colors, caller);
        }
        return;
    }
    case Op::resetWorldTransform:
        screen(caller);
        setWorldTransform(RetailSpriteGlobals::identity);
        return;
    case Op::drawRectangle:
        draw2DRectangle(command.color[0], command.rectangle, nullptr, caller);
        return;
    case Op::setTextureTransform:
        // Map::draw 0x328cf8 (transform) / 0x328d52 (a fresh matrix4: the identity).
        screen(caller);
        setTextureTransform(command.transformed ? command.transform : RetailSpriteGlobals::identity);
        return;
    case Op::drawMapImage:
        // Map::draw 0x328d06..0x328d2a: vt+0xbc(+0, &+0x14, &+0x1c, NULL, SColor 0xffffffff, true).
        if (!mapTexture)
            throw std::logic_error(std::string(caller) + ": Map::draw 0x328c49's texture (Map +0, driver identity " +
                                   std::to_string(command.texture) +
                                   ") is NULL: Map::Map 0x328c15's setMap(1) is not composed before the first "
                                   "Map::setMap.");
        draw2DImage(*mapTexture, {command.x, command.y}, command.clip, 0xffffffffu, true, caller);
        return;
    case Op::external:
        break;
    }
    throw std::logic_error(std::string(caller) + ": a HUD draw other than ASprite::PaintFrame 0x34a0f1, "
                                                 "setTransform(ETS_WORLD / ETS_TEXTURE_0), draw2DRectangle or Map::draw "
                                                 "0x328c49's image (an external drawable) is not rasterised.");
}
