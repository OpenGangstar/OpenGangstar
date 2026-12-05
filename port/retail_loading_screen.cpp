#include "retail_loading_screen.h"

#include <cstdlib>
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

void RetailApplicationLoadingScreen::rasterize(Image &target) const {
    const auto &list = lastDraw();
    if (!value)
        throw std::logic_error("RetailApplicationLoadingScreen::rasterize: m_background 0x4b6ee8 is NULL "
                               "(GSLoading::LoadingPaused 0x2e2bb4 deleted it after the last GSLoading::draw).");
    for (const auto &paint : list.paints) {
        if (paint.tinted)
            throw std::logic_error("ASprite::PaintModule 0x349e15: draw2DImage (vt+0xc4) with ASprite::s_global_color "
                                   "set is not rasterised.");
        // Any s_global_transform other than the identity, Application::Init's (-0.375, -0.375, 0) translation
        // included: a file texture's GL_TEXTURE_MAG_FILTER is GL_LINEAR (CCommonGLTexture(IReadFile*) 0x2cf66e..
        // 0x2cf682 sets magFilter 1; updateParameters 0x2cea30 maps it through 0x412f6c {GL_NEAREST, GL_LINEAR}),
        // and draw2DRectangle 0x2c77c5 takes the UVs as source / texture size, so a sub-pixel move blends
        // neighbouring texels. paintRetailSpriteDraws copies texels (no filtering): it would not be those pixels.
        if (paint.transformed)
            throw std::logic_error("ASprite::PaintModule 0x349e15: setTransform(1, ASprite::s_global_transform) "
                                   "(vt+0x3c) other than the identity is not rasterised (CCommonGLDriver::"
                                   "draw2DImage 0x2c5a91 samples the module GL_LINEAR under the world transform).");
    }
    std::vector<RetailSpriteDraw> draws;
    draws.reserve(list.images.size());
    for (const auto &image : list.images) {
        if (image.clip != image.dest)
            throw std::logic_error("ASprite::PaintModule 0x349e15: a clip rectangle other than the module's "
                                   "destination is not rasterised.");
        // paintRetailSpriteDraws copies the module unscaled: a destination of another size is not rasterised.
        if (image.dest[2] - image.dest[0] != std::abs(image.source[2] - image.source[0]) ||
            image.dest[3] - image.dest[1] != std::abs(image.source[3] - image.source[1]))
            throw std::logic_error("ASprite::PaintModule 0x349e15: a destination of another size than its source "
                                   "rectangle is not rasterised.");
        draws.push_back({image.module, image.dest[0], image.dest[1], image.flipX, image.flipY});
    }
    paintRetailSpriteDraws(value->sprite, atlas(), draws, target);
}
