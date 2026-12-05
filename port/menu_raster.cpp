#include "menu_raster.h"

#include "gameswf_ext.h"
#include "retail_material_renderer.h"

#include "base/image.h"
#include "gameswf/gameswf_root.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <stdexcept>
#include <string>
#include <utility>

namespace {
using namespace gameswf;

class Bitmap final : public bitmap_info {
public:
    explicit Bitmap(Image pixels) : image(std::move(pixels))
    {
        for (auto& pixel : image.bgra)
            pixel = (pixel & 0xff00ff00u) | ((pixel & 0xffu) << 16) | ((pixel >> 16) & 0xffu);
    }
    int get_width() const override { return static_cast<int>(image.width); }
    int get_height() const override { return static_cast<int>(image.height); }
    int get_bpp() const override { return 4; }
    unsigned char* get_data() const override { return reinterpret_cast<unsigned char*>(image.bgra.data()); }

private:
    mutable Image image;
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
    return new Bitmap(std::move(image));
}

struct Vertex {
    point screen;
    point uv;
};

float edge(point a, point b, point p)
{
    return (b.m_x - a.m_x) * (p.m_y - a.m_y) - (b.m_y - a.m_y) * (p.m_x - a.m_x);
}

bool topLeft(point a, point b)
{
    return a.m_y > b.m_y || (a.m_y == b.m_y && a.m_x < b.m_x);
}

// The glBlendFunc factor of one 8-bit channel (s: source channel, a: source alpha, d: destination
// channel). The raster's frame is opaque, so the destination alpha is 255.
uint32_t blendFactor(uint32_t factor, uint32_t s, uint32_t a, uint32_t d)
{
    switch (factor) {
    case 0: return 0;           // GL_ZERO
    case 1: return 255;         // GL_ONE
    case 0x300: return s;       // GL_SRC_COLOR
    case 0x301: return 255 - s; // GL_ONE_MINUS_SRC_COLOR
    case 0x302: return a;       // GL_SRC_ALPHA
    case 0x303: return 255 - a; // GL_ONE_MINUS_SRC_ALPHA
    case 0x304: return 255;     // GL_DST_ALPHA
    case 0x305: return 0;       // GL_ONE_MINUS_DST_ALPHA
    case 0x306: return d;       // GL_DST_COLOR
    case 0x307: return 255 - d; // GL_ONE_MINUS_DST_COLOR
    default:
        throw std::runtime_error("The GameSWF raster has no blend factor " + std::to_string(factor));
    }
}
}

gameswf::bitmap_info* makeMenuBitmap(Image image) { return new Bitmap(std::move(image)); }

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

    Image frame{};
    gameswf::matrix matrix;
    gameswf::cxform transform;
    Fill fill;
    Fill line;
    float lineWidth = 1;
    float left = 0, top = 0, sx = 1, sy = 1;
    std::vector<std::vector<unsigned char>> masks;
    bool writingMask = false;
    bool overlay = false;

    gameswf::bitmap_info* create_bitmap_info_empty() override { return new Bitmap({0, 0, {}}); }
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
        sx = x1 > x0 ? frame.width / (x1 - x0) : 0;
        sy = y1 > y0 ? frame.height / (y1 - y0) : 0;
        masks.clear();
        writingMask = false;
        material.type = retailGameSwfNormalMaterialType; // begin_display 0x3cc5dc..0x3cc5f0
    }
    void end_display() override {}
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
        masks.emplace_back(frame.bgra.size());
        writingMask = true;
        material.type = 0; // SOLID for the mask pass (0x3cc9b0..0x3cc9c0)
    }
    void end_submit_mask() override
    {
        writingMask = false;
        material.type = retailGameSwfNormalMaterialType; // 0x3cd0cc..0x3cd0dc
    }
    void disable_mask() override
    {
        if (!masks.empty()) masks.pop_back();
        // 0x3ccf98: only while an outer mask stays active does the handler redraw it and select
        // type 25 (0x3ccff0); the outermost disable keeps the current type.
        if (!masks.empty()) material.type = retailGameSwfNormalMaterialType;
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

    void triangles(const void* coords, int count, bool strip)
    {
        const auto* xy = static_cast<const int16_t*>(coords);
        const auto vertex = [&](int i) {
            point local{float(xy[2*i]), float(xy[2*i+1])};
            point uv;
            if (fill.bitmap) fill.uv.transform(&uv, local);
            return Vertex{screen(matrix, local), uv};
        };
        for (int i = 2; i < count; i += strip ? 1 : 3)
            triangle(vertex(i-2), vertex(i-1), vertex(i), fill, true);
    }
    void draw_mesh_strip(const void* coords, int count) override { triangles(coords, count, true); }
    void draw_triangle_list(const void* coords, int count) override { triangles(coords, count, false); }
    void draw_line_strip(const void* coords, int count) override
    {
        const auto* xy = static_cast<const int16_t*>(coords);
        const float half = std::max(.5f, lineWidth * (sx + sy) / 4);
        for (int i = 1; i < count; ++i) {
            const auto a = screen(matrix, {float(xy[2*i-2]), float(xy[2*i-1])});
            const auto b = screen(matrix, {float(xy[2*i]), float(xy[2*i+1])});
            const float dx = b.m_x - a.m_x, dy = b.m_y - a.m_y;
            const float length = std::hypot(dx, dy);
            if (!(length > 0)) continue;
            const float x = -dy * half / length, y = dx * half / length;
            const Vertex p{{a.m_x+x,a.m_y+y},{}}, q{{a.m_x-x,a.m_y-y},{}};
            const Vertex r{{b.m_x+x,b.m_y+y},{}}, s{{b.m_x-x,b.m_y-y},{}};
            triangle(p, q, r, line, false);
            triangle(q, s, r, line, false);
        }
    }

    void draw_bitmap(const gameswf::matrix& m, gameswf::bitmap_info* bitmap, const gameswf::rect& p,
                     const gameswf::rect& tex, gameswf::rgba tint) override
    {
        if (!bitmap) return;
        const float w = float(bitmap->get_width()), h = float(bitmap->get_height());
        const Vertex a{screen(m, {p.m_x_min,p.m_y_min}),{tex.m_x_min*w,tex.m_y_min*h}};
        const Vertex b{screen(m, {p.m_x_max,p.m_y_min}),{tex.m_x_max*w,tex.m_y_min*h}};
        const Vertex c{screen(m, {p.m_x_min,p.m_y_max}),{tex.m_x_min*w,tex.m_y_max*h}};
        const Vertex d{screen(m, {p.m_x_max,p.m_y_max}),{tex.m_x_max*w,tex.m_y_max*h}};
        const Fill glyph{tint, bitmap};
        triangle(a, b, c, glyph, false);
        triangle(b, d, c, glyph, false);
    }

    void triangle(Vertex a, Vertex b, Vertex c, const Fill& style, bool colorTransform)
    {
        float area = edge(a.screen, b.screen, c.screen);
        if (!(std::isfinite)(area) || area == 0) return;
        if (area < 0) {
            std::swap(b, c);
            area = -area;
        }
        const auto bounds = [](float p, float q, float r, uint32_t limit) {
            return std::array<int, 2>{
                int(std::clamp(std::floor(std::min({p,q,r})),0.f,float(limit))),
                int(std::clamp(std::ceil(std::max({p,q,r})),0.f,float(limit)))};
        };
        const auto x = bounds(a.screen.m_x,b.screen.m_x,c.screen.m_x,frame.width);
        const auto y = bounds(a.screen.m_y,b.screen.m_y,c.screen.m_y,frame.height);
        const bool ea = topLeft(b.screen,c.screen), eb = topLeft(c.screen,a.screen), ec = topLeft(a.screen,b.screen);
        // A colour draw goes through s_material's renderer; the mask pass writes coverage only.
        Blend blend{0x302, 0x303, false};
        if (!writingMask) {
            blend = blendOf(style.bitmap != nullptr);
            if (overlay && (blend.src != 0x302 || blend.dst != 0x303 || blend.stage1Combine))
                throw std::runtime_error("A GameSWF blend mode other than normal reached the in-game text layer, whose "
                                         "straight-alpha composition cannot represent it (MATERIAL_RENDERERS.md)");
        }
        for (int py = y[0]; py < y[1]; ++py) {
            for (int px = x[0]; px < x[1]; ++px) {
                const point p(px + .5f, py + .5f);
                const float wa = edge(b.screen,c.screen,p), wb = edge(c.screen,a.screen,p), wc = edge(a.screen,b.screen,p);
                if (wa < 0 || wb < 0 || wc < 0 || (!wa && !ea) || (!wb && !eb) || (!wc && !ec)) continue;
                const size_t index = size_t(py) * frame.width + px;
                if (!masks.empty()) {
                    if (writingMask) { masks.back()[index] = 1; continue; }
                    if (std::any_of(masks.begin(), masks.end(), [index](const auto& mask) { return !mask[index]; }))
                        continue;
                }

                auto color = style.color;
                if (style.bitmap) {
                    const int w = style.bitmap->get_width(), h = style.bitmap->get_height();
                    const auto* data = style.bitmap->get_data();
                    if (!data || w <= 0 || h <= 0 || style.bitmap->get_bpp() != 4) continue;
                    const auto sample = [&](float v, int extent) {
                        if (!(std::isfinite)(v)) return 0;
                        if (style.wrap == WRAP_REPEAT) {
                            v = std::fmod(v, float(extent));
                            if (v < 0) v += extent;
                        }
                        return int(std::clamp(v, 0.f, float(extent-1)));
                    };
                    const auto u = sample((a.uv.m_x*wa+b.uv.m_x*wb+c.uv.m_x*wc)/area,w);
                    const auto v = sample((a.uv.m_y*wa+b.uv.m_y*wb+c.uv.m_y*wc)/area,h);
                    const auto* src = data + (size_t(v)*w+u)*4;
                    color = gameswf::rgba(src[0]*color.m_r/255,src[1]*color.m_g/255,
                                          src[2]*color.m_b/255,src[3]*color.m_a/255);
                    if (colorTransform) color = transform.transform(color);
                }
                auto& target = frame.bgra[index];
                if (overlay) {
                    // Source over a transparent layer: straight (non-premultiplied) colour and coverage.
                    const uint32_t ta = target >> 24, sa = color.m_a;
                    const uint32_t oa = sa + (ta * (255 - sa) + 127) / 255;
                    if (!oa) continue;
                    const auto over = [&](uint32_t channel, unsigned shift) {
                        const uint32_t below = ((target >> shift) & 255) * ta * (255 - sa) / 255;
                        return ((channel * sa + below + oa / 2) / oa) << shift;
                    };
                    target = (oa << 24) | over(color.m_r, 16) | over(color.m_g, 8) | over(color.m_b, 0);
                    continue;
                }
                // GL_TEXTURE1 COMBINE (GameSWF modes 3, 4, 13 with a texture): (rgb * a, a).
                const uint32_t sa = color.m_a;
                const auto source = [&](uint32_t channel) {
                    return blend.stage1Combine ? (channel * sa + 127) / 255 : channel;
                };
                const auto mix = [&](uint32_t channel, unsigned shift) {
                    const uint32_t s = source(channel), d = (target >> shift) & 255;
                    const uint32_t sum = s * blendFactor(blend.src, s, sa, d) + d * blendFactor(blend.dst, s, sa, d);
                    return std::min<uint32_t>(255, (sum + 127) / 255) << shift;
                };
                target = 0xff000000u | mix(color.m_r,16) | mix(color.m_g,8) | mix(color.m_b,0);
            }
        }
    }
};

MenuRaster::MenuRaster() : renderer(std::make_unique<Renderer>()) { gameswf::set_render_handler(renderer.get()); }
MenuRaster::~MenuRaster() { gameswf::set_render_handler(nullptr); }

Image MenuRaster::draw(gameswf::root& movie, const Image& background)
{
    renderer->frame = background;
    renderer->overlay = false;
    movie.display();
    return std::move(renderer->frame);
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
    renderer->frame = Image{width, height, std::vector<uint32_t>(size_t(width) * height)};
    renderer->overlay = true;
    movie.display();
    renderer->overlay = false;
    return std::move(renderer->frame);
}
