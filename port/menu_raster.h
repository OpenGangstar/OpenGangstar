#pragma once

#include "texture.h"

#include <memory>

namespace gameswf {
struct bitmap_info;
struct root;
}

gameswf::bitmap_info* makeMenuBitmap(Image image);

class MenuRaster {
public:
    MenuRaster();
    ~MenuRaster();
    Image draw(gameswf::root& movie, const Image& background);
    // The movie over a transparent width x height layer (alpha = coverage), for the in-game texts.
    Image drawOverlay(gameswf::root& movie, uint32_t width, uint32_t height);

private:
    struct Renderer;
    std::unique_ptr<Renderer> renderer;
};
