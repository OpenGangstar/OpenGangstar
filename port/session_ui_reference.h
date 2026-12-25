#pragma once

// OG-752: a SessionUiDraws list drawn on the CPU by the rules of OpenGL ES 1.x: the reference that the tests and
// OPENGANGSTAR_UI_COMPARE hold session_ui_renderer.h's pictures against. The game shows nothing that is drawn here, except
// the city game's caption layer (MenuRuntime::drawTexts), which goes with that game.

#include "session_ui_draws.h"

#include <array>
#include <cstddef>
#include <cstdint>
#include <vector>

// Where, and by how much, a GPU's picture may differ from the reference.
struct SessionUiTolerance {
    // Steps of 255 a channel, from the rounding of each draw.
    RetailRoundingSteps rounding;
    // The pixels that a GPU may decide the other way: those whose centre lies within 1/128 pixel of an edge of a quad that
    // goes through its rasteriser (which rounds the corners to a grid), and those of a GL_NEAREST texture whose coordinate is
    // within 1/2048 texel of where the next texel begins (it interpolates in single precision).
    std::vector<bool> undecided;
    // Given, not made: -1, 0 or 1. Moves the undecided edges and borders in x and y just past the pixels they may miss.
    std::array<double, 2> side{};
};
// The draws [first, last) of `draws.ops()` over `frame`, which has the list's size.
void sessionUiRasterize(const SessionUiDraws& draws, std::size_t first, std::size_t last, Image& frame,
                        SessionUiTolerance* tolerance = nullptr);
inline void sessionUiRasterize(const SessionUiDraws& draws, Image& frame)
{
    sessionUiRasterize(draws, 0, draws.ops().size(), frame);
}

// A GPU's picture `after` the draws [first, last) over its picture `before` them, held against the reference.
struct SessionUiDifference {
    Image reference;
    std::uint64_t changed = 0;                // pixels that the reference changes
    std::uint64_t one = 0, two = 0, more = 0; // pixels off by so many steps, all within the tolerance
    unsigned most = 0;
    std::uint64_t undecided = 0, otherSide = 0; // undecided pixels, and the ones that the GPU decided the other way
    // Pixels that neither the rounding nor another decision explains.
    std::uint64_t wrong = 0;
    unsigned wrongBy = 0;
    std::size_t wrongAt = 0; // the first of them
};
SessionUiDifference sessionUiCheck(const SessionUiDraws& draws, std::size_t first, std::size_t last, const Image& before,
                                   const Image& after);

// The list's triangles over a transparent layer: straight colour and coverage. Throws for a blend other than the normal one,
// which such a layer cannot hold.
Image sessionUiRasterizeLayer(const SessionUiDraws& draws);
