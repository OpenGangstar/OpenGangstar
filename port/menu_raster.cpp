#include "menu_raster.h"

#include "gameswf_ext.h"
#include "retail_material_renderer.h"
#include "session_ui_reference.h"

#include "base/image.h"
#include "gameswf/gameswf_root.h"

#include <algorithm>
#include <cmath>
#include <memory>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
using namespace gameswf;

class Bitmap final : public bitmap_info {
public:
    Bitmap(Image pixels, bool linear) : image(std::make_shared<Image>(std::move(pixels))), linear(linear)
    {
        for (auto& pixel : image->bgra)
            pixel = (pixel & 0xff00ff00u) | ((pixel & 0xffu) << 16) | ((pixel >> 16) & 0xffu);
    }
    int get_width() const override { return static_cast<int>(image->width); }
    int get_height() const override { return static_cast<int>(image->height); }
    int get_bpp() const override { return 4; }
    unsigned char* get_data() const override { return reinterpret_cast<unsigned char*>(image->bgra.data()); }
    // The texture as the original's GL draws it: with the fill's wrap (fill_style::apply 0x3caeb1), and GL_NEAREST when
    // bitmap_info_ogl::layout 0x3caa71 makes the ITexture (it stores 0 to its +0x24 and +0x25, table 0x412f6c). layout
    // leaves a texture alone that set_texture 0x3ca15d gave the bitmap, and that one keeps ITexture::ITexture 0x2b81a5's
    // GL_LINEAR. The SessionUiTexture keeps the pixels alive.
    SessionUiTexture texture(bool repeat) const
    {
        return {image->bgra.data(), image->width, image->height, image->identity.value(), false, linear, repeat, image};
    }

private:
    std::shared_ptr<Image> image;
    const bool linear;
};

Bitmap* copyBitmap(int width, int height, const unsigned char* bytes, int pitch, unsigned channels)
{
    if (width <= 0 || height <= 0 || width > 4096 || height > 4096) return nullptr;
    Image image{uint32_t(width), uint32_t(height), std::vector<uint32_t>(size_t(width) * height)};
    for (int y = 0; y < height; ++y) {
        const auto* row = bytes + size_t(y) * pitch;
        auto* dst = image.bgra.data() + size_t(y) * width;
        for (int x = 0; x < width; ++x) {
            const auto* pixel = row + size_t(x) * channels;
            if (channels == 1) dst[x] = (uint32_t(pixel[0]) << 24) | 0xffffffu;
            else dst[x] = (uint32_t(channels == 4 ? pixel[3] : 255) << 24) |
                          (uint32_t(pixel[0]) << 16) | (uint32_t(pixel[1]) << 8) | pixel[2];
        }
    }
    return new Bitmap(std::move(image), false);
}

}

// substitute_bitmap_character 0x3b5cb5 gives the exported bitmap SwfTextureLoader 0x2e60e9's texture (set_texture).
gameswf::bitmap_info* makeMenuBitmap(Image image) { return new Bitmap(std::move(image), true); }

struct MenuRaster::Renderer final : gameswf::render_handler, gameswf::gameloft_blend_mode_handler {
    struct Fill {
        gameswf::rgba color{255, 255, 255, 255};
        gameswf::bitmap_info* bitmap = nullptr;
        gameswf::matrix uv;
        bitmap_wrap_mode wrap = WRAP_CLAMP;
    };
    // The GL state one draw runs under: the blend factors and the GL_TEXTURE1 combiner.
    struct Blend {
        uint32_t src, dst;
        bool stage1Combine;
    };

    Renderer()
    {
        // The driver's registry after start-up and the render handler's +0x238 (27).
        retailCreateMaterialRenderers(registry);
        gameSwfType = static_cast<uint32_t>(retailRenderHandlerMaterialRenderer(registry, gameSwfRenderer));
    }

    RetailMaterialRendererRegistry registry;
    std::shared_ptr<RetailMaterialRenderer> gameSwfRenderer;
    uint32_t gameSwfType = 0;
    RetailGameSwfMaterial material; // s_material 0x4bcae4 (static: kept across frames)
    // glBlendFunc state (GL's initial ONE, ZERO), kept across draws and frames like the context's.
    uint32_t glBlendSrc = 1, glBlendDst = 0;

    SessionUiDraws* draws = nullptr; // the frame's list, while a movie is displayed
    gameswf::matrix matrix;
    gameswf::cxform transform;
    Fill fill;
    Fill line;
    float lineWidth = 1;
    float left = 0, top = 0, sx = 1, sy = 1;
    unsigned openMasks = 0; // of this movie, the one that is being written among them
    bool writingMask = false;

    gameswf::bitmap_info* create_bitmap_info_empty() override { return new Bitmap({0, 0, {}}, false); }
    gameswf::bitmap_info* create_bitmap_info_alpha(int w, int h, unsigned char* data) override
    { return copyBitmap(w, h, data, w, 1); }
    gameswf::bitmap_info* create_bitmap_info_rgb(image::rgb* im) override
    { return copyBitmap(im->m_width, im->m_height, im->m_data, im->m_pitch, 3); }
    gameswf::bitmap_info* create_bitmap_info_rgba(image::rgba* im) override
    { return copyBitmap(im->m_width, im->m_height, im->m_data, im->m_pitch, 4); }
    gameswf::video_handler* create_video_handler() override { return nullptr; }

    void begin_display(gameswf::rgba, int, int, int, int, float x0, float x1, float y0, float y1) override
    {
        left = x0;
        top = y0;
        sx = x1 > x0 ? draws->width() / (x1 - x0) : 0;
        sy = y1 > y0 ? draws->height() / (y1 - y0) : 0;
        material.type = retailGameSwfNormalMaterialType; // begin_display 0x3cc5dc..0x3cc5f0
    }
    void end_display() override { closeMasks(); }
    void closeMasks()
    {
        if (writingMask) end_submit_mask();
        for (; openMasks; --openMasks) draws->endMask();
    }
    // render_handler_irrlicht::set_blend_mode 0x3cadd5 (from sprite_instance::display).
    void gameloft_set_blend_mode(int mode) override
    {
        retailGameSwfSetBlendMode(material, static_cast<uint32_t>(mode), gameSwfType);
    }
    // The renderer of s_material's type sets the GL state of the draw (onSetMaterial).
    Blend blendOf(bool textured)
    {
        const auto* renderer = registry.getMaterialRenderer(material.type);
        if (!renderer) throw std::runtime_error("GameSWF material type " + std::to_string(material.type) + " is not registered");
        if (renderer->rendererClass == RetailMaterialRendererClass::gameSwf) {
            const auto state = retailGameSwfMaterialState(retailGameSwfMaterialTypeParam(material.typeParam));
            if (state.blendFactors) {
                glBlendSrc = state.blendSrc;
                glBlendDst = state.blendDst;
            }
            // Unit 1 combines only when it is enabled, that is with a texture bound.
            return {glBlendSrc, glBlendDst, state.stage1Combine && textured};
        }
        if (renderer->rendererClass != RetailMaterialRendererClass::transparentTextureVertexAlpha)
            throw std::runtime_error(std::string("The GameSWF raster draws no colour with ") + renderer->record().className);
        const auto state = renderer->state(material.type);
        glBlendSrc = state.blendSrc;
        glBlendDst = state.blendDst;
        return {glBlendSrc, glBlendDst, false};
    }
    void open() override {}
    void set_matrix(const gameswf::matrix& m) override { matrix = m; }
    void set_cxform(const gameswf::cxform& value) override { transform = value; }
    void set_antialiased(bool) override {}
    bool is_visible(const gameswf::rect&) override { return true; }
    bool test_stencil_buffer(const gameswf::rect&, Uint8) override { return true; }
    void begin_submit_mask() override
    {
        ++openMasks;
        writingMask = true;
        material.type = 0; // SOLID for the mask pass (0x3cc9b0..0x3cc9c0)
    }
    void end_submit_mask() override
    {
        if (writingMask) draws->maskWritten();
        writingMask = false;
        material.type = retailGameSwfNormalMaterialType; // 0x3cd0cc..0x3cd0dc
    }
    void disable_mask() override
    {
        if (writingMask) end_submit_mask();
        if (openMasks) {
            --openMasks;
            draws->endMask();
        }
        // 0x3ccf98: only while an outer mask stays active does the handler redraw it and select
        // type 25 (0x3ccff0); the outermost disable keeps the current type.
        if (openMasks) material.type = retailGameSwfNormalMaterialType;
    }

    void fill_style_disable(int side) override { if (side == 0) fill = {}; }
    void fill_style_color(int side, const gameswf::rgba& color) override
    { if (side == 0) fill = {transform.transform(color)}; }
    // The fork's per-shape bitmap blend mode is not the original's: the original passes no blend
    // mode to fill styles (fill_style_bitmap 0x3ca9f5); the mode comes from set_blend_mode.
    void fill_style_bitmap(int side, gameswf::bitmap_info* bitmap, const gameswf::matrix& uv,
                           bitmap_wrap_mode wrap, bitmap_blend_mode) override
    { if (side == 0) fill = {gameswf::rgba(255, 255, 255, 255), bitmap, uv, wrap}; }
    void line_style_disable() override { line.color = gameswf::rgba(0, 0, 0, 0); }
    void line_style_color(gameswf::rgba color) override { line.color = transform.transform(color); }
    void line_style_width(float width) override { lineWidth = width; }

    point screen(const gameswf::matrix& m, point local) const
    {
        point stage;
        m.transform(&stage, local);
        return {(stage.m_x - left) * sx, (stage.m_y - top) * sy};
    }

    // Starts a draw with the current state; false when there is nothing to see of it. A colour draw goes through s_material's
    // renderer; the mask pass writes coverage only.
    bool begin(const Fill& style, bool colorTransform)
    {
        if (writingMask) {
            draws->beginTriangles({}, {}, true);
            return true;
        }
        const auto blend = blendOf(style.bitmap != nullptr);
        SessionUiDraws::Fill out;
        out.multiply = {style.color.m_r / 255.f, style.color.m_g / 255.f, style.color.m_b / 255.f, style.color.m_a / 255.f};
        if (style.bitmap) {
            if (style.bitmap->get_width() <= 0 || style.bitmap->get_height() <= 0) return false;
            // Every bitmap_info is made here (create_bitmap_info_*, makeMenuBitmap).
            out.texture = static_cast<const Bitmap*>(style.bitmap)->texture(style.wrap == WRAP_REPEAT);
            if (colorTransform)
                for (int channel = 0; channel < 4; ++channel) {
                    out.multiply[channel] *= transform.m_[channel][0];
                    out.add[channel] = transform.m_[channel][1] / 255.f;
                }
        }
        out.premultiply = blend.stage1Combine;
        draws->beginTriangles(std::move(out), {blend.src, blend.dst});
        return true;
    }
    void triangles(const void* coords, int count, bool strip)
    {
        if (count < 3 || !begin(fill, true)) return;
        const auto* xy = static_cast<const int16_t*>(coords);
        const auto vertex = [&](int i) {
            point local{float(xy[2*i]), float(xy[2*i+1])};
            point uv;
            if (fill.bitmap) fill.uv.transform(&uv, local);
            const auto at = screen(matrix, local);
            return SessionUiDraws::Point{at.m_x, at.m_y, uv.m_x, uv.m_y};
        };
        for (int i = 2; i < count; i += strip ? 1 : 3)
            draws->triangle(vertex(i-2), vertex(i-1), vertex(i));
    }
    void draw_mesh_strip(const void* coords, int count) override { triangles(coords, count, true); }
    void draw_triangle_list(const void* coords, int count) override { triangles(coords, count, false); }
    void draw_line_strip(const void* coords, int count) override
    {
        const auto* xy = static_cast<const int16_t*>(coords);
        const float half = std::max(.5f, lineWidth * (sx + sy) / 4);
        if (count < 2 || !begin(line, false)) return;
        for (int i = 1; i < count; ++i) {
            const auto a = screen(matrix, {float(xy[2*i-2]), float(xy[2*i-1])});
            const auto b = screen(matrix, {float(xy[2*i]), float(xy[2*i+1])});
            const float dx = b.m_x - a.m_x, dy = b.m_y - a.m_y;
            const float length = std::hypot(dx, dy);
            if (!(length > 0)) continue;
            const float x = -dy * half / length, y = dx * half / length;
            const SessionUiDraws::Point p{a.m_x+x,a.m_y+y}, q{a.m_x-x,a.m_y-y};
            const SessionUiDraws::Point r{b.m_x+x,b.m_y+y}, s{b.m_x-x,b.m_y-y};
            draws->triangle(p, q, r);
            draws->triangle(q, s, r);
        }
    }

    void draw_bitmap(const gameswf::matrix& m, gameswf::bitmap_info* bitmap, const gameswf::rect& p,
                     const gameswf::rect& tex, gameswf::rgba tint) override
    {
        if (!bitmap) return;
        const float w = float(bitmap->get_width()), h = float(bitmap->get_height());
        point one, right, below;
        m.transform(&one, {p.m_x_min, p.m_y_min});
        m.transform(&right, {p.m_x_max, p.m_y_min});
        m.transform(&below, {p.m_x_min, p.m_y_max});
        const point last{right.m_x + below.m_x - one.m_x, right.m_y + below.m_y - one.m_y};
        // render_handler_irrlicht::draw_bitmap 0x3cd96c..0x3cd9b0: every corner goes to a whole pixel of the stage (20 twips).
        const auto whole = [](float twips) { return float((int(twips) + 10) / 20 * 20); };
        const auto corner = [&](point stage, float u, float v) {
            return SessionUiDraws::Point{(whole(stage.m_x) - left) * sx, (whole(stage.m_y) - top) * sy, u*w, v*h};
        };
        const auto a = corner(one, tex.m_x_min, tex.m_y_min);
        const auto b = corner(right, tex.m_x_max, tex.m_y_min);
        const auto c = corner(below, tex.m_x_min, tex.m_y_max);
        const auto d = corner(last, tex.m_x_max, tex.m_y_max);
        const Fill glyph{tint, bitmap};
        if (!begin(glyph, false)) return;
        draws->triangle(a, b, c);
        draws->triangle(b, d, c);
    }

    void display(gameswf::root& movie, SessionUiDraws& list)
    {
        struct During {
            Renderer& renderer;
            ~During() { renderer.draws = nullptr; }
        } during{*this};
        draws = &list;
        openMasks = 0;
        writingMask = false;
        movie.display();
    }
};

MenuRaster::MenuRaster() : renderer(std::make_unique<Renderer>()) { gameswf::set_render_handler(renderer.get()); }
MenuRaster::~MenuRaster() { gameswf::set_render_handler(nullptr); }

void MenuRaster::record(gameswf::root& movie, SessionUiDraws& draws) { renderer->display(movie, draws); }

Image MenuRaster::draw(gameswf::root& movie, const Image& background)
{
    SessionUiDraws draws;
    draws.begin(background.width, background.height, std::nullopt);
    record(movie, draws);
    auto frame = background;
    sessionUiRasterize(draws, frame);
    return frame;
}

RetailMaterialRendererRegistry& MenuRaster::materialRenderers()
{
    return renderer->registry;
}

const std::shared_ptr<RetailMaterialRenderer>& MenuRaster::gameSwfMaterialRenderer() const
{
    return renderer->gameSwfRenderer;
}

Image MenuRaster::drawOverlay(gameswf::root& movie, uint32_t width, uint32_t height)
{
    SessionUiDraws draws;
    draws.begin(width, height, std::nullopt);
    record(movie, draws);
    return sessionUiRasterizeLayer(draws);
}
