#pragma once

#include <array>
#include <cstdint>
#include <tuple>

// Native mutable scalar state, not the original pointer-containing SMaterial
// layout. Texture ownership/matrices and prepared source decoding are separate.
// Packed colors retain the original literal byte0/1/2/3 RGBA interpretation.
struct RetailMaterialState {
    std::uint32_t vertexColorControl = 1; // Original word0; public flag4 changes bit0.
    std::uint32_t flags = 0x387;          // Original flags40, a different namespace.
    std::uint32_t ambient = 0xffffffff, emissive = 0, specular = 0xffffffff;
    std::uint32_t diffuse = 0xffffffff;   // Original current color at material+84.
    std::uint32_t dirtyFlags = 0xfc;

    void setFlag(std::uint32_t flag, bool value);
    // Per-material leaves only. The owning scene performs the original
    // recognized-mesh material0 selection or child traversal, not this state.
    void setColor(std::uint32_t color, std::uint32_t selector);
    void setAlpha(std::uint32_t alpha, std::uint32_t selector);
    // Original setupArrays branch when the renderer requests color attribute4.
    // A caller that does not request it must preserve its actual current color.
    bool usesVertexColors(bool primaryStreamPresent) const;
    // OG-754: the culling of CCommonGLDriver::setBasicRenderStates 0x2c6661 (0x2c67c4..0x2c6a7e): GL_BACK for 0x200 alone, off
    // without 0x200 and 0x400. No material of the game culls front faces (0x400): that throws.
    bool cullsBackFaces() const;
    // GL_DEPTH_TEST of the same function: flag 0x80. The blood splash (Character::showBloodSplash 0x2f3182) and the Lock's
    // arrow (0x2fd079) clear it. GL writes no depth without the test, whatever the depth mask is.
    bool testsDepth() const { return (flags & 0x80) != 0; }
    // The pipeline of a material type for these flags: bit 0 culls back faces, bit 1 draws without the depth test.
    // `blended` types never write depth (setBasicRenderStates clears the mask for them). A state no pipeline has throws:
    // flat shading (flag 1 clear) and an unblended, depth-tested material that writes no depth (flag 0x100 clear).
    std::uint32_t pipelineVariant(bool blended) const;

private:
    void refreshColorMaterial();
};

std::array<float, 4> retailMaterialRgba(std::uint32_t originalColor);

// OG-758: the four ITexture bytes that CCommonGLTexture::updateParameters 0x2ce9dd sends with glTexParameteri. The LOD bias
// (+0x2c) is stored too, but no code sends it, and the game asks for no anisotropic filtering.
struct RetailTextureParameters {
    std::uint8_t minFilter = 1, magFilter = 1; // +0x24, +0x25
    std::uint8_t wrapS = 0, wrapT = 0;         // +0x26, +0x27
    bool operator<(const RetailTextureParameters& other) const
    {
        return std::tie(minFilter, magFilter, wrapS, wrapT) < std::tie(other.minFilter, other.magFilter, other.wrapS, other.wrapT);
    }
};
// The GL values of the tables 0x412f6c (filters) and 0x412f84 (wrap modes). An index outside them throws.
std::uint32_t retailTextureFilter(std::uint8_t value);
std::uint32_t retailTextureWrap(std::uint8_t value);
// What loading leaves on a 3D texture. Every texture file of the 3D scene is a compressed (DDS) file with one mip level:
// GL_LINEAR both ways (constructor 0x2cf51d). Two other kinds do not exist in the game's data and throw:
// - more levels: the original asks for GL_LINEAR_MIPMAP_NEAREST but uploads level 0 alone (loadATCTexture 0x2ce4c5), an
//   incomplete texture;
// - other formats (BMP, PNG, a real TGA): the original lets the driver make mipmaps and uses GL_LINEAR_MIPMAP_NEAREST.
RetailTextureParameters retailLoadedTextureParameters(std::uint32_t levels, bool compressedFile);
