#pragma once

// OG-752: OPENGANGSTAR_UI_COMPARE=<n> compares the 2D layers of every n-th frame of a run with the CPU reference
// (session_ui_reference.h): the device hands over the picture before the first layer and after each one
// (SessionUiRenderer::Readback::layers), the reference draws each layer over the device's picture below it. Automated runs only.

#include "session_ui_draws.h"
#include "session_ui_renderer.h"

#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <vector>

class SessionUiCompare {
public:
    SessionUiCompare(); // reads the variable; throws std::invalid_argument for anything but a positive number
    // Whether the next frame's layers are read back and given to `frame`.
    bool wanted() { return every && ++frames % every == 0; }
    // `dump` gets, for each layer, the frame in which it changed the most pixels so far: before it, the device's picture,
    // the reference's and their difference times 64. A layer with a pixel that sessionUiCheck cannot explain
    // throws std::runtime_error once its pictures are written.
    void frame(const SessionUiRenderer& renderer, const SessionUiDraws& draws,
               const std::function<void(const Image&, const std::string&)>& dump);
    // One line a layer on std::cout; nothing when no frame was compared.
    void report() const;

private:
    struct Layer {
        std::uint64_t frames = 0, changed = 0, one = 0, two = 0, more = 0, undecided = 0, otherSide = 0;
        unsigned most = 0;
        std::uint64_t largest = 0; // changed pixels of the frame that was dumped
    };
    std::uint64_t every = 0, frames = 0;
    std::map<std::string, Layer> layers;
};
