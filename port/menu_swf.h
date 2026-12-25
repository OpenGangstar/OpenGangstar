#pragma once

#include "texture.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

class IFileStream;

struct SwfBitmap {
    std::string texture;
    int32_t x;
    int32_t y;
    int32_t right;
    int32_t bottom;
    int32_t textureX;
    int32_t textureY;
    bool repeats; // fill type 0x42, else 0x43 (clipped)
};

struct SwfSplash {
    uint32_t width;
    uint32_t height;
    SwfBitmap show;
    SwfBitmap background;
    SwfBitmap outgoing;
    double frameMs;
    std::vector<uint16_t> opacities;
    std::map<uint16_t, std::string> exports;
};

SwfSplash readSwfSplash(IFileStream& file);

// OG-755: a bitmap of the splash as the movie draws it: its whole texture, laid over the shape's rectangle on the stage. GL
// filters across the rectangle's edge into the texels that lie next to it in the texture.
struct SplashLayer {
    Image texture;
    SwfBitmap shape;
};

struct SplashFrames {
    uint32_t width, height; // the stage's
    Image show, background; // the stage's pixels, on black: the window's size, and what the menu smokes draw the menu over
    SplashLayer showLayer, backgroundLayer, outgoingLayer;
    double frameMs;
    std::vector<uint16_t> opacities;
    std::map<uint16_t, std::string> exports;
};
