// OG-361: IVideoDriver::draw2DRectangle(SColor, rect, clip) (vt+0xc8, CCommonGLDriver 0x2c47c9) and the driver's 2D
// state (retail_video_rect.h).
//   retail_video_rect   the corner colours, the material decision (set2DUseVertexAlpha) and the clip intersection
//                       against original execution (retail_video_rect_original.inc, port/build/reviews/OG-361/
//                       og361_oracle.py: 0x2c47c9 -> 0x2c77c5 -> drawQuads 0x2c5b3c under unicorn), then the
//                       rasterisation of solid / blended rectangles, tinted (s_global_color) quads and the world
//                       matrix the draws share. OG-407: Map::draw 0x328c49's setTransform(ETS_TEXTURE_0) and
//                       draw2DImage(texture, pos, source, NULL, colour, true) 0x2c470d over the texture matrix.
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
const std::int32_t orthoZero = 0;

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
            "Map::draw's image without its texture (Map +0 NULL) is refused naming the caller");
    command.op = RetailHudCommand::Op::external;
    require(rejection([&] { driver.execute(sprite, atlas, command, "external caller"); }).find("external caller") !=
                std::string::npos,
            "an external drawable is refused naming the caller");
    command.op = RetailHudCommand::Op::paintFrame;
    command.clip = {1, 1, 2, 2};
    require(rejection([&] { driver.execute(sprite, atlas, command, "clip caller"); }).find("clip rectangle") !=
                std::string::npos,
            "an ASprite clip rectangle is refused");
}
// OG-407: Map::draw 0x328c49's calls through the driver: setTransform(ETS_WORLD, identity), setTransform(ETS_TEXTURE_0,
// m), draw2DImage(Map +0, pos, source, NULL, 0xffffffff, true) 0x2c470d, setTransform(ETS_TEXTURE_0, identity).
void testMapDraw()
{
    // A 4 x 4 texture whose texels all differ (GL_LINEAR, GL_REPEAT), drawn into 8 x 8 screens.
    Image texture = screen(4, 4, 0);
    for (std::uint32_t t = 0; t < 4; ++t)
        for (std::uint32_t s = 0; s < 4; ++s)
            texture.bgra[t * 4 + s] = 0xff000000u | (s * 0x40u << 16) | (t * 0x40u << 8) | ((s + t) * 0x20u);
    const auto mapDraw = [&](const std::array<std::int32_t, 2> &pos, const std::array<std::int32_t, 4> &source,
                             const std::optional<std::array<float, 16>> &matrix) {
        RetailVideoDriver2D driver(orthoZero);
        Image frame = screen(8, 8, 0xff102030u);
        RetailSprite sprite;
        Image atlas = screen(1, 1, 0xffffffffu);
        driver.beginScene2D(frame);
        RetailHudCommand command;
        command.op = RetailHudCommand::Op::setTextureTransform;
        command.transformed = matrix.has_value();
        if (matrix) command.transform = *matrix;
        driver.execute(sprite, atlas, command, "Map::draw");
        require(driver.textureTransform() == matrix.value_or(RetailSpriteGlobals::identity),
                "setTransform(ETS_TEXTURE_0) stores the command's matrix (the identity when not transformed)");
        command = {};
        command.op = RetailHudCommand::Op::drawMapImage;
        command.x = pos[0];
        command.y = pos[1];
        command.clip = source;
        command.texture = 7;
        driver.execute(sprite, atlas, command, "Map::draw", &texture);
        return frame;
    };
    // The identity texture matrix: 0x2c470d's dest is (pos, pos + |source size|) and its quad is 0x2c5a91's
    // draw2DImage(dest, source, dest) with four 0xff SColor bytes (both reach draw2DRectangle 0x2c77c5 -> drawQuads
    // with material 0x1a).
    const auto plain = mapDraw({1, 2}, {1, 0, 3, 2}, std::nullopt);
    {
        RetailVideoDriver2D driver(orthoZero);
        Image frame = screen(8, 8, 0xff102030u);
        driver.beginScene2D(frame);
        RetailSpriteImageDraw image{};
        image.dest = {1, 2, 3, 4};
        image.source = {1, 0, 3, 2};
        image.clip = image.dest;
        driver.draw2DImage(texture, image, std::nullopt, "rect overload");
        require(frame.bgra == plain.bgra, "draw2DImage(pos) 0x2c470d draws draw2DImage(rect) 0x2c5a91's quad");
    }
    // A reversed source rectangle: 0x2c47ba / 0x2c47c2 negate the width and height, so the destination keeps its size
    // (pos, pos + |size|) and the source corners (u2 < u1) flip the image, as 0x2c5a91's quad over the same source.
    {
        const auto flipped = mapDraw({1, 2}, {3, 2, 1, 0}, std::nullopt);
        RetailVideoDriver2D driver(orthoZero);
        Image frame = screen(8, 8, 0xff102030u);
        driver.beginScene2D(frame);
        RetailSpriteImageDraw image{};
        image.dest = {1, 2, 3, 4};
        image.source = {3, 2, 1, 0};
        image.clip = image.dest;
        driver.draw2DImage(texture, image, std::nullopt, "rect overload");
        require(frame.bgra == flipped.bgra, "a reversed source draws the destination (pos, pos + |size|) flipped");
        require(flipped.bgra != plain.bgra, "the reversed source's image differs from the plain one");
    }
    // A texture translation (M8 = 1/4: one texel of 4) samples the source one texel to the right.
    auto shift = RetailSpriteGlobals::identity;
    shift[8] = 0.25f;
    const auto shifted = mapDraw({1, 2}, {0, 0, 2, 2}, shift);
    require(shifted.bgra == plain.bgra, "M8 translates s (the texture matrix's third column)");
    // Swapped axes (M1 = M4 = 1, M0 = M5 = 0): (s, t) samples (t, s), so a square source draws transposed. The 2D
    // projection's w / (w - 1) stretch moves fragment centres off the texel centres differently along x and y (window y
    // points up), so the transposed pixel matches within the bilinear filter's sub-texel difference.
    std::array<float, 16> swap{};
    swap[1] = swap[4] = swap[10] = swap[15] = 1.0f;
    const auto square = mapDraw({2, 2}, {0, 0, 4, 4}, std::nullopt);
    const auto transposed = mapDraw({2, 2}, {0, 0, 4, 4}, swap);
    const auto near = [](std::uint32_t a, std::uint32_t b) {
        for (unsigned channel = 0; channel < 4; ++channel) {
            const int x = int((a >> (8 * channel)) & 255u), y = int((b >> (8 * channel)) & 255u);
            if (x - y > 8 || y - x > 8) return false;
        }
        return true;
    };
    for (std::uint32_t y = 2; y < 6; ++y)
        for (std::uint32_t x = 2; x < 6; ++x)
            require(near(transposed.bgra[y * 8 + x], square.bgra[x * 8 + y]),
                    "M1 / M4 swap s and t at " + std::to_string(x) + ", " + std::to_string(y) + ": " +
                        hex(transposed.bgra[y * 8 + x]) + " against " + hex(square.bgra[x * 8 + y]));
    require(!near(square.bgra[2 * 8 + 5], square.bgra[5 * 8 + 2]), "the transposition test is not symmetric");
    // GL_REPEAT outside [0, 1): M9 = 1 (one whole texture) draws the same image.
    auto wrap = RetailSpriteGlobals::identity;
    wrap[9] = 1.0f;
    require(mapDraw({2, 2}, {0, 0, 4, 4}, wrap).bgra == square.bgra, "a whole-texture shift wraps (GL_REPEAT)");
    // The shared mapping (the switch-off minimap quad's single-precision vertices use it too).
    std::array<float, 16> m{};
    m[0] = 2.0f, m[1] = 3.0f, m[4] = 5.0f, m[5] = 7.0f, m[8] = 11.0f, m[9] = 13.0f;
    require(retailTextureMatrixCoordinates(m, 1.0f, 10.0f) == std::array<float, 2>{2.0f + 50.0f + 11.0f,
                                                                                    3.0f + 70.0f + 13.0f},
            "(s, t) maps to (M0 s + M4 t + M8, M1 s + M5 t + M9)");
    // beginScene2D resets ETS_TEXTURE_0 (0x2c949e), and textured draws after Map::draw's identity are untransformed.
    RetailVideoDriver2D driver(orthoZero);
    Image frame = screen(8, 8, 0);
    driver.setTextureTransform(swap);
    driver.beginScene2D(frame);
    require(driver.textureTransform() == RetailSpriteGlobals::identity, "beginScene2D resets ETS_TEXTURE_0");
    // A texture whose sides are not powers of two is refused (getImageData's rescale is not ported).
    Image odd = screen(3, 4, 0);
    RetailHudCommand command;
    command.op = RetailHudCommand::Op::drawMapImage;
    command.clip = {0, 0, 2, 2};
    RetailSprite sprite;
    require(rejection([&] { driver.execute(sprite, texture, command, "odd caller", &odd); }).find("odd caller") !=
                std::string::npos,
            "a non-power-of-two map texture is refused naming the caller");

    // OG-407 review: 0x2c470d's colour and material. The SColor's four bytes go to all four corners (0x2c4772..
    // 0x2c4798) and MODULATE the texture; set2DTexture(texture, useAlphaChannel) / set2DUseVertexAlpha(alpha != 0xff)
    // select material 0x1a (blended) when either is set, else SOLID. A texture with translucent texels tells them apart.
    Image translucent = texture;
    for (auto &texel : translucent.bgra) texel = (texel & 0x00ffffffu) | 0x60000000u;
    const auto overload = [&](std::uint32_t color, bool useAlpha) {
        RetailVideoDriver2D driver(orthoZero);
        Image frame = screen(8, 8, 0xff102030u);
        driver.beginScene2D(frame);
        driver.draw2DImage(translucent, {1, 2}, {0, 0, 4, 4}, color, useAlpha, "pos overload");
        return frame;
    };
    const auto reference = [&](std::uint32_t color, bool blend) {
        Image frame = screen(8, 8, 0xff102030u);
        retailDriver2DDrawQuad(&translucent,
                               retailDriver2DQuad({1, 2, 5, 6}, {0, 0, 4, 4}, 4, 4, false,
                                                  {color, color, color, color}),
                               blend, RetailSpriteGlobals::identity, orthoZero, frame, "reference");
        return frame;
    };
    require(reference(0xffffffffu, true).bgra != reference(0xffffffffu, false).bgra,
            "the translucent texture tells material 0x1a from SOLID");
    require(reference(0xff8040c0u, true).bgra != reference(0xffffffffu, true).bgra,
            "the colour tells a modulated draw from a white one");
    require(overload(0xffffffffu, true).bgra == reference(0xffffffffu, true).bgra,
            "useAlphaChannel draws with material 0x1a");
    require(overload(0xffffffffu, false).bgra == reference(0xffffffffu, false).bgra,
            "neither useAlphaChannel nor a translucent colour draws SOLID");
    require(overload(0x80ffffffu, false).bgra == reference(0x80ffffffu, true).bgra,
            "a translucent colour (alpha != 0xff) draws with material 0x1a");
    require(overload(0xff8040c0u, true).bgra == reference(0xff8040c0u, true).bgra,
            "the colour MODULATEs the texture in all four corners");
}
} // namespace

int main()
{
    try {
        testOriginal();
        testRectangles();
        testTint();
        testCommands();
        testMapDraw();
    } catch (const std::exception &e) {
        std::cerr << "retail_video_rect: " << e.what() << '\n';
        return 1;
    }
    std::cout << "retail_video_rect: " << checks << " checks passed\n";
    return 0;
}
