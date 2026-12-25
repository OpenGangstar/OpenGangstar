// OG-328: startupLogoImages (startup_logo.h) over retailSpritePaintFrameImages (retail_sprite.h), clipped here to a screen.
//
//   startup_logo_test            a hand-built sprite: unflipped, flipX and flipY parts clipped at each screen
//                                edge, a part entirely off screen, and the refusal of a module whose sign-extended
//                                width is negative (PaintModule 0x349e15's clip rectangle then excludes the
//                                destination).
//   startup_logo_test --assets   the retail gameloft_logo_01.bsprite regions at eight screen sizes, equal to the
//                                regions of the clipping readStartupLogo did before OG-328 (its own unsigned module
//                                reads over composeRetailSpriteFrame), captured from that code. OG-337: the logo
//                                rasterised by rasterStartupLogo under the identity and under Application::Init's
//                                (-0.375, -0.375, 0) translation (the 2D quad path is checked bit for bit against
//                                original execution by retail_loading_screen), and its refusals.
#include "startup_logo.h"
#include "filesystem.h"
#include "retail_sprite.h"

#include "IFileStream.h"

#include <algorithm>
#include <array>
#include <filesystem>
#include <iostream>
#include <memory>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
int checks = 0;

void require(bool condition, const std::string& message)
{
    if (!condition) throw std::runtime_error(message);
    ++checks;
}

using Region = std::array<uint32_t, 8>;  // sourceX, sourceY, targetX, targetY, width, height, flipX, flipY

std::vector<Region> regions(const RetailSprite& sprite, uint32_t width, uint32_t height)
{
    std::vector<Region> out;
    for (const auto& image : startupLogoImages(sprite, width)) {
        const int x = image.dest[0], y = image.dest[1];
        const int left = std::max(0, x), top = std::max(0, y);
        const int right = std::min(int(width), image.dest[2]);
        const int bottom = std::min(int(height), image.dest[3]);
        // The source rectangle's flips swap its edges; its top-left corner is the smaller edge of each pair.
        const int sourceX = std::min(image.source[0], image.source[2]);
        const int sourceY = std::min(image.source[1], image.source[3]);
        if (left < right && top < bottom)
            out.push_back({uint32_t(sourceX + (image.flipX ? image.dest[2] - right : left - x)),
                           uint32_t(sourceY + (image.flipY ? image.dest[3] - bottom : top - y)), uint32_t(left), uint32_t(top),
                           uint32_t(right - left), uint32_t(bottom - top), uint32_t(image.flipX), uint32_t(image.flipY)});
    }
    return out;
}

void handSprite()
{
    RetailSprite sprite;
    sprite.images = {{256, 256}};
    // module 0 (10, 20) 30 x 40; module 1 (50, 60) 8 x 6; module 2 has a width of 0xfff0 (-16 sign-extended).
    sprite.modules = {{0, 10, 20, 30, 40}, {0, 50, 60, 8, 6}, {0, 0, 0, 0xfff0, 4}};
    // Frame 0 at (width / 3, 165) = (68, 165) on a 204 x 220 screen.
    sprite.parts = {{0, -5, 3, 0, 0},   // (63, 168) 30 x 40: whole
                    {1, 132, 0, 0, 1},  // flipX at (200, 165): 4 of 8 columns on screen, the source's right 4
                    {1, -72, 50, 0, 2}, // flipY at (-4, 215): 4 columns, 5 rows; the source's top 5 rows
                    {0, -200, 0, 0, 0}, // (-132, 165): entirely off screen
                    {2, 0, 0, 0, 0}};
    sprite.frames = {{0, 4, "logo", {}}, {4, 1, "negative", {}}};
    const auto got = regions(sprite, 204, 220);
    const std::vector<Region> expected = {
        {10, 20, 63, 168, 30, 40, 0, 0},
        {54, 60, 200, 165, 4, 6, 1, 0},
        {54, 61, 0, 215, 4, 5, 0, 1},
    };
    require(got == expected, "hand sprite regions");
    require(regions(sprite, 2, 2).empty(), "a 2 x 2 screen shows no part");
    RetailSprite negative = sprite;
    negative.frames = {{4, 1, "negative", {}}};
    bool refused = false;
    try {
        (void)regions(negative, 480, 320);
    } catch (const std::runtime_error& error) {
        refused = std::string(error.what()).find("0x349e15") != std::string::npos;
    }
    require(refused, "a negative module width is refused naming PaintModule 0x349e15");
    RetailSprite empty = sprite;
    empty.frames = {{0, 0, "empty", {}}};
    refused = false;
    try {
        (void)regions(empty, 480, 320);
    } catch (const std::runtime_error&) {
        refused = true;
    }
    require(refused, "an empty frame 0 is refused");
}

// readStartupLogo before OG-328 (composeRetailSpriteFrame with its own unsigned module clipping), run over the
// retail gameloft_logo_01.bsprite: screen width, height, then the region.
const std::vector<std::array<uint32_t, 10>> retailRegions = {
    {480, 320, 86, 1, 0, 108, 161, 134, 0, 0},     {480, 320, 7, 144, 159, 108, 240, 94, 0, 0},
    {800, 480, 1, 1, 21, 108, 246, 134, 0, 0},     {800, 480, 7, 144, 265, 108, 240, 94, 0, 0},
    {1024, 768, 1, 1, 96, 108, 246, 134, 0, 0},    {1024, 768, 7, 144, 340, 108, 240, 94, 0, 0},
    {1920, 1080, 1, 1, 395, 108, 246, 134, 0, 0},  {1920, 1080, 7, 144, 639, 108, 240, 94, 0, 0},
    {320, 200, 140, 1, 0, 108, 107, 92, 0, 0},     {320, 200, 7, 144, 105, 108, 215, 92, 0, 0},
    {200, 180, 180, 1, 0, 108, 67, 72, 0, 0},      {200, 180, 7, 144, 65, 108, 135, 72, 0, 0},
    {100, 170, 213, 1, 0, 108, 34, 62, 0, 0},      {100, 170, 7, 144, 32, 108, 68, 62, 0, 0},
};

void retailLogo(const std::filesystem::path& root)
{
    ResourceFileSystem files(root);
    const std::unique_ptr<IFileStream> file(files.openResource("gameloft_logo_01.bsprite"));
    if (!file) throw std::runtime_error("Missing gameloft_logo_01.bsprite");
    const auto sprite = readRetailSprite(*file);
    const uint32_t sizes[][2] = {{480, 320}, {800, 480}, {1024, 768}, {1920, 1080},
                                 {320, 200}, {200, 180}, {100, 170}, {3, 1}};
    for (const auto& size : sizes) {
        std::vector<Region> expected;
        for (const auto& row : retailRegions)
            if (row[0] == size[0] && row[1] == size[1])
                expected.push_back({row[2], row[3], row[4], row[5], row[6], row[7], row[8], row[9]});
        require(regions(sprite, size[0], size[1]) == expected,
                "retail logo regions at " + std::to_string(size[0]) + " x " + std::to_string(size[1]));
    }
}

// OG-337: Application::LogoDraw 0x2d4a6c's frame through the 2D quad path.
void retailRaster(const std::filesystem::path& root)
{
    ResourceFileSystem files(root);
    const auto logo = readStartupLogo(files, 480);
    require(!logo.images.empty(), "the logo frame issues draw2DImage calls");
    RetailSpriteGlobals identity;
    RetailSpriteGlobals init;
    init.applicationInit();
    const std::optional<int32_t> orthoZero{0};
    const auto plain = rasterStartupLogo(logo, 480, 320, identity, orthoZero);
    const auto moved = rasterStartupLogo(logo, 480, 320, init, orthoZero);
    require(plain.width == 480 && plain.height == 320 && moved.width == 480 && moved.height == 320, "logo frame size");
    size_t painted = 0, differing = 0;
    for (size_t i = 0; i < plain.bgra.size(); ++i) {
        if (plain.bgra[i] != 0xffffffffu) ++painted;
        if (plain.bgra[i] != moved.bgra[i]) ++differing;
    }
    // Outside every module the white clear (beginSpriteFrame(device, 255)) stays.
    require(plain.bgra.front() == 0xffffffffu && plain.bgra.back() == 0xffffffffu, "white clear outside the logo");
    require(painted > 0, "the logo paints over the white clear");
    require(differing > 0, "Init's -0.375 translation filters differently from the identity");
    std::cout << "Retail logo 480 x 320: " << painted << " painted pixels, " << differing
              << " differ under Init's translation.\n";
    const auto refuses = [&](const RetailSpriteGlobals& globals, const std::optional<int32_t>& orientation,
                             const char* address) {
        try {
            (void)rasterStartupLogo(logo, 480, 320, globals, orientation);
        } catch (const std::logic_error& error) {
            return std::string(error.what()).find(address) != std::string::npos;
        }
        return false;
    };
    RetailSpriteGlobals tinted = init;
    tinted.color = std::array<uint32_t, 4>{0x80ffffffu, 0x80ffffffu, 0x80ffffffu, 0x80ffffffu};
    require(refuses(tinted, orthoZero, "0x2d4a6c"), "a set s_global_color is refused");
    require(refuses(init, std::nullopt, "0x2c460d"), "an unknown ortho orientation is refused");
    require(refuses(init, std::optional<int32_t>{1}, "0x2c8556"), "a rotated ortho orientation is refused");
}
} // namespace

int wmain(int argc, wchar_t** argv)
{
    try {
        handSprite();
        std::cout << "Startup logo hand-sprite checks passed (" << checks << ").\n";
        std::filesystem::path assets;
        for (int i = 1; i + 1 < argc; ++i)
            if (std::wstring(argv[i]) == L"--assets") assets = argv[i + 1];
        if (!assets.empty()) {
            retailLogo(assets);
            retailRaster(assets);
            std::cout << "Retail startup logo regions match the pre-OG-328 clipping (" << checks << " total).\n";
        }
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
