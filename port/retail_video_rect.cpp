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
    retailDriverDraw2DImage(texture, image, world, ortho, screen(caller), colors);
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
                                  const char *caller)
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
    case Op::external:
    case Op::setTextureTransform:
    case Op::drawMapImage:
        break;
    }
    throw std::logic_error(std::string(caller) + ": a HUD draw other than ASprite::PaintFrame 0x34a0f1, "
                                                 "setTransform(ETS_WORLD, identity) or draw2DRectangle (Map::draw "
                                                 "0x328c49's texture transform / image, an external drawable) is "
                                                 "not rasterised.");
}
