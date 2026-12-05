// OG-361: IVideoDriver::draw2DRectangle(SColor, rect, clip) (vt+0xc8, CCommonGLDriver 0x2c47c9) and the driver's 2D
// state (retail_video_rect.h).
//   retail_video_rect   the corner colours, the material decision (set2DUseVertexAlpha) and the clip intersection
//                       against original execution (retail_video_rect_original.inc, port/build/reviews/OG-361/
//                       og361_oracle.py: 0x2c47c9 -> 0x2c77c5 -> drawQuads 0x2c5b3c under unicorn), then the
//                       rasterisation of solid / blended rectangles, tinted (s_global_color) quads and the world
//                       matrix the draws share.
#include "retail_video_rect.h"

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <iostream>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct Row {
    const char *section;
    const char *line;
};
const Row originalRows[] = {
#include "retail_video_rect_original.inc"
};
const std::optional<std::int32_t> orthoZero{0};

int checks = 0;

void require(bool value, const std::string &message)
{
    if (!value)
        throw std::runtime_error(message);
    ++checks;
}

template <class F> std::string rejection(F &&f)
{
    try {
        f();
    } catch (const std::logic_error &e) {
        return e.what();
    }
    return {};
}

std::string hex(std::uint32_t value)
{
    char text[9];
    std::snprintf(text, sizeof text, "%08x", value);
    return text;
}

std::uint32_t bits(float value)
{
    std::uint32_t out;
    std::memcpy(&out, &value, sizeof out);
    return out;
}

std::string rect(const std::array<std::int32_t, 4> &r)
{
    return std::to_string(r[0]) + " " + std::to_string(r[1]) + " " + std::to_string(r[2]) + " " + std::to_string(r[3]);
}

std::vector<std::string> original(const std::string &section)
{
    std::vector<std::string> out;
    for (const auto &row : originalRows)
        if (section == row.section)
            out.push_back(row.line);
    require(!out.empty(), "No original rows for section \"" + section + "\".");
    return out;
}

// The endpoint rows the oracle records for one draw2DRectangle(SColor, rect, clip).
std::vector<std::string> nativeRows(std::uint32_t color, const std::array<std::int32_t, 4> &pos,
                                    const std::array<std::int32_t, 4> *clip)
{
    const auto rectangle = retailDriverColorRectangle(color, pos, clip);
    std::string vertices = "drawVertexPrimitiveList vertices 0 primitives 6";
    for (const auto &vertex : retailDriverColorRectangleQuad(rectangle))
        for (const std::uint32_t word :
             {bits(vertex.x), bits(vertex.y), bits(vertex.z), bits(vertex.u), bits(vertex.v), vertex.color})
            vertices += " " + hex(word);
    return {"set2DTexture 00000000 alpha 0", std::string("set2DUseVertexAlpha ") + (rectangle.vertexAlpha ? "1" : "0"),
            vertices};
}

void testOriginal()
{
    struct Case {
        std::uint32_t color;
        std::array<std::int32_t, 4> pos;
        std::optional<std::array<std::int32_t, 4>> clip;
    };
    const Case cases[] = {
        {0x80000000u, {0, 0, 568, 320}, std::nullopt},
        {0xff000000u, {0, 0, 480, 320}, std::nullopt},
        {0x00000000u, {0, 0, 800, 480}, std::nullopt},
        {0xff336699u, {10, 20, 42, 36}, std::nullopt},
        {0x7f123456u, {10, 20, 42, 36}, std::array<std::int32_t, 4>{0, 0, 30, 30}},
        {0xfe0000ffu, {10, 20, 42, 36}, std::array<std::int32_t, 4>{50, 50, 60, 60}},
        {0x01ffffffu, {10, 20, 42, 36}, std::array<std::int32_t, 4>{12, 22, 20, 30}},
        {0xc0102030u, {-5, -7, 27, 9}, std::array<std::int32_t, 4>{0, 0, 568, 320}},
        {0x40a0b0c0u, {42, 36, 10, 20}, std::nullopt},
        {0x40a0b0c0u, {42, 36, 10, 20}, std::array<std::int32_t, 4>{0, 0, 30, 30}},
        {0x80000000u, {0, 0, 10, 10}, std::array<std::int32_t, 4>{-20, -20, -10, -10}},
    };
    for (const auto &c : cases) {
        const std::string section = "rect color " + hex(c.color) + " pos " + rect(c.pos) + " clip " +
                                    (c.clip ? rect(*c.clip) : std::string("null"));
        const auto native = nativeRows(c.color, c.pos, c.clip ? &*c.clip : nullptr);
        const auto expected = original(section);
        require(native == expected, section + ": native rows differ from the original execution");
    }
}

Image screen(std::uint32_t width, std::uint32_t height, std::uint32_t fill)
{
    Image image{};
    image.width = width;
    image.height = height;
    image.bgra.assign(std::size_t(width) * height, fill);
    return image;
}

void testRectangles()
{
    RetailVideoDriver2D driver(orthoZero);
    Image frame = screen(8, 4, 0xff204060u);
    // Outside beginScene2D / endScene2D every draw refuses, naming the caller.
    require(rejection([&] { driver.draw2DRectangle(0x80000000u, {0, 0, 8, 4}, nullptr, "test caller"); })
                    .find("test caller") != std::string::npos,
            "a draw outside beginScene2D is refused");
    driver.beginScene2D(frame);
    // ScriptManager::drawFade with s_fadeIntensity 128: material 0x1a, every pixel blended with alpha 128 / 255.
    driver.draw2DRectangle(0x80000000u, {0, 0, 8, 4}, nullptr, "fade");
    for (const auto pixel : frame.bgra)
        require(pixel == 0xbf102030u, "a half fade blends black over every pixel (got " + hex(pixel) + ")");
    // Opaque: SOLID, the SColor bytes as literal RGBA (byte 0 red, byte 2 blue).
    frame = screen(4, 4, 0);
    driver.beginScene2D(frame);
    driver.draw2DRectangle(0xff336699u, {1, 1, 3, 3}, nullptr, "solid");
    for (std::uint32_t row = 0; row < 4; ++row)
        for (std::uint32_t column = 0; column < 4; ++column) {
            const bool inside = row >= 1 && row <= 2 && column >= 1 && column <= 2;
            const auto pixel = frame.bgra[row * 4 + column];
            require(pixel == (inside ? 0xff996633u : 0u), "solid rectangle pixel " + std::to_string(column) + ", " +
                                                              std::to_string(row) + " is " + hex(pixel));
        }
    // The clip keeps the right half only.
    frame = screen(4, 4, 0);
    driver.beginScene2D(frame);
    const std::array<std::int32_t, 4> clip{2, 0, 4, 4};
    driver.draw2DRectangle(0xff000000u | 0x0000ffu, {0, 0, 4, 4}, &clip, "clipped");
    for (std::uint32_t row = 0; row < 4; ++row)
        for (std::uint32_t column = 0; column < 4; ++column)
            require(frame.bgra[row * 4 + column] == (column >= 2 ? 0xffff0000u : 0u), "clipped rectangle pixel");
    // A clip beyond the rectangle collapses it: nothing is drawn.
    const std::array<std::int32_t, 4> away{10, 10, 20, 20};
    driver.draw2DRectangle(0xffffffffu, {0, 0, 4, 4}, &away, "collapsed");
    require(frame.bgra[0] == 0u, "a collapsed rectangle draws nothing");
    // An inverted rectangle (the culling of a reversed quad) is not ported.
    require(rejection([&] { driver.draw2DRectangle(0xff000000u, {3, 3, 1, 1}, nullptr, "inverted"); })
                    .find("0x2c47c9") != std::string::npos,
            "an inverted rectangle is refused");
    // The world matrix persists: a translation moves the rectangle by one pixel column.
    frame = screen(4, 4, 0);
    driver.beginScene2D(frame);
    auto translated = RetailSpriteGlobals::identity;
    translated[12] = 1.0f;
    driver.setWorldTransform(translated);
    driver.draw2DRectangle(0xff0000ffu, {0, 0, 1, 4}, nullptr, "translated");
    for (std::uint32_t row = 0; row < 4; ++row)
        for (std::uint32_t column = 0; column < 4; ++column)
            require(frame.bgra[row * 4 + column] == (column == 1 ? 0xffff0000u : 0u), "translated rectangle pixel");
    // beginScene2D restores the identity world matrix.
    driver.beginScene2D(frame);
    require(driver.worldTransform() == RetailSpriteGlobals::identity, "beginScene2D resets the world matrix");
    driver.endScene2D();
    require(!driver.inScene2D(), "endScene2D ends the 2D scene");
}

void testTint()
{
    RetailVideoDriver2D driver(orthoZero);
    Image texture = screen(1, 1, 0xffffffffu);
    RetailSpriteImageDraw image{};
    image.dest = {0, 0, 4, 4};
    image.source = {0, 0, 1, 1};
    image.clip = image.dest;
    // s_global_color 0x80ff0000 on all four corners: GL blue (SColor byte 2) 255, alpha 128, over opaque black.
    Image frame = screen(4, 4, 0xff000000u);
    driver.beginScene2D(frame);
    driver.draw2DImage(texture, image, std::array<std::uint32_t, 4>{0x80ff0000u, 0x80ff0000u, 0x80ff0000u, 0x80ff0000u},
                       "tint");
    for (const auto pixel : frame.bgra)
        require(pixel == 0xbf000080u, "a tinted paint modulates and blends (got " + hex(pixel) + ")");
    // Left corners (colors[0] (x1, y1), [1] (x1, y2)) red 0, right corners ([2] (x2, y2), [3] (x2, y1)) red 255: the
    // two triangles interpolate the same horizontal ramp, the pixel centres at s = 0.21875, 0.40625, 0.59375, 0.78125.
    frame = screen(4, 4, 0);
    driver.beginScene2D(frame);
    driver.draw2DImage(texture, image, std::array<std::uint32_t, 4>{0xff000000u, 0xff000000u, 0xff0000ffu, 0xff0000ffu},
                       "ramp");
    const std::uint32_t red[4] = {56, 104, 151, 199};
    for (std::uint32_t row = 0; row < 4; ++row)
        for (std::uint32_t column = 0; column < 4; ++column)
            require(frame.bgra[row * 4 + column] == (0xff000000u | (red[column] << 16)),
                    "gradient pixel " + std::to_string(column) + ", " + std::to_string(row) + " is " +
                        hex(frame.bgra[row * 4 + column]));
    // NULL s_global_color: four 0xff SColor bytes (the untinted paint is unchanged by the tint path).
    Image plain = screen(4, 4, 0);
    driver.beginScene2D(plain);
    driver.draw2DImage(texture, image, std::nullopt, "plain");
    for (const auto pixel : plain.bgra)
        require(pixel == 0xffffffffu, "an untinted paint of a white texel is white");
}

void testCommands()
{
    RetailVideoDriver2D driver(orthoZero);
    Image frame = screen(4, 4, 0xff808080u);
    RetailSprite sprite;
    Image atlas = screen(1, 1, 0xffffffffu);
    driver.beginScene2D(frame);
    auto rotated = RetailSpriteGlobals::identity;
    rotated[12] = 3.0f;
    driver.setWorldTransform(rotated);
    RetailHudCommand command;
    command.op = RetailHudCommand::Op::resetWorldTransform;
    driver.execute(sprite, atlas, command, "reset");
    require(driver.worldTransform() == RetailSpriteGlobals::identity, "setTransform(ETS_WORLD, identity)");
    // Background::draw2d's rectangle: draw2DRectangle(SColor 0xff000000, rectangle, NULL).
    command.op = RetailHudCommand::Op::drawRectangle;
    command.color = {0xff000000u, 0xff000000u, 0xff000000u, 0xff000000u};
    command.rectangle = {0, 0, 4, 4};
    driver.execute(sprite, atlas, command, "background");
    for (const auto pixel : frame.bgra)
        require(pixel == 0xff000000u, "Background::draw2d's opaque black rectangle");
    command.op = RetailHudCommand::Op::drawMapImage;
    require(rejection([&] { driver.execute(sprite, atlas, command, "map caller"); }).find("map caller") !=
                std::string::npos,
            "Map::draw's image is refused naming the caller");
    command.op = RetailHudCommand::Op::paintFrame;
    command.clip = {1, 1, 2, 2};
    require(rejection([&] { driver.execute(sprite, atlas, command, "clip caller"); }).find("clip rectangle") !=
                std::string::npos,
            "an ASprite clip rectangle is refused");
}
} // namespace

int main()
{
    try {
        testOriginal();
        testRectangles();
        testTint();
        testCommands();
    } catch (const std::exception &e) {
        std::cerr << "retail_video_rect: " << e.what() << '\n';
        return 1;
    }
    std::cout << "retail_video_rect: " << checks << " checks passed\n";
    return 0;
}
