#pragma once

#include "texture.h"

#include <memory>

namespace gameswf {
struct bitmap_info;
struct root;
}

class RetailMaterialRenderer;
class RetailMaterialRendererRegistry;

gameswf::bitmap_info* makeMenuBitmap(Image image);

class SessionUiDraws;

// GameSWF's render handler. It draws nothing itself: a movie's triangles, bitmaps and masks go into the frame's 2D list
// (session_ui_draws.h), which the graphics device draws. `draw` and `drawOverlay` hand such a list to the CPU reference.

class MenuRaster {
public:
    MenuRaster();
    ~MenuRaster();
    // The movie stretched over the list's picture, as root::display maps its stage to the viewport.
    void record(gameswf::root& movie, SessionUiDraws& draws);
    Image draw(gameswf::root& movie, const Image& background);
    // The movie over a transparent width x height layer (alpha = coverage), for the in-game texts.
    Image drawOverlay(gameswf::root& movie, uint32_t width, uint32_t height);
    // OG-288: the driver's MaterialRenderer registry the renderer built (createMaterialRenderers, then the GameSWF
    // render handler at id 27) and that handler; the application world borrows both (one registry).
    RetailMaterialRendererRegistry& materialRenderers();
    const std::shared_ptr<RetailMaterialRenderer>& gameSwfMaterialRenderer() const;

private:
    struct Renderer;
    std::unique_ptr<Renderer> renderer;
};
