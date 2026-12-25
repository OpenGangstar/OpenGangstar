#include "retail_loading_screen.h"

#include <cstddef>
#include <stdexcept>
#include <utility>

RetailApplicationLoadingScreen::RetailApplicationLoadingScreen(FileSystemBase &f, const RetailSpriteGlobals &g)
    : files(f), globals(g) {}

RetailLoadingBackground &RetailApplicationLoadingScreen::createBackground() {
    if (value)
        throw std::logic_error("GSLoading::ctor 0x2e2ce5 creates m_background 0x4b6ee8 only while it is NULL.");
    auto background = retailLoadLoadingBackground(files);
    // ASprite::ASprite(const char*) 0x349ac1: the driver's getTexture over "./splash" + .bmp / .png / .tga / .psd.
    texture = loadRetailSpriteAtlas(files, "./splash.bsprite", background->sprite, true);
    value = std::move(background);
    return *value;
}

void RetailApplicationLoadingScreen::loadingPaused(RetailGSLoadingHost &menu) {
    value.reset(); // ~ASprite 0x349931: removeTexture, _erasePtr
    texture.reset();
    menu.setText(7, static_cast<const char *>(nullptr));
}

void RetailApplicationLoadingScreen::loadingResumed(RetailGSLoadingHost &menu) {
    // operator new(0x34), ASprite::ASprite("./splash.bsprite") 0x349ac1 (.rodata 0x417578), stored at 0x4b6ee8.
    auto background = retailLoadLoadingBackground(files);
    auto atlasImage = loadRetailSpriteAtlas(files, "./splash.bsprite", background->sprite, true);
    background->unknown33 = false; // strb 0 at +0x21 (0x2e2b92)
    value = std::move(background);
    texture = std::move(atlasImage);
    menu.setText(7, 0x5000); // movs r2, #0xa0; lsls r2, #7
}

void RetailApplicationLoadingScreen::beginDraw() {
    if (open)
        throw std::logic_error("GSLoading::draw 0x2e2d45: driver beginScene2D (vt+0x28) inside an open draw.");
    open.emplace();
    open->begun = true;
}

void RetailApplicationLoadingScreen::paintFrame(const RetailLoadingBackground &background, std::int32_t frame,
                                                std::int32_t x, std::int32_t y, std::int32_t flags) {
    if (!open)
        throw std::logic_error("ASprite::PaintFrame 0x34a0f1 outside GSLoading::draw 0x2e2d45's beginScene2D / "
                               "endScene2D (driver vt+0x28 / vt+0x2c).");
    if (&background != value.get())
        throw std::logic_error("GSLoading::draw 0x2e2d45 paints only m_background 0x4b6ee8.");
    auto images = retailSpritePaintFrameImages(background.sprite, frame, x, y, flags, background.unknown33);
    RetailHudCommand command;
    command.op = RetailHudCommand::Op::paintFrame;
    command.frame = frame;
    command.x = x;
    command.y = y;
    command.flags = flags;
    // PaintModule 0x349e15 reads both statics per module (literals 0x34a008 / 0x34a00c); nothing GSLoading::draw
    // runs writes them, so every module of this PaintFrame sees the same values.
    if (globals.color) {
        command.tinted = true;
        command.color = *globals.color;
    }
    if (!globals.isIdentity()) {
        command.transformed = true;
        command.transform = globals.transform;
    }
    open->paints.push_back(command);
    open->images.insert(open->images.end(), images.begin(), images.end());
    open->imagePaints.insert(open->imagePaints.end(), images.size(), open->paints.size() - 1);
}

void RetailApplicationLoadingScreen::endDraw() {
    if (!open)
        throw std::logic_error("GSLoading::draw 0x2e2d45: driver endScene2D (vt+0x2c) without beginScene2D.");
    open->ended = true;
    last = std::move(open);
    open.reset();
    ++drawCount;
}

const RetailLoadingDrawList &RetailApplicationLoadingScreen::lastDraw() const {
    if (!last)
        throw std::logic_error("RetailApplicationLoadingScreen: no GSLoading::draw 0x2e2d45 has completed.");
    return *last;
}

const Image &RetailApplicationLoadingScreen::atlas() const {
    if (!texture)
        throw std::logic_error("RetailApplicationLoadingScreen: ./splash.bmp before GSLoading::ctor 0x2e2ce5 "
                               "created m_background.");
    return *texture;
}

void RetailApplicationLoadingScreen::rasterize(RetailDriver2DTarget target,
                                               const std::optional<std::int32_t> &orthoOrientation,
                                               const RetailDriver2DScreen &screen) const {
    const auto &list = lastDraw();
    if (!value)
        throw std::logic_error("RetailApplicationLoadingScreen::rasterize: m_background 0x4b6ee8 is NULL "
                               "(GSLoading::LoadingPaused 0x2e2bb4 deleted it after the last GSLoading::draw).");
    for (const auto &paint : list.paints)
        if (paint.tinted)
            throw std::logic_error("ASprite::PaintModule 0x349e15: draw2DImage (vt+0xc4) with ASprite::s_global_color "
                                   "set (the colour array's per-corner MODULATE) is not rasterised.");
    for (const auto &image : list.images)
        if (image.clip != image.dest)
            throw std::logic_error("ASprite::PaintModule 0x349e15: a clip rectangle other than the module's "
                                   "destination is not rasterised.");
    // OG-337: each module's draw2DImage through CCommonGLDriver::draw2DImage 0x2c5a91's quad path under the
    // s_global_transform its PaintFrame ran under (paintFrame recorded it: transformed is false for the identity).
    const auto &texture = atlas();
    for (std::size_t i = 0; i < list.images.size(); ++i) {
        const auto &paint = list.paints[list.imagePaints[i]];
        retailDriverDraw2DImage(texture, list.images[i], paint.transformed ? paint.transform : RetailSpriteGlobals::identity,
                                orthoOrientation, target, std::nullopt, RetailSpriteGlobals::identity, screen);
    }
}
