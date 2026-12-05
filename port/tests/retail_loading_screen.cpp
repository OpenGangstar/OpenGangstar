// OG-284a: the application's GSLoading screen (retail_loading_screen.h).
//
//   retail_loading_screen_test                  checks every explicit refusal of the screen (OG-311: the
//                                               hand-built sprite rows of ASprite::PaintFrame's module paint,
//                                               retailSpritePaintFrameImages, moved to retail_sprite_paint_test
//                                               with the function, retail_sprite.h).
//   retail_loading_screen_test --assets <dir>   also creates m_background over the retail ./splash.bsprite
//                                               and ./splash.bmp, runs RetailGSLoading::ctor / draw on it,
//                                               and compares each GSLoading::draw's driver calls with the
//                                               original execution of port/build/reviews/OG-284a/og284a_oracle.py
//                                               (retail_loading_screen_original.inc: GSLoading::draw 0x2e2d45
//                                               with the real PaintFrame / PaintFModule / PaintModule).
//                                               OG-284b: also the production owner, RetailApplication: its
//                                               ASprite::s_global_transform after Application::Init and its
//                                               loadingScreen()'s GSLoading::draw under it, against the original
//                                               execution of port/build/reviews/OG-284b/og284b_oracle.py
//                                               (retail_loading_screen_init_original.inc).
#include "retail_loading_screen.h"

#include "filesystem.h"
#include "retail_application.h"
#include "win32_touch.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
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
#include "retail_loading_screen_init_original.inc"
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

// The 16 words of an irr::core::matrix4 as the OG-284b oracle prints them (%08x per float).
std::string words(const std::array<float, 16> &m) {
    std::string text;
    for (const float f : m) {
        std::uint32_t bits;
        std::memcpy(&bits, &f, sizeof bits);
        char buffer[9];
        std::snprintf(buffer, sizeof buffer, "%08x", static_cast<unsigned>(bits));
        text += (text.empty() ? "" : " ") + std::string(buffer);
    }
    return text;
}

// driverCalls with the matrix setTransform(1, s_global_transform) passes: each image's PaintFrame command's
// transform (the identity when the command is not transformed).
std::vector<std::string> driverCallsWithMatrix(const RetailLoadingDrawList &list) {
    std::vector<std::string> out;
    require(list.imagePaints.size() == list.images.size(), "one PaintFrame index per draw2DImage");
    if (list.begun)
        out.push_back("beginScene2D");
    for (std::size_t i = 0; i < list.images.size(); ++i) {
        const auto &image = list.images[i];
        const auto &paint = list.paints.at(list.imagePaints[i]);
        require(!paint.tinted, "GSLoading::draw runs with ASprite::s_global_color NULL");
        out.push_back("setTransform 1 s_global_transform " +
                      words(paint.transformed ? paint.transform : RetailSpriteGlobals::identity));
        out.push_back("draw2DImage texture dest " + rect(image.dest) + " src " + rect(image.source) + " clip " +
                      rect(image.clip) + " colors 0 alpha 1");
        out.push_back("setTransform 0 IdentityMatrix " + words(RetailSpriteGlobals::identity));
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
    const RetailSpriteGlobals globals; // the static initialiser's state
    RetailApplicationLoadingScreen screen(empty, globals);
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
    // The OG-284a oracle ran with ASprite's statics as the static initialiser leaves them (no Application::Init).
    const RetailSpriteGlobals globals;
    RetailApplicationLoadingScreen screen(files, globals);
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
// ---------------------------------------------------------------- OG-284b: the application's screen
std::filesystem::path freshDirectory(const char *name) {
    auto path = std::filesystem::temp_directory_path() / name;
    std::filesystem::remove_all(path);
    std::filesystem::create_directories(path);
    return path;
}

std::string globalsRow(const char *label, const RetailSpriteGlobals &g) {
    return std::string(label) + " s_global_transform " + words(g.transform) + " flag " +
           (g.definitelyIdentity ? "1" : "0");
}

void application(const std::string &directory) {
    // ASprite's statics: the static initialiser 0x34a184, then Application::Init 0x2d55c2..0x2d55f6.
    const auto init = original("Application::Init");
    require(init.size() == 3, "three Application::Init rows");
    require(globalsRow("static initialiser", RetailSpriteGlobals{}) == init[0],
            "RetailSpriteGlobals{} is the static initialiser's matrix4()\n  original: " + init[0]);
    const auto saves = freshDirectory("og284b_retail_loading_screen_saves");
    {
        ResourceFileSystem files(directory, saves);
        Win32TouchInput touch(568, 320);
        RetailApplication app(RetailApplicationOwners{files, touch, RetailLanguage::english, {568, 320}});
        const auto &globals = app.spriteGlobals();
        require(globalsRow("Application::Init", globals) == init[1],
                "RetailApplication's s_global_transform is Application::Init's\n  original: " + init[1] +
                    "\n  native:   " + globalsRow("Application::Init", globals));
        require(!globals.color && init[2] == "s_global_color 0", "Application::Init leaves s_global_color NULL");

        // GSLoading on the application's own screen: GSLoading::ctor creates m_background, then GSLoading::draw
        // paints under Init's s_global_transform.
        auto &screen = app.loadingScreen();
        require(screen.background() == nullptr && screen.completedDraws() == 0,
                "the application's m_background is NULL before GSLoading::ctor");
        Callees callees(screen);
        RetailLoadingState state;
        RetailGSLoading gsl(RetailGSLoadingOwners{state, callees});
        gsl.ctor(nullptr);
        require(screen.background() != nullptr, "GSLoading::ctor created the application's m_background");
        gsl.draw(nullptr);
        require(screen.completedDraws() == 1, "one completed GSLoading::draw");
        compare("init percent 0 unknown33 0", driverCallsWithMatrix(screen.lastDraw()));
        for (const auto &paint : screen.lastDraw().paints)
            require(paint.transformed && !paint.tinted && paint.transform == globals.transform,
                    "each PaintFrame command carries Init's s_global_transform, untinted");
        for (const std::int32_t percent : {50, 101}) {
            drawAt(screen, percent);
            compare("init percent " + std::to_string(percent) + " unknown33 0",
                    driverCallsWithMatrix(screen.lastDraw()));
        }
        screen.background()->unknown33 = true;
        drawAt(screen, 55);
        compare("init percent 55 unknown33 1", driverCallsWithMatrix(screen.lastDraw()));
        screen.background()->unknown33 = false;
        require(screen.completedDraws() == 4, "four completed GSLoading::draw calls");

        // Under Init's (-0.375, -0.375) translation the original samples the file texture GL_LINEAR across a
        // sub-pixel move (not ported): rasterize refuses it, naming draw2DImage 0x2c5a91. The same draw under the
        // static initialiser's identity rasterises.
        drawAt(screen, 37);
        Image refused{568, 320, std::vector<std::uint32_t>(568u * 320u)};
        refuses(rejection([&] { screen.rasterize(refused); }), "0x2c5a91", "Init's sub-pixel translation refuses");
        const RetailSpriteGlobals identity;
        RetailApplicationLoadingScreen reference(files, identity);
        reference.createBackground().unknown33 = false; // as GSLoading::ctor leaves the application's sprite
        drawAt(reference, 37);
        require(!reference.lastDraw().paints.front().transformed, "the reference screen paints untransformed");
        Image underIdentity{568, 320, std::vector<std::uint32_t>(568u * 320u, 0xff000000u)};
        reference.rasterize(underIdentity);
        require(std::any_of(underIdentity.bgra.begin(), underIdentity.bgra.end(),
                            [](std::uint32_t pixel) { return pixel != 0xff000000u; }),
                "the identity screen rasterises the splash");

        // A tint refuses naming s_global_color.
        auto &mutableGlobals = app.spriteGlobals();
        mutableGlobals.color = std::array<std::uint32_t, 4>{0x80ffffffu, 0x80ffffffu, 0x80ffffffu, 0x80ffffffu};
        drawAt(screen, 37);
        require(screen.lastDraw().paints.front().tinted, "a set s_global_color tints the PaintFrame command");
        refuses(rejection([&] { screen.rasterize(refused); }), "s_global_color", "a tinted paint refuses");
        mutableGlobals.color.reset();
        std::cout << "RetailApplication loading screen: Init's s_global_transform and 4 GSLoading::draw calls match\n";
    }
    std::filesystem::remove_all(saves);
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
        refusals();
        if (!directory.empty()) {
            assets(directory);
            application(directory);
        }
        std::cout << "retail_loading_screen: " << checks << " checks passed\n";
        return 0;
    } catch (const std::exception &e) {
        std::cerr << "retail_loading_screen_test: " << e.what() << '\n';
        return 1;
    }
}
