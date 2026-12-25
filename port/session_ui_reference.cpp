#include "session_ui_reference.h"

#include <algorithm>
#include <cmath>
#include <stdexcept>
#include <string>

namespace {
using Colour = std::array<double, 4>; // r, g, b, a in 0..1

// glBlendFunc's factor for one channel.
double blendFactor(std::uint32_t factor, double source, double alpha, double destination)
{
    switch (factor) {
    case 0: return 0;                   // GL_ZERO
    case 1: return 1;                   // GL_ONE
    case 0x300: return source;          // GL_SRC_COLOR
    case 0x301: return 1 - source;      // GL_ONE_MINUS_SRC_COLOR
    case 0x302: return alpha;           // GL_SRC_ALPHA
    case 0x303: return 1 - alpha;       // GL_ONE_MINUS_SRC_ALPHA
    case 0x304: return 1;               // GL_DST_ALPHA
    case 0x305: return 0;               // GL_ONE_MINUS_DST_ALPHA
    case 0x306: return destination;     // GL_DST_COLOR
    case 0x307: return 1 - destination; // GL_ONE_MINUS_DST_COLOR
    default: throw std::runtime_error("The GameSWF raster has no blend factor " + std::to_string(factor));
    }
}

// How much of a difference in the destination a blend keeps in one channel: the derivative of its result.
double keptBy(const SessionUiDraws::Blend& blend, double source, double alpha, double destination)
{
    const auto slope = [](std::uint32_t factor) { return factor == 0x306 ? 1 : factor == 0x307 ? -1 : 0; };
    return std::abs(source * slope(blend.source) + destination * slope(blend.destination) +
                    blendFactor(blend.destination, source, alpha, destination));
}

std::uint32_t byteOf(double value) { return static_cast<std::uint32_t>(std::lround(std::clamp(value, 0.0, 1.0) * 255.0)); }

Colour texelAt(const SessionUiTexture& texture, std::int64_t x, std::int64_t y)
{
    const auto word = texture.texels[static_cast<std::size_t>(y) * texture.width + static_cast<std::size_t>(x)];
    const auto channel = [word](unsigned shift) { return double((word >> shift) & 255u) / 255.0; };
    return texture.bgra ? Colour{channel(16), channel(8), channel(0), channel(24)}
                        : Colour{channel(0), channel(8), channel(16), channel(24)};
}

std::int64_t wrapped(std::int64_t index, std::int64_t size, bool repeat)
{
    return repeat ? ((index % size) + size) % size : std::clamp<std::int64_t>(index, 0, size - 1);
}

// A coordinate on the border of two texels is the second one's, however it was rounded (session_ui.frag).
constexpr double nearestNudge = 1.0 / 1024;
// A GPU puts a pixel whose centre is closer than this to an edge that is not on its grid on either side (in pixels).
constexpr double edgeMargin = 1.0 / 128;

// `side`: a GL_NEAREST coordinate is taken by this much more, in texels.
Colour sample(const SessionUiTexture& texture, double u, double v, const std::array<double, 2>& side)
{
    const std::int64_t width = texture.width, height = texture.height;
    if (!texture.linear) {
        const auto texel = [](double at) { return static_cast<std::int64_t>(std::floor(at + nearestNudge)); };
        return texelAt(texture, wrapped(texel(u + side[0]), width, texture.repeat),
                       wrapped(texel(v + side[1]), height, texture.repeat));
    }
    const double x = u - 0.5, y = v - 0.5;
    const auto column = static_cast<std::int64_t>(std::floor(x)), row = static_cast<std::int64_t>(std::floor(y));
    const double alpha = x - double(column), beta = y - double(row);
    Colour out{};
    for (int j = 0; j < 2; ++j)
        for (int i = 0; i < 2; ++i) {
            const auto texel = texelAt(texture, wrapped(column + i, width, texture.repeat),
                                       wrapped(row + j, height, texture.repeat));
            const double weight = (i ? alpha : 1 - alpha) * (j ? beta : 1 - beta);
            for (std::size_t channel = 0; channel < 4; ++channel) out[channel] += texel[channel] * weight;
        }
    return out;
}

// Calls paint(pixel index, u, v) for the pixels whose centres the triangle covers: the ones inside, and of those on an
// edge the ones on a top or a left edge. The points are on the grid of 1/256 pixel, so the edges are exact.
template <class Paint>
void cover(const SessionUiDraws::Point* point, std::uint32_t width, std::uint32_t height, const Paint& paint)
{
    struct Corner {
        std::int64_t x, y;
        double u, v;
    };
    std::array<Corner, 3> p;
    for (std::size_t i = 0; i < 3; ++i)
        p[i] = {std::llround(double(point[i].x) * 256), std::llround(double(point[i].y) * 256), point[i].u, point[i].v};
    const auto edge = [](const Corner& a, const Corner& b, std::int64_t x, std::int64_t y) {
        return (b.x - a.x) * (y - a.y) - (b.y - a.y) * (x - a.x);
    };
    auto area = edge(p[0], p[1], p[2].x, p[2].y);
    if (!area) return;
    if (area < 0) {
        std::swap(p[1], p[2]);
        area = -area;
    }
    const auto topLeft = [](const Corner& a, const Corner& b) { return a.y > b.y || (a.y == b.y && a.x < b.x); };
    const std::array<bool, 3> takes{topLeft(p[1], p[2]), topLeft(p[2], p[0]), topLeft(p[0], p[1])};
    const auto [minX, maxX] = std::minmax({p[0].x, p[1].x, p[2].x});
    const auto [minY, maxY] = std::minmax({p[0].y, p[1].y, p[2].y});
    const auto pixel = [](std::int64_t at, std::uint32_t limit) {
        return std::clamp<std::int64_t>(at >= 0 ? at / 256 : -1, 0, limit);
    };
    const auto lastColumn = pixel(maxX + 256, width), lastRow = pixel(maxY + 256, height);
    const auto firstColumn = pixel(minX, width);
    // What each edge function changes from one column to the next.
    const std::array<std::int64_t, 3> step{(p[1].y - p[2].y) * 256, (p[2].y - p[0].y) * 256, (p[0].y - p[1].y) * 256};
    for (auto row = pixel(minY, height); row < lastRow; ++row) {
        const auto x = firstColumn * 256 + 128, y = row * 256 + 128;
        const std::array<std::int64_t, 3> start{edge(p[1], p[2], x, y), edge(p[2], p[0], x, y), edge(p[0], p[1], x, y)};
        // The row's columns [from, to), counted from the first one, at which no edge function is less than its least value.
        std::int64_t from = 0, to = lastColumn - firstColumn;
        for (std::size_t i = 0; i < 3; ++i) {
            const auto over = start[i] - (takes[i] ? 0 : 1);
            if (step[i] > 0) from = std::max(from, over >= 0 ? 0 : (-over + step[i] - 1) / step[i]);
            else if (step[i] < 0) to = std::min(to, over < 0 ? 0 : over / -step[i] + 1);
            else if (over < 0) to = 0;
        }
        const auto index = static_cast<std::size_t>(row) * width + static_cast<std::size_t>(firstColumn);
        for (auto column = from; column < to; ++column) {
            const double a = double(start[0] + step[0] * column), b = double(start[1] + step[1] * column),
                         c = double(start[2] + step[2] * column);
            paint(index + static_cast<std::size_t>(column), (p[0].u * a + p[1].u * b + p[2].u * c) / double(area),
                  (p[0].v * a + p[1].v * b + p[2].v * c) / double(area));
        }
    }
}

Colour fragment(const SessionUiDraws::Fill& fill, double u, double v, const std::array<double, 2>& side = {})
{
    auto color = fill.texture ? sample(*fill.texture, u, v, side) : Colour{1, 1, 1, 1};
    for (std::size_t channel = 0; channel < 4; ++channel)
        color[channel] = std::clamp(color[channel] * fill.multiply[channel] + fill.add[channel], 0.0, 1.0);
    if (fill.premultiply)
        for (std::size_t channel = 0; channel < 3; ++channel) color[channel] *= color[3];
    return color;
}

// The masks that are open while a list is drawn.
struct Masks {
    std::vector<std::uint8_t> level; // how many of them, counted from the outermost, are set at a pixel
    explicit Masks(std::size_t pixels) : level(pixels) {}
    // The draw paints at this pixel (or, for one that writes a mask, has set it now).
    bool take(const SessionUiDraws::Triangles& draw, std::size_t index)
    {
        if (level[index] != draw.masks) return false;
        if (draw.writesMask) ++level[index];
        return !draw.writesMask;
    }
    void end(std::size_t left)
    {
        for (auto& at : level)
            if (at > left) at = static_cast<std::uint8_t>(left);
    }
};

void markEdges(const RetailDriver2DQuad& quad, std::uint32_t width, std::uint32_t height, std::vector<bool>& edges)
{
    if (quad.wholePixels()) return;
    const auto points = retailDriver2DWindowCorners(quad, width, height);
    // The outline x1y1, x2y1, x2y2, x1y2 and the diagonal that the two triangles share.
    const std::array<std::array<std::size_t, 2>, 5> lines{{{3, 1}, {1, 0}, {0, 2}, {2, 3}, {1, 2}}};
    for (const auto& [from, to] : lines) {
        const auto [ax, ay] = points[from];
        const auto [bx, by] = points[to];
        const double dx = bx - ax, dy = by - ay, length = std::hypot(dx, dy);
        if (!(length > 0)) continue;
        const auto range = [](double a, double b, std::uint32_t limit) {
            return std::array<std::int64_t, 2>{std::clamp<std::int64_t>(std::int64_t(std::min(a, b)) - 1, 0, limit),
                                               std::clamp<std::int64_t>(std::int64_t(std::max(a, b)) + 2, 0, limit)};
        };
        const auto [x0, x1] = range(ax, bx, width);
        const auto [y0, y1] = range(ay, by, height);
        for (auto y = y0; y < y1; ++y)
            for (auto x = x0; x < x1; ++x)
                if (std::abs(dx * (double(y) + 0.5 - ay) - dy * (double(x) + 0.5 - ax)) <= edgeMargin * length)
                    edges[static_cast<std::size_t>(y) * width + static_cast<std::size_t>(x)] = true;
    }
}

// Moves the quad's edges by `side` along its own two directions, half as far again as `edgeMargin`. The texels stay where they are.
void moveEdges(RetailDriver2DQuad& quad, std::uint32_t width, std::uint32_t height, const std::array<double, 2>& side)
{
    const auto points = retailDriver2DWindowCorners(quad, width, height);
    const auto old = quad;
    // Corner 3 is (x1, y1), 1 (x2, y1) and 2 (x1, y2).
    const auto units = [&](std::size_t to, float length) {
        const double pixels = std::hypot(points[to][0] - points[3][0], points[to][1] - points[3][1]);
        return pixels > 0 ? edgeMargin * 1.5 * length / pixels : 0.0;
    };
    const double x = side[0] * units(1, old.corners[1].x - old.corners[3].x), y = side[1] * units(2, old.corners[2].y - old.corners[3].y);
    if (old.corners[0].x == old.corners[3].x || old.corners[0].y == old.corners[3].y) return;
    for (auto& corner : quad.corners) {
        const auto texel = retailDriver2DTexturePlace(old, corner.x + x, corner.y + y);
        corner.x += static_cast<float>(x);
        corner.y += static_cast<float>(y);
        corner.u = static_cast<float>(texel[0]);
        corner.v = static_cast<float>(texel[1]);
    }
}

void checkFrame(const SessionUiDraws& draws, const Image& frame)
{
    if (frame.width != draws.width() || frame.height != draws.height() ||
        frame.bgra.size() != std::size_t(frame.width) * frame.height)
        throw std::logic_error("sessionUiRasterize: the frame has another size than the list.");
}
} // namespace

void sessionUiRasterize(const SessionUiDraws& draws, std::size_t first, std::size_t last, Image& frame, SessionUiTolerance* tolerance)
{
    checkFrame(draws, frame);
    auto* rounding = tolerance ? &tolerance->rounding : nullptr;
    // Half as far again as a pixel may be from the border that makes it undecided.
    const std::array<double, 2> side = tolerance ? tolerance->side : std::array<double, 2>{};
    const std::array<double, 2> texels{side[0] * nearestNudge * 0.75, side[1] * nearestNudge * 0.75};
    if (tolerance) {
        tolerance->undecided.assign(frame.bgra.size(), false);
        rounding->steps.assign(frame.bgra.size(), 0);
    }
    Masks masks(frame.bgra.size());
    for (auto i = first; i < last; ++i) {
        const auto& op = draws.ops().at(i);
        if (op.kind == SessionUiDraws::Op::endMask) {
            masks.end(op.index);
            continue;
        }
        if (op.kind == SessionUiDraws::Op::quad) {
            auto quad = draws.quads()[op.index];
            if (tolerance) markEdges(quad, frame.width, frame.height, tolerance->undecided);
            if ((side[0] || side[1]) && !quad.wholePixels()) moveEdges(quad, frame.width, frame.height, side);
            retailDriver2DRasterize(quad, frame, rounding);
            continue;
        }
        const auto& draw = draws.triangleDraws()[op.index];
        const bool nearest = tolerance && draw.fill.texture && !draw.fill.texture->linear;
        const auto undecided = [](double coordinate) {
            return std::abs(coordinate + nearestNudge - std::round(coordinate + nearestNudge)) < nearestNudge / 2;
        };
        for (std::size_t at = 0; at < draw.count; at += 3)
            cover(draws.points().data() + draw.first + at, frame.width, frame.height,
                  [&](std::size_t index, double u, double v) {
                      if (!masks.take(draw, index)) return;
                      if (nearest && (undecided(u) || undecided(v))) tolerance->undecided[index] = true;
                      const auto color = fragment(draw.fill, u, v, texels);
                      auto& pixel = frame.bgra[index];
                      std::uint32_t written = 0xff000000u;
                      double kept = 0;
                      for (unsigned channel = 0; channel < 3; ++channel) {
                          const unsigned shift = 16 - 8 * channel;
                          const double s = color[channel], d = double((pixel >> shift) & 255u) / 255.0;
                          written |= byteOf(s * blendFactor(draw.blend.source, s, color[3], d) +
                                            d * blendFactor(draw.blend.destination, s, color[3], d))
                                     << shift;
                          if (rounding) kept = std::max(kept, keptBy(draw.blend, s, color[3], d));
                      }
                      pixel = written;
                      if (rounding) rounding->drawn(index, kept);
                  });
    }
}

SessionUiDifference sessionUiCheck(const SessionUiDraws& draws, std::size_t first, std::size_t last, const Image& before,
                                   const Image& after)
{
    checkFrame(draws, after);
    SessionUiDifference out;
    out.reference = before;
    SessionUiTolerance tolerance;
    sessionUiRasterize(draws, first, last, out.reference, &tolerance);
    const auto channel = [](std::uint32_t pixel, unsigned shift) { return int((pixel >> shift) & 255u); };
    std::vector<std::size_t> otherSide;
    const auto wrong = [&](std::size_t at, unsigned off) {
        if (!out.wrong++) out.wrongAt = at;
        out.wrongBy = std::max(out.wrongBy, off);
    };
    for (std::size_t at = 0; at < before.bgra.size(); ++at) {
        const auto expected = out.reference.bgra[at], drawn = after.bgra[at];
        out.changed += expected != before.bgra[at];
        out.undecided += tolerance.undecided[at];
        if (((expected ^ drawn) & 0xffffffu) == 0) continue;
        unsigned off = 0;
        for (unsigned shift = 0; shift < 24; shift += 8)
            off = std::max(off, unsigned(std::abs(channel(expected, shift) - channel(drawn, shift))));
        if (off > tolerance.rounding.steps[at]) {
            if (tolerance.undecided[at]) otherSide.push_back(at);
            else wrong(at, off);
            continue;
        }
        out.most = std::max(out.most, off);
        ++(off == 1 ? out.one : off == 2 ? out.two : out.more);
    }
    out.otherSide = otherSide.size();
    if (otherSide.empty()) return out;
    // What the pixel is when the edge or the border falls on its other side, for the sides it may have: the device's colour
    // lies among these.
    struct Range {
        std::array<int, 3> low, high;
        int steps;
    };
    std::vector<Range> ranges;
    const auto take = [&](const Image& picture, const SessionUiTolerance& of) {
        for (std::size_t i = 0; i < otherSide.size(); ++i)
            for (unsigned c = 0; c < 3; ++c) {
                const int value = channel(picture.bgra[otherSide[i]], 8 * c);
                ranges[i].low[c] = std::min(ranges[i].low[c], value);
                ranges[i].high[c] = std::max(ranges[i].high[c], value);
                ranges[i].steps = std::max(ranges[i].steps, int(of.rounding.steps[otherSide[i]]));
            }
    };
    ranges.assign(otherSide.size(), {{255, 255, 255}, {0, 0, 0}, 0});
    take(out.reference, tolerance);
    for (const auto& side : {std::array<double, 2>{-1, -1}, {1, -1}, {-1, 1}, {1, 1}}) {
        auto picture = before;
        SessionUiTolerance moved;
        moved.side = side;
        sessionUiRasterize(draws, first, last, picture, &moved);
        take(picture, moved);
    }
    for (std::size_t i = 0; i < otherSide.size(); ++i) {
        int off = 0;
        for (unsigned c = 0; c < 3; ++c) {
            const int drawn = channel(after.bgra[otherSide[i]], 8 * c);
            off = std::max({off, ranges[i].low[c] - drawn, drawn - ranges[i].high[c]});
        }
        if (off > ranges[i].steps) wrong(otherSide[i], unsigned(off));
    }
    return out;
}

Image sessionUiRasterizeLayer(const SessionUiDraws& draws)
{
    Image layer{draws.width(), draws.height(), std::vector<std::uint32_t>(std::size_t(draws.width()) * draws.height())};
    Masks masks(layer.bgra.size());
    for (const auto& op : draws.ops()) {
        if (op.kind == SessionUiDraws::Op::endMask) {
            masks.end(op.index);
            continue;
        }
        if (op.kind == SessionUiDraws::Op::quad)
            throw std::logic_error("sessionUiRasterizeLayer: a quad of the 2D driver on the caption layer.");
        const auto& draw = draws.triangleDraws()[op.index];
        const bool solid = draw.blend == SessionUiDraws::Blend{1, 0}; // the frame round a focused button
        if (!draw.writesMask && !solid && (!(draw.blend == SessionUiDraws::Blend{}) || draw.fill.premultiply))
            throw std::runtime_error("A GameSWF blend mode other than normal reached the in-game text layer, whose "
                                     "straight-alpha composition cannot represent it (MATERIAL_RENDERERS.md)");
        // The same colour at every pixel of a draw without a texture.
        const auto plain = draw.fill.texture ? Colour{} : fragment(draw.fill, 0, 0);
        const auto opaque = [](const Colour& color) {
            return 0xff000000u | byteOf(color[0]) << 16 | byteOf(color[1]) << 8 | byteOf(color[2]);
        };
        const auto plainWord = opaque(plain);
        for (std::size_t at = 0; at < draw.count; at += 3)
            cover(draws.points().data() + draw.first + at, layer.width, layer.height,
                  [&](std::size_t index, double u, double v) {
                      if (!masks.take(draw, index)) return;
                      const auto color = draw.fill.texture ? fragment(draw.fill, u, v) : plain;
                      auto& pixel = layer.bgra[index];
                      const double alpha = solid ? 1.0 : color[3];
                      if (alpha <= 0) return;
                      if (alpha >= 1) {
                          pixel = draw.fill.texture ? opaque(color) : plainWord;
                          return;
                      }
                      const double below = double(pixel >> 24) / 255.0;
                      const double cover = alpha + below * (1 - alpha);
                      std::uint32_t written = byteOf(cover) << 24;
                      for (unsigned channel = 0; channel < 3; ++channel) {
                          const unsigned shift = 16 - 8 * channel;
                          const double d = double((pixel >> shift) & 255u) / 255.0;
                          written |= byteOf((color[channel] * alpha + d * below * (1 - alpha)) / cover) << shift;
                      }
                      pixel = written;
                  });
    }
    return layer;
}
