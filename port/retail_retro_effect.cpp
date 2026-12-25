#include "retail_retro_effect.h"

#include "FileSystemBase.h"
#include "IFileStream.h"
#include "filesystem.h"
#include "menu_runtime_fx.h"
#include "retail_hud.h"
#include "retail_sprite_globals.h"
#include "retail_video_rect.h"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
constexpr std::int32_t additiveType = 13;     // CCommonGLMaterialRenderer_TRANSPARENT_ADD_COLOR
constexpr std::int32_t alphaType = 0x1a;      // CCommonGLMaterialRenderer_2D_ALPHA
constexpr std::uint32_t vertexAlpha = 0x800;  // set2DUseVertexAlpha's flag
constexpr std::uint32_t textureAlpha = 0x1000; // set2DTexture's flag
const char *const drawName = "RetroEffect::draw2d 0x32abe8";

// CTextureManager::getTexture 0x2b8665 for a name nothing else holds.
std::optional<Image> loadTexture(FileSystemBase &files, const char *path)
{
    const auto name = retailOpenPath(path);
    IFileStream *file = files.openResource(name.c_str());
    if (!file) {
        std::cerr << "Could not open file of texture: " << name << '\n'; // 0x2b8766
        return std::nullopt;
    }
    std::optional<Image> image;
    try {
        image = readTexture(*file);
    } catch (const std::exception &error) {
        std::cerr << "Could not load texture " << name << ": " << error.what() << '\n'; // 0x2b8758
    }
    files.closeFile(file);
    return image;
}
} // namespace

// ---------------------------------------------------------------- the driver's 2D material
bool operator==(const RetailDriver2DMaterial &a, const RetailDriver2DMaterial &b)
{
    return a.type == b.type && a.texture == b.texture && a.flags == b.flags;
}

void RetailDriver2DMaterial::setFlag(std::uint32_t flag, bool value)
{
    if (flag & 4u)
        throw std::logic_error("SMaterial::setFlag 0x20fb1c: flag 4 also writes the word at +0, which RetailDriver2DMaterial does not hold.");
    if (((flags & flag) != 0) == value)
        return; // 0x20fb68
    flags = value ? flags | flag : flags & ~flag;
    // 0x20fb80..0x20fb58: a change of flag 2 sets flag 4, as +0 bit 0 stays set from SMaterial() 0x20e7ee.
    if (flag & 2u)
        flags |= 4u;
}

void RetailDriver2DMaterial::normalise2D()
{
    if (!(flags & 0x382u))
        return; // 0x2c8144
    type = flags & (textureAlpha | vertexAlpha) ? alphaType : 0; // 0x2c8148..0x2c8158, 0x2c81b0
    for (const std::uint32_t flag : {0x80u, 0x100u, 2u, 0x200u})
        setFlag(flag, false); // 0x2c815e..0x2c817e
}

void RetailDriver2DMaterial::set2DTexture(std::uint64_t value, bool alphaChannel)
{
    if (texture == value && ((flags & textureAlpha) != 0) == alphaChannel)
        return; // 0x2c6b7a, 0x2c6c0c
    type = alphaChannel || (flags & vertexAlpha) ? alphaType : 0; // 0x2c6b90, 0x2c6c02
    setFlag(textureAlpha, alphaChannel);
    texture = value;
}

void RetailDriver2DMaterial::set2DUseVertexAlpha(bool value)
{
    if (((flags & vertexAlpha) != 0) == value)
        return; // 0x2c6ae4
    type = value || (flags & textureAlpha) ? alphaType : 0; // 0x2c6afa, 0x2c6b2e
    setFlag(vertexAlpha, value);
}

// ---------------------------------------------------------------- RetroEffect
RetailRetroEffect::RetailRetroEffect(FileSystemBase &files) : image(loadTexture(files, texturePath)) // 0x32aae0
{
    ownMaterial.type = additiveType;                       // 0x32aae2..0x32aaf6
    ownMaterial.texture = image ? textureIdentity : 0; // SMaterial::setTexture(0, ..) 0x32ab02
    ownMaterial.setFlag(textureAlpha, true);               // 0x32ab10
    for (const std::uint32_t flag : {0x80u, 0x100u, 2u, 0x200u})
        ownMaterial.setFlag(flag, false);                  // 0x32ab18..0x32ab34
}

void RetailRetroEffect::draw2d(const RetailHudElement &element, RetailRetroEffectHost &host) const
{
    // 0x32abf6..0x32ac0a, 0x32acea: the widget, NULL when the MenuManager has no slot 29. Both branches read it.
    if (host.widgetCount() <= menuWidget || !host.widgetPresent(menuWidget))
        throw std::logic_error(std::string(drawName) + ": MenuManager +0x1a4 widget 29 is NULL (count " +
                               std::to_string(host.widgetCount()) +
                               "); MenuWidget::IsVisible 0x2ebe34 would read NULL +0x10.");
    if (!element.isVisible()) { // 0x32ac12
        if (host.widgetVisible(menuWidget))
            host.widgetHide(menuWidget, true); // 0x32ace6
        return;
    }
    if (!host.widgetVisible(menuWidget))
        host.widgetShow(menuWidget); // 0x32acfa
    auto current = ownMaterial;
    current.normalise2D(); // set2DMaterial(+0x3c), 0x32ac36
    const std::int32_t x = host.lrand48() % 4 - 2; // 0x32ac4e, 0x32ac62..0x32ac6c
    const std::int32_t y = host.lrand48() % 4 - 2; // 0x32ac54, 0x32ac58..0x32ac60
    constexpr std::uint32_t color = 0xffffffffu;
    // draw2DImage 0x2c470c: set2DTexture(+0x38, true), set2DUseVertexAlpha(alpha != 0xff), then the quad.
    current.set2DTexture(ownMaterial.texture, true);
    current.set2DUseVertexAlpha((color >> 24) != 0xffu);
    host.drawImage(current, {x, y}, {0, 0, 854, 480}, color);
    // 0x32acb4: set2DMaterial(SMaterial()). RetailVideoDriver2D keeps no material: each later draw sets its own.
}

void RetailRetroEffect::draw2d(const RetailHudElement &element, RetailMenuFX &menus,
                               RetailRandomPositionSource &random, const RetailVideoDriver2D &driver,
                               std::int32_t ortho, Image &frame) const
{
    struct Host final : RetailRetroEffectHost {
        const RetailRetroEffect &effect;
        RetailMenuFX &menus;
        RetailRandomPositionSource &random;
        const RetailVideoDriver2D &driver;
        std::int32_t ortho;
        Image &frame;
        Host(const RetailRetroEffect &e, RetailMenuFX &m, RetailRandomPositionSource &r, const RetailVideoDriver2D &d,
             std::int32_t o, Image &f)
            : effect(e), menus(m), random(r), driver(d), ortho(o), frame(f) {}
        std::int32_t widgetCount() override { return menus.widgetCount(); }
        bool widgetPresent(std::int32_t index) override { return menus.widget(index) != nullptr; }
        bool widgetVisible(std::int32_t index) override { return menus.widget(index)->isVisible(); }
        void widgetShow(std::int32_t index) override { menus.widget(index)->show(); }
        void widgetHide(std::int32_t index, bool animate) override { menus.widget(index)->hide(animate); }
        std::int32_t lrand48() override { return random.lrand48(); }
        void drawImage(const RetailDriver2DMaterial &material, const std::array<std::int32_t, 2> &position,
                       const std::array<std::int32_t, 4> &source, std::uint32_t color) override
        {
            if (material.type != additiveType)
                throw std::logic_error(std::string(drawName) + ": a 2D material of type " +
                                       std::to_string(material.type) + " is not rasterised here.");
            const auto *texture = effect.texture();
            if (!texture)
                throw std::logic_error(std::string(drawName) + ": the texture ./effect.tga did not load.");
            retailRetroEffectAddImage(*texture, position, source, color, driver, ortho, frame);
        }
    } host{*this, menus, random, driver, ortho, frame};
    draw2d(element, host);
}

// ---------------------------------------------------------------- the additive quad
void retailRetroEffectAddImage(const Image &texture, const std::array<std::int32_t, 2> &position,
                               const std::array<std::int32_t, 4> &source, std::uint32_t color,
                               const RetailVideoDriver2D &driver, std::int32_t ortho, Image &frame)
{
    if (!driver.inScene2D())
        throw std::logic_error(std::string(drawName) + ": a 2D draw outside beginScene2D / endScene2D.");
    // draw2DImage 0x2c474e..0x2c4770: the destination has the source's size.
    const std::array<std::int32_t, 4> dest{position[0], position[1], position[0] + std::abs(source[2] - source[0]),
                                           position[1] + std::abs(source[3] - source[1])};
    // Over a black, transparent screen the shared rasteriser's SRC_ALPHA / ONE_MINUS_SRC_ALPHA leaves
    // round(255 * source * source alpha), the term GL_SRC_ALPHA adds. The destination is a whole number of 255ths, so
    // adding it afterwards rounds once, like the other 2D draws.
    Image added{frame.width, frame.height, std::vector<std::uint32_t>(frame.bgra.size(), 0u)};
    retailDriver2DDrawQuad(&texture,
                           retailDriver2DQuad(dest, source, static_cast<std::int32_t>(texture.width),
                                              static_cast<std::int32_t>(texture.height), false,
                                              {color, color, color, color}),
                           true, driver.worldTransform(), ortho, added, "CCommonGLDriver::draw2DImage 0x2c470d",
                           driver.textureTransform(), driver.screenSize());
    for (std::size_t i = 0; i < frame.bgra.size(); ++i) {
        const auto term = added.bgra[i], pixel = frame.bgra[i];
        std::uint32_t sum = 0;
        for (unsigned shift = 0; shift < 32; shift += 8)
            sum |= std::min(255u, ((pixel >> shift) & 255u) + ((term >> shift) & 255u)) << shift;
        frame.bgra[i] = sum;
    }
}
