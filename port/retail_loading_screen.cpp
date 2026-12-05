#include "retail_loading_screen.h"

#include <stdexcept>
#include <utility>

RetailApplicationLoadingScreen::RetailApplicationLoadingScreen(FileSystemBase &f) : files(f) {}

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
    open->paints.push_back(command);
    open->images.insert(open->images.end(), images.begin(), images.end());
}

void RetailApplicationLoadingScreen::endDraw() {
    if (!open)
        throw std::logic_error("GSLoading::draw 0x2e2d45: driver endScene2D (vt+0x2c) without beginScene2D.");
    open->ended = true;
    last = std::move(open);
    open.reset();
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

void RetailApplicationLoadingScreen::rasterize(Image &target) const {
    const auto &list = lastDraw();
    if (!value)
        throw std::logic_error("RetailApplicationLoadingScreen::rasterize: m_background 0x4b6ee8 is NULL "
                               "(GSLoading::LoadingPaused 0x2e2bb4 deleted it after the last GSLoading::draw).");
    std::vector<RetailSpriteDraw> draws;
    draws.reserve(list.images.size());
    for (const auto &image : list.images) {
        if (image.clip != image.dest)
            throw std::logic_error("ASprite::PaintModule 0x349e15: a clip rectangle other than the module's "
                                   "destination is not rasterised.");
        draws.push_back({image.module, image.dest[0], image.dest[1], image.flipX, image.flipY});
    }
    paintRetailSpriteDraws(value->sprite, atlas(), draws, target);
}
