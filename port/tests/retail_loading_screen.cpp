// OG-284a: the application's GSLoading screen (retail_loading_screen.h).
//
//   retail_loading_screen_test                  checks ASprite::PaintFrame's module paint
//                                               (retailSpritePaintFrameImages) over a hand-built sprite
//                                               against the PaintFModule 0x34a015 / PaintModule 0x349e15
//                                               disassembly, and every explicit refusal of the screen.
//   retail_loading_screen_test --assets <dir>   also creates m_background over the retail ./splash.bsprite
//                                               and ./splash.bmp, runs RetailGSLoading::ctor / draw on it,
//                                               and compares each GSLoading::draw's driver calls with the
//                                               original execution of port/build/reviews/OG-284a/og284a_oracle.py
//                                               (retail_loading_screen_original.inc: GSLoading::draw 0x2e2d45
//                                               with the real PaintFrame / PaintFModule / PaintModule).
#include "retail_loading_screen.h"

#include "filesystem.h"

#include <algorithm>
#include <filesystem>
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
#include "retail_loading_screen_original.inc"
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

std::vector<std::string> original(const std::string &section) {
    std::vector<std::string> out;
    for (const auto &row : originalRows)
        if (section == row.section)
            out.push_back(row.line);
    require(!out.empty(), "No original rows for section \"" + section + "\".");
    return out;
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

// The driver calls of one GSLoading::draw, as the oracle records them: beginScene2D, per PaintModule
// setTransform(1, s_global_transform), draw2DImage(texture, dest, source, clip, s_global_color NULL, true),
// setTransform(0, IdentityMatrix), then endScene2D.
std::vector<std::string> driverCalls(const RetailLoadingDrawList &list) {
    std::vector<std::string> out;
    if (list.begun)
        out.push_back("beginScene2D");
    for (const auto &image : list.images) {
        out.push_back("setTransform 1 s_global_transform identity");
        out.push_back("draw2DImage texture dest " + rect(image.dest) + " src " + rect(image.source) + " clip " +
                      rect(image.clip) + " colors 0 alpha 1");
        out.push_back("setTransform 0 IdentityMatrix identity");
    }
    if (list.ended)
        out.push_back("endScene2D");
    return out;
}

void compare(const std::string &section, const std::vector<std::string> &native) {
    const auto expected = original(section);
    require(native == expected, "Section \"" + section + "\" differs from the original.\n  original:" +
                                    join(expected) + "\n  native:" + join(native));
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

void paintFrame() {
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

// GSLoading's callees besides the screen: MenuManager::setText is recorded (LoadingPaused / LoadingResumed).
struct Callees final : RetailGSLoadingHost {
    RetailApplicationLoadingScreen &s;
    std::vector<std::string> texts;
    explicit Callees(RetailApplicationLoadingScreen &screen) : s(screen) {}
    void disableTouchScreen() override {}
    void enableTouchScreen() override {}
    void clearTouchScreen() override {}
    void setText(std::int32_t slot, std::int32_t id) override {
        texts.push_back("setText(" + std::to_string(slot) + ", int " + std::to_string(id) + ")");
    }
    void setText(std::int32_t slot, const char *text) override {
        texts.push_back("setText(" + std::to_string(slot) + ", " + (text ? text : "NULL") + ")");
    }
    RetailLoadingScreen &screen() override { return s; }
    void setGameLoaded() override {}
    void loadingUpdate(RetailLoadingState &) override {
        throw std::logic_error("GSLoading::update is not run by this test");
    }
};

void refusals() {
    ResourceFileSystem empty(std::filesystem::temp_directory_path() / "og284a-missing-resources");
    RetailApplicationLoadingScreen screen(empty);
    require(screen.background() == nullptr, "m_background is NULL before GSLoading::ctor");
    refuses(rejection([&] { screen.lastDraw(); }), "0x2e2d45", "lastDraw before any GSLoading::draw refuses");
    refuses(rejection([&] { screen.atlas(); }), "0x2e2ce5", "atlas before m_background refuses");
    refuses(rejection([&] { screen.createBackground(); }), "./splash.bsprite", "a missing ./splash.bsprite refuses");
    require(screen.background() == nullptr, "a refused ASprite leaves m_background NULL");
    refuses(rejection([&] { screen.endDraw(); }), "vt+0x2c", "endScene2D without beginScene2D refuses");
    RetailLoadingBackground other;
    refuses(rejection([&] { screen.paintFrame(other, 0, 0, 0, 0); }), "0x34a0f1",
            "PaintFrame outside beginScene2D / endScene2D refuses");
    screen.beginDraw();
    refuses(rejection([&] { screen.beginDraw(); }), "vt+0x28", "a nested beginScene2D refuses");
    refuses(rejection([&] { screen.paintFrame(other, 0, 0, 0, 0); }), "0x4b6ee8",
            "PaintFrame of a sprite other than m_background refuses");
    screen.endDraw();
    const auto &list = screen.lastDraw();
    require(list.begun && list.ended && list.paints.empty() && list.images.empty(), "an empty draw list");
    // GSLoading::LoadingPaused 0x2e2bb4 over a NULL m_background: no delete, then setText(7, NULL).
    Callees menu(screen);
    screen.loadingPaused(menu);
    require(screen.background() == nullptr && menu.texts == std::vector<std::string>{"setText(7, NULL)"},
            "LoadingPaused over a NULL m_background");
    // LoadingResumed 0x2e2b70 without ./splash.bsprite refuses before its setText.
    menu.texts.clear();
    refuses(rejection([&] { screen.loadingResumed(menu); }), "./splash.bsprite", "LoadingResumed without the sprite");
    require(menu.texts.empty() && screen.background() == nullptr, "a refused LoadingResumed changes nothing");
}

// ---------------------------------------------------------------- the retail ./splash.bsprite
// GSLoading::draw's sequence (RetailGSLoading::draw, retail_state_machine_test) at a given percent word.
void drawAt(RetailApplicationLoadingScreen &screen, std::int32_t percent) {
    auto &background = *screen.background();
    screen.beginDraw();
    screen.paintFrame(background, 0, 0, 0, 0);
    screen.paintFrame(background, 1, 0, 0, 0);
    screen.paintFrame(background, RetailGSLoading::progressFrame(percent), 0, 0, 0);
    screen.endDraw();
}

void assets(const std::string &directory) {
    ResourceFileSystem files(directory);
    RetailApplicationLoadingScreen screen(files);
    Callees callees(screen);
    RetailLoadingState state;
    RetailGSLoading gsl(RetailGSLoadingOwners{state, callees});
    gsl.ctor(nullptr); // m_background = new ASprite("./splash.bsprite"); +0x21 = 0; +4 = +8 = 0
    auto *background = screen.background();
    require(background && !background->unknown33, "GSLoading::ctor created m_background and cleared +0x21");
    const auto &atlas = screen.atlas();
    require(atlas.width == 1024 && atlas.height == 512, "./splash.bmp is the 1024 x 512 texture");
    refuses(rejection([&] { screen.createBackground(); }), "0x2e2ce5", "a second ASprite(\"./splash.bsprite\") refuses");

    // RetailGSLoading::draw itself, at the percent word GSLoading::ctor leaves (0).
    gsl.draw(nullptr);
    compare("percent 0 unknown33 0", driverCalls(screen.lastDraw()));
    {
        const auto &paints = screen.lastDraw().paints;
        require(paints.size() == 3, "GSLoading::draw: three PaintFrame commands");
        const std::int32_t frames[] = {0, 1, 2};
        for (std::size_t i = 0; i < 3; ++i) {
            RetailHudCommand expected;
            expected.frame = frames[i];
            require(paints[i] == expected, "PaintFrame(" + std::to_string(frames[i]) + ", 0, 0, 0) untinted, "
                                                                                      "constructor clip, identity");
        }
    }
    for (const std::int32_t percent : {0, 1, 4, 5, 9, 10, 37, 50, 99, 100, 101}) {
        drawAt(screen, percent);
        compare("percent " + std::to_string(percent) + " unknown33 0", driverCalls(screen.lastDraw()));
    }
    background->unknown33 = true; // ASprite::ASprite's +0x21 = 1 (before GSLoading::ctor clears it)
    for (const std::int32_t percent : {0, 55}) {
        drawAt(screen, percent);
        compare("percent " + std::to_string(percent) + " unknown33 1", driverCalls(screen.lastDraw()));
    }
    background->unknown33 = false;

    // GSLoading::LoadingPaused / LoadingResumed: m_background deleted, then recreated with +0x21 = 0.
    callees.texts.clear();
    screen.loadingPaused(callees);
    require(screen.background() == nullptr && !rejection([&] { screen.atlas(); }).empty(),
            "LoadingPaused deletes m_background and its texture");
    {
        Image paused{568, 320, std::vector<std::uint32_t>(568u * 320u)};
        refuses(rejection([&] { screen.rasterize(paused); }), "0x2e2bb4",
                "rasterize after LoadingPaused deleted m_background refuses");
    }
    screen.loadingResumed(callees);
    background = screen.background();
    require(background && !background->unknown33 && screen.atlas().width == 1024,
            "LoadingResumed recreates m_background with +0x21 = 0");
    require(callees.texts == std::vector<std::string>{"setText(7, NULL)", "setText(7, int 20480)"},
            "LoadingPaused / LoadingResumed setText(7)");

    // The module paint rasterised: the full progress bar (percent 101) differs from the empty one
    // (percent 0) only inside frame 22's modules, and the background frame 0 covers 568 x 319.
    Image empty{568, 320, std::vector<std::uint32_t>(568u * 320u)};
    drawAt(screen, 0);
    screen.rasterize(empty);
    Image full{568, 320, std::vector<std::uint32_t>(568u * 320u)};
    drawAt(screen, 101);
    const auto progress = screen.lastDraw().images;
    screen.rasterize(full);
    std::size_t changed = 0, outside = 0;
    for (std::uint32_t y = 0; y < 320; ++y)
        for (std::uint32_t x = 0; x < 568; ++x) {
            const auto i = static_cast<std::size_t>(y) * 568 + x;
            if (empty.bgra[i] == full.bgra[i])
                continue;
            ++changed;
            const bool inside = std::any_of(progress.begin(), progress.end(), [&](const RetailSpriteImageDraw &d) {
                return &d - progress.data() >= 6 && std::int32_t(x) >= d.dest[0] && std::int32_t(x) < d.dest[2] &&
                       std::int32_t(y) >= d.dest[1] && std::int32_t(y) < d.dest[3];
            });
            outside += !inside;
        }
    require(changed > 0 && outside == 0, "the progress frame paints only inside its modules (" +
                                             std::to_string(changed) + " pixels changed, " +
                                             std::to_string(outside) + " outside)");
    std::size_t opaque = 0;
    for (std::uint32_t y = 0; y < 319; ++y)
        for (std::uint32_t x = 0; x < 568; ++x)
            opaque += (empty.bgra[static_cast<std::size_t>(y) * 568 + x] >> 24) == 255;
    require(opaque == 568u * 319u, "frame 0 covers the 568 x 319 screen opaquely (" + std::to_string(opaque) + ")");
    std::cout << "splash.bsprite: " << background->sprite.frames.size() << " frames; GSLoading::draw at percent 101 "
              << progress.size() << " draw2DImage calls, " << changed << " progress pixels\n";
}
} // namespace

int main(int argc, char **argv) {
    try {
        std::string directory;
        for (int i = 1; i < argc; ++i) {
            const std::string arg = argv[i];
            if (arg == "--assets" && i + 1 < argc)
                directory = argv[++i];
            else
                throw std::invalid_argument("usage: retail_loading_screen_test [--assets <dir>]");
        }
        paintFrame();
        refusals();
        if (!directory.empty())
            assets(directory);
        std::cout << "retail_loading_screen: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "retail_loading_screen_test: " << e.what() << '\n';
        return 1;
    }
}
