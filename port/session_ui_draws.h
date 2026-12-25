#pragma once

// OG-752 (HUD.md "The 2D layers on the graphics device"): what one frame's 2D layers draw, in their order: the driver's 2D
// quads (retail_sprite_globals.h), the triangles and masks of the GameSWF menu, and whole pictures (splash, intro movie).
// session_ui_renderer.h draws a list with Vulkan; session_ui_reference.h draws the same list on the CPU.

#include "retail_sprite_globals.h"
#include "texture.h"

#include <array>
#include <cmath>
#include <cstdint>
#include <memory>
#include <optional>
#include <stdexcept>
#include <vector>

// The pixels a draw samples. They stay where they are until the frame has been submitted (`owner` keeps them if nothing
// else does), and pixels with one identity never change.
struct SessionUiTexture {
    const std::uint32_t* texels = nullptr;
    std::uint32_t width = 0, height = 0;
    std::uint64_t identity = 0;
    bool bgra = true;    // Image's byte order; else RGBA (a GameSWF bitmap)
    bool linear = true;  // GL_LINEAR; else GL_NEAREST
    bool repeat = true;  // GL_REPEAT; else GL_CLAMP_TO_EDGE
    std::shared_ptr<const void> owner;
};

class SessionUiDraws final : public RetailDriver2DQuads {
public:
    // GL blend factors as glBlendFunc takes them. The surface has no alpha channel: a destination alpha is 1.
    struct Blend {
        std::uint32_t source = 0x302, destination = 0x303; // GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA
        bool operator==(const Blend& other) const
        {
            return source == other.source && destination == other.destination;
        }
    };
    // A triangle's corner: pixels of the picture from its top left corner, and texels.
    struct Point {
        float x = 0, y = 0, u = 0, v = 0;
    };
    // The fragment (r, g, b, a in 0..1): the texel, or 1 without a texture, times `multiply` plus `add`, clamped.
    // `premultiply` is the GameSWF material's second texture stage: rgb times alpha.
    struct Fill {
        std::optional<SessionUiTexture> texture;
        std::array<float, 4> multiply{1, 1, 1, 1}, add{};
        bool premultiply = false;
    };
    struct Triangles {
        Fill fill;
        Blend blend;
        std::size_t first = 0, count = 0; // points, three a triangle
        // Masks nest. A draw is seen where every one of the `masks` open ones is set; one that writes a mask makes mask
        // number masks + 1 there instead of painting.
        unsigned masks = 0;
        bool writesMask = false;
    };
    struct Op {
        enum Kind { quad, triangles, endMask } kind = quad;
        std::size_t index = 0; // of `quads` or `triangleDraws`; for endMask the masks left open
    };
    struct Layer {
        const char* name;
        std::size_t firstOp;
    };

    // The picture's size in pixels. `clear` is what lies below the first layer (BGRA), none for the 3D scene.
    void begin(std::uint32_t pictureWidth, std::uint32_t pictureHeight, std::optional<std::uint32_t> clear)
    {
        if (!pictureWidth || !pictureHeight) throw std::logic_error("SessionUiDraws::begin: a picture without a pixel.");
        width_ = pictureWidth;
        height_ = pictureHeight;
        clear_ = clear;
        quads_.clear();
        triangles_.clear();
        points_.clear();
        ops_.clear();
        layers_.clear();
        openMasks = 0;
    }
    std::uint32_t width() const { return width_; }
    std::uint32_t height() const { return height_; }
    const std::optional<std::uint32_t>& clear() const { return clear_; }
    void setClear(std::optional<std::uint32_t> color) { clear_ = color; }

    // The draws from here on belong to layer `name` (a literal), until the next one.
    void layer(const char* name) { layers_.push_back({name, ops_.size()}); }

    void add(const RetailDriver2DQuad& quad) override
    {
        ops_.push_back({Op::quad, quads_.size()});
        quads_.push_back(quad);
    }

    // GPUs place a corner on a grid of 1/256 pixel (VkPhysicalDeviceLimits::subPixelPrecisionBits, 8). The points are put
    // on it here, so that every rasteriser covers the same pixels.
    static float onGrid(float value)
    {
        constexpr float most = 1 << 20;
        if (!(value > -most)) return -most;
        if (!(value < most)) return most;
        return static_cast<float>(std::floor(double(value) * 256.0 + 0.5) / 256.0);
    }
    // Starts a draw; `triangle` adds to it.
    void beginTriangles(Fill fill, Blend blend, bool writesMask = false)
    {
        ops_.push_back({Op::triangles, triangles_.size()});
        Triangles draw;
        draw.fill = std::move(fill);
        draw.blend = blend;
        draw.first = points_.size();
        draw.masks = openMasks;
        draw.writesMask = writesMask;
        triangles_.push_back(std::move(draw));
    }
    void triangle(Point a, Point b, Point c)
    {
        for (auto* point : {&a, &b, &c}) {
            if (!std::isfinite(point->x) || !std::isfinite(point->y) || !std::isfinite(point->u) || !std::isfinite(point->v))
                return;
            point->x = onGrid(point->x);
            point->y = onGrid(point->y);
        }
        points_.insert(points_.end(), {a, b, c});
        triangles_.back().count += 3;
    }
    // The mask that the draws with writesMask made is closed: it now limits the draws that follow.
    void maskWritten() { ++openMasks; }
    void endMask()
    {
        if (!openMasks) return;
        ops_.push_back({Op::endMask, --openMasks});
    }
    unsigned masks() const { return openMasks; }

    // A rectangle of whole pixels in one colour (BGRA, opaque).
    void fillRectangle(int left, int top, int right, int bottom, std::uint32_t color)
    {
        Fill fill;
        for (int channel = 0; channel < 3; ++channel)
            fill.multiply[channel] = float((color >> (16 - 8 * channel)) & 255) / 255.f;
        beginTriangles(std::move(fill), {1, 0});
        rectangle(float(left), float(top), float(right), float(bottom), {});
    }
    // The texels `from` (left, top, right, bottom; the whole image without it) over a rectangle, GL_LINEAR, with their alpha
    // times `opacity`. `repeat` is GL_REPEAT, else GL_CLAMP_TO_EDGE.
    void image(const Image& pixels, float left, float top, float right, float bottom, float opacity, bool blended,
               const std::optional<std::array<float, 4>>& from = std::nullopt, bool repeat = false)
    {
        Fill fill;
        fill.texture = SessionUiTexture{pixels.bgra.data(), pixels.width, pixels.height, pixels.identity.value(), true, true,
                                        repeat, nullptr};
        fill.multiply[3] = opacity;
        beginTriangles(std::move(fill), blended ? Blend{} : Blend{1, 0});
        rectangle(left, top, right, bottom, from.value_or(std::array<float, 4>{0, 0, float(pixels.width), float(pixels.height)}));
    }

    const std::vector<RetailDriver2DQuad>& quads() const { return quads_; }
    const std::vector<Triangles>& triangleDraws() const { return triangles_; }
    const std::vector<Point>& points() const { return points_; }
    const std::vector<Op>& ops() const { return ops_; }
    const std::vector<Layer>& layers() const { return layers_; }
    // The end of layer `index`'s draws in ops().
    std::size_t layerEnd(std::size_t index) const
    {
        return index + 1 < layers_.size() ? layers_[index + 1].firstOp : ops_.size();
    }

private:
    void rectangle(float left, float top, float right, float bottom, const std::array<float, 4>& texels)
    {
        const auto [u0, v0, u1, v1] = texels;
        triangle({left, top, u0, v0}, {right, top, u1, v0}, {left, bottom, u0, v1});
        triangle({right, top, u1, v0}, {right, bottom, u1, v1}, {left, bottom, u0, v1});
    }

    std::uint32_t width_ = 0, height_ = 0;
    std::optional<std::uint32_t> clear_;
    std::vector<RetailDriver2DQuad> quads_;
    std::vector<Triangles> triangles_;
    std::vector<Point> points_;
    std::vector<Op> ops_;
    std::vector<Layer> layers_;
    unsigned openMasks = 0;
};
