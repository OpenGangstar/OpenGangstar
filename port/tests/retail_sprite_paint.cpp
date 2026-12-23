// OG-311: ASprite::PaintFrame 0x34a0f1 / PaintFModule 0x34a015 / PaintModule 0x349e15 (retail_sprite.h:
// composeRetailSpriteFrame, retailSpritePaintFrameImages, paintRetailSpriteDraws).
//
//   retail_sprite_paint_test   paints a hand-built sprite and compares every draw2DImage call (dest, source,
//                              clip) with the original execution of port/build/reviews/OG-311/og311_oracle.py
//                              (retail_sprite_paint_original.inc): the OG-284a hand sprite (moved here from
//                              retail_loading_screen_test with its hand-written expectations) and modules /
//                              frames whose halfwords are 0x8000 or above, which the original sign-extends
//                              (module x / y lsls / asrs #16, width / height ldrsh, frame part count lsls /
//                              asrs #16). Also every explicit refusal of the paint. OG-666: the ASprite clip
//                              rectangle +0x24..+0x30 (retail_sprite_clip_original.inc, OG-666/og666_oracle.py).
#include "retail_sprite.h"

#include <array>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
struct Row {
    const char *section;
    const char *line;
};
const Row originalRows[] = {
#include "retail_sprite_paint_original.inc"
};

struct ClipRow {
    const char *section;
    const char *line;
};
// OG-666: the original clipped draws (port/build/reviews/OG-666/og666_oracle.py).
const ClipRow clipRows[] = {
#include "retail_sprite_clip_original.inc"
};

int checks = 0;

void require(bool value, const std::string &message) {
    if (!value)
        throw std::runtime_error(message);
    ++checks;
}

template <class F> std::string rejection(F &&f) {
    try {
        f();
    } catch (const std::exception &e) {
        return e.what();
    }
    return {};
}

void refuses(const std::string &what, const std::string &needle, const std::string &message) {
    require(!what.empty() && what.find(needle) != std::string::npos,
            message + " (got \"" + what + "\", expected to name " + needle + ")");
}

std::string join(const std::vector<std::string> &lines) {
    std::string text;
    for (const auto &line : lines)
        text += "\n    " + line;
    return text;
}

std::string rect(const std::array<std::int32_t, 4> &r) {
    return std::to_string(r[0]) + " " + std::to_string(r[1]) + " " + std::to_string(r[2]) + " " +
           std::to_string(r[3]);
}

// ---------------------------------------------------------------- the hand-built sprite
// Module 0 (2, 3, 10 x 5), module 1 (20, 4, 6 x 7); frame 0: module 0 at (1, 2), module 1 at (-3, 4) with
// its flag 1 (PaintModule flag 0x10); frame 1: frame 0 nested (flag 8) at (5, 6).
RetailSprite handSprite() {
    RetailSprite sprite;
    sprite.images = {{64, 64}};
    sprite.modules = {{0, 2, 3, 10, 5}, {0, 20, 4, 6, 7}};
    sprite.parts = {{0, 1, 2, 0, 0}, {1, -3, 4, 0, 1}, {0, 5, 6, 0, 8}};
    sprite.frames = {{0, 2, "A", {}}, {2, 1, "B", {}}};
    return sprite;
}

// The hand sprite plus, as og311_oracle.py builds it: module 2 (x 0x8000, y 0xfff0, 8 x 9), module 3
// (x 0x10, y 0x20, width 0xfffc, height 0x8000); frame 2 (C): module 2 at (7, -8), module 3 at (2, 3),
// module 2 at (1, 1) with flag 1; frame 3 (D) with the part count 0x8000 and frame 4 (E) with 0xffff.
RetailSprite signSprite() {
    auto sprite = handSprite();
    sprite.images = {{0x10000, 0x10000}};
    sprite.modules.push_back({0, 0x8000, 0xfff0, 8, 9});
    sprite.modules.push_back({0, 0x10, 0x20, 0xfffc, 0x8000});
    sprite.parts.push_back({2, 7, -8, 0, 0});
    sprite.parts.push_back({3, 2, 3, 0, 0});
    sprite.parts.push_back({2, 1, 1, 0, 1});
    sprite.frames.push_back({3, 3, "C", {}});
    sprite.frames.push_back({0, 0x8000, "D", {}});
    sprite.frames.push_back({0, 0xffff, "E", {}});
    return sprite;
}

RetailSpriteImageDraw image(std::uint16_t module, bool flipX, bool flipY, std::array<std::int32_t, 4> dest,
                            std::array<std::int32_t, 4> source) {
    RetailSpriteImageDraw out;
    out.module = module;
    out.flipX = flipX;
    out.flipY = flipY;
    out.dest = dest;
    out.source = source;
    out.clip = dest;
    return out;
}

void handPaintFrame() {
    const auto sprite = handSprite();
    using V = std::vector<RetailSpriteImageDraw>;
    // PaintFModule without frame flips: x + part x, y + part y; PaintModule: source (mx, my, mx + mw, my + mh),
    // swapped left / right by the part's flag 0x10; dest (x, y, x + mw, y + mh); clip = dest.
    require(retailSpritePaintFrameImages(sprite, 0, 100, 50, 0, false) ==
                V{image(0, false, false, {101, 52, 111, 57}, {2, 3, 12, 8}),
                  image(1, true, false, {97, 54, 103, 61}, {26, 4, 20, 11})},
            "PaintFrame(0, 100, 50, 0)");
    // ASprite +0x21 set: PaintModule adds (0xa5, -0x50) to each module position (dest and clip).
    require(retailSpritePaintFrameImages(sprite, 0, 100, 50, 0, true) ==
                V{image(0, false, false, {266, -28, 276, -23}, {2, 3, 12, 8}),
                  image(1, true, false, {262, -26, 268, -19}, {26, 4, 20, 11})},
            "PaintFrame(0, 100, 50, 0) with +0x21");
    // Frame flag 0x10: x - part x - module width (0x34a068..0x34a078), the part's flip XORed.
    require(retailSpritePaintFrameImages(sprite, 0, 100, 50, 0x10, false) ==
                V{image(0, true, false, {89, 52, 99, 57}, {12, 3, 2, 8}),
                  image(1, false, false, {97, 54, 103, 61}, {20, 4, 26, 11})},
            "PaintFrame(0, 100, 50, 0x10)");
    // Frame flag 0x20: y - part y - module height (0x34a05c..0x34a090).
    require(retailSpritePaintFrameImages(sprite, 0, 100, 50, 0x20, false) ==
                V{image(0, false, true, {101, 43, 111, 48}, {2, 8, 12, 3}),
                  image(1, true, true, {97, 39, 103, 46}, {26, 11, 20, 4})},
            "PaintFrame(0, 100, 50, 0x20)");
    // A nested frame (flag 8): PaintFModule calls PaintFrame at (x + part x, y + part y) (0x34a0ea).
    require(retailSpritePaintFrameImages(sprite, 1, 100, 50, 0, false) ==
                V{image(0, false, false, {106, 58, 116, 63}, {2, 3, 12, 8}),
                  image(1, true, false, {102, 60, 108, 67}, {26, 4, 20, 11})},
            "PaintFrame(1, 100, 50, 0)");
    refuses(rejection([&] { retailSpritePaintFrameImages(sprite, 2, 0, 0, 0, false); }), "0x34a0f1",
            "A frame past the table refuses");
    refuses(rejection([&] { retailSpritePaintFrameImages(sprite, -1, 0, 0, 0, false); }), "0x34a0f1",
            "A negative frame refuses");
    refuses(rejection([&] { retailSpritePaintFrameImages(sprite, 0, 0, 0, 0x40, false); }), "0x34a0f1",
            "PaintFrame flags beyond the flips refuse");
}

// Every og311_oracle.py case: PaintFrame(frame, x, y, flags) with ASprite +0x21 = unknown33.
void originalPaintFrame() {
    const auto sprite = signSprite();
    struct Case {
        std::int32_t frame, x, y, flags;
        bool unknown33;
    };
    const Case cases[] = {{0, 100, 50, 0, false},    {0, 100, 50, 0, true},     {0, 100, 50, 0x10, false},
                          {0, 100, 50, 0x20, false}, {1, 100, 50, 0, false},    {2, 100, 50, 0, false},
                          {2, 100, 50, 0x10, false}, {2, 100, 50, 0x20, false}, {2, 100, 50, 0x30, false},
                          {2, -40, 30, 0, true},     {3, 100, 50, 0, false},    {4, 100, 50, 0, false}};
    std::size_t rows = 0;
    for (const auto &c : cases) {
        const auto section = "frame " + std::to_string(c.frame) + " x " + std::to_string(c.x) + " y " +
                             std::to_string(c.y) + " flags " + std::to_string(c.flags) + " unknown33 " +
                             std::to_string(c.unknown33 ? 1 : 0);
        std::vector<std::string> expected, native;
        for (const auto &row : originalRows)
            if (section == row.section)
                expected.push_back(row.line);
        require(!expected.empty(), "No original rows for section \"" + section + "\".");
        for (const auto &draw : retailSpritePaintFrameImages(sprite, c.frame, c.x, c.y, c.flags, c.unknown33))
            native.push_back("draw2DImage dest " + rect(draw.dest) + " src " + rect(draw.source) + " clip " +
                             rect(draw.clip));
        if (native.empty())
            native.push_back("no draw2DImage");
        require(native == expected, "Section \"" + section + "\" differs from the original.\n  original:" +
                                        join(expected) + "\n  native:" + join(native));
        rows += expected.size();
    }
    require(rows == std::size(originalRows), "every original row is compared");
    // The sign-extension rows themselves: module 2's x 0x8000 / y 0xfff0 are source (-32768, -16), not
    // (32768, 65520); module 3's width 0xfffc / height 0x8000 are -4 / -32768 (dest |extent|, clip signed).
    const auto images = retailSpritePaintFrameImages(sprite, 2, 100, 50, 0, false);
    require(images.size() == 3 && images[0].source == std::array<std::int32_t, 4>{-32768, -16, -32760, -7},
            "PaintModule sign-extends module x / y >= 0x8000 (0x349f02..0x349f08)");
    require(images[1].dest == std::array<std::int32_t, 4>{102, 53, 106, 32821} &&
                images[1].clip == std::array<std::int32_t, 4>{102, 53, 98, -32715},
            "PaintModule's ldrsh width / height: dest |extent|, clip signed");
    // composeRetailSpriteFrame (the module placement every native raster uses) agrees: frame flag 2 subtracts
    // module 3's signed width (-4): 100 - 2 + 4.
    const auto draws = composeRetailSpriteFrame(sprite, 2, 100, 50, 1);
    require(draws.size() == 3 && draws[1].x == 102 && draws[1].y == 53,
            "PaintFModule subtracts the ldrsh module width under frame flag 0x10 (0x34a076)");
    require(composeRetailSpriteFrame(sprite, 3).empty() && composeRetailSpriteFrame(sprite, 4).empty(),
            "PaintFrame's sign-extended part count 0x8000 / 0xffff paints nothing (0x34a116..0x34a11a)");
}

// OG-666: the clip rectangle PaintModule 0x349e15 hands draw2DImage for an ASprite clip other than the constructor's.
void originalClip() {
    const auto sprite = signSprite();
    std::size_t rows = 0, compared = 0;
    for (const auto &row : clipRows)
        rows += std::string(row.section).rfind("paint ", 0) == 0;
    for (const std::array<std::int32_t, 4> &clip :
         {std::array<std::int32_t, 4>{3, 0, -1, -1}, {0, 2, -1, -1}, {0, 0, 4, 3}, {2, 1, 5, 4}, {5, 0, 2, -1},
          {-4, -4, 100, 100}, {0, 0, 0, 0}}) {
        struct Case {
            std::int32_t frame, flags;
            bool unknown33;
        };
        for (const auto &c : {Case{0, 0, false}, {0, 0x30, false}, {1, 0, true}, {2, 0, false}}) {
            const auto section = "paint " + std::to_string(c.frame) + " 100 50 " + std::to_string(c.flags) + " " +
                                 std::to_string(c.unknown33 ? 1 : 0) + " " + rect(clip);
            std::vector<std::string> expected, native;
            for (const auto &row : clipRows)
                if (section == row.section)
                    expected.push_back(row.line);
            for (const auto &draw : retailSpritePaintFrameImages(sprite, c.frame, 100, 50, c.flags, c.unknown33, clip))
                native.push_back("dest " + rect(draw.dest) + " src " + rect(draw.source) + " clip " + rect(draw.clip));
            require(!expected.empty() && native == expected,
                    "Section \"" + section + "\" differs from the original.\n  original:" + join(expected) +
                        "\n  native:" + join(native));
            compared += expected.size();
        }
    }
    require(rows == compared, "every original paint row is compared");
}

void refusals() {
    // A frame whose first part halfword is negative (ldrsh 0x34a02e) with a positive count: the original reads
    // before the part table.
    auto sprite = signSprite();
    sprite.frames.push_back({0x8000, 1, "F", {}});
    refuses(rejection([&] { composeRetailSpriteFrame(sprite, sprite.frames.size() - 1); }), "0x34a015",
            "a negative first part refuses");
    // paintRetailSpriteDraws (the native atlas copy of PaintModule's draw2DImage) does not rasterise a
    // sign-extended negative source rectangle.
    Image atlas{0x10000, 1, std::vector<std::uint32_t>(0x10000)};
    Image target{4, 4, std::vector<std::uint32_t>(16)};
    sprite.modules.push_back({0, 0x8000, 0, 4, 1});
    const auto module = static_cast<std::uint16_t>(sprite.modules.size() - 1);
    refuses(rejection([&] { paintRetailSpriteDraws(sprite, atlas, {{module, 0, 0, false, false}}, target); }),
            "0x349e15", "a module x of 0x8000 is not rasterised from atlas column 32768");
    sprite.modules.back() = {0, 0x10, 0, 4, 1};
    paintRetailSpriteDraws(sprite, atlas, {{module, 0, 0, false, false}}, target);
    require(target.bgra == std::vector<std::uint32_t>(16), "a module x below 0x8000 still rasterises (transparent atlas: no change)");
}
} // namespace

int main(int argc, char **) {
    try {
        if (argc != 1)
            throw std::invalid_argument("usage: retail_sprite_paint_test");
        handPaintFrame();
        originalPaintFrame();
        originalClip();
        refusals();
        std::cout << "retail_sprite_paint: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "retail_sprite_paint_test: " << e.what() << '\n';
        return 1;
    }
}
