#include "retail_material.h"

#include <stdexcept>
#include <string>

void RetailMaterialState::refreshColorMaterial()
{
    const bool enabled = !(flags & 2) || (vertexColorControl & 1) || diffuse == ambient;
    if (enabled != bool(flags & 4)) dirtyFlags |= 1;
    if (enabled) flags |= 4;
    else flags &= ~std::uint32_t(4);
}

void RetailMaterialState::setFlag(std::uint32_t flag, bool value)
{
    // The original tests bit2 of the supplied flag, not equality with4. A
    // combined mask containing it takes this same special branch exclusively.
    if (flag & 4) {
        if (bool(vertexColorControl & 1) == value) return;
        if (value) vertexColorControl |= 1;
        else vertexColorControl &= ~std::uint32_t(1);
        refreshColorMaterial();
        return;
    }
    if (bool(flags & flag) == value) return;
    dirtyFlags |= (flag & 0x1f) ? 1 : 4;
    if (value) flags |= flag;
    else flags &= ~flag;
    if (flag & 2) refreshColorMaterial();
}

void RetailMaterialState::setColor(std::uint32_t color, std::uint32_t selector)
{
    std::uint32_t* target = nullptr;
    switch (selector) {
    case 0: target = &diffuse; break;
    case 1: target = &ambient; break;
    case 2: target = &specular; break;
    case 3: target = &emissive; break;
    default: return; // Original recognized mesh returns without a mutation.
    }
    if (*target == color) return;
    *target = color;
    dirtyFlags |= selector == 0 ? 8 : 4;
    if (selector < 2) refreshColorMaterial();
}

void RetailMaterialState::setAlpha(std::uint32_t alpha, std::uint32_t selector)
{
    if (selector == 0) setColor((diffuse & 0x00ffffff) | ((alpha & 0xff) << 24), 0);
}

bool RetailMaterialState::usesVertexColors(bool primaryStreamPresent) const
{
    return primaryStreamPresent && (!(flags & 2) || (vertexColorControl & 1));
}

std::array<float, 4> retailMaterialRgba(std::uint32_t color)
{
    return {float(color & 255) / 255, float((color >> 8) & 255) / 255,
            float((color >> 16) & 255) / 255, float(color >> 24) / 255};
}

std::uint32_t retailTextureFilter(std::uint8_t value)
{
    constexpr std::array<std::uint32_t, 6> filters{0x2600, 0x2601, 0x2700, 0x2701, 0x2702, 0x2703};
    if (value >= filters.size()) throw std::out_of_range("CCommonGLTexture::updateParameters 0x2ce9dd: no such texture filter.");
    return filters[value];
}

std::uint32_t retailTextureWrap(std::uint8_t value)
{
    constexpr std::array<std::uint32_t, 5> wraps{0x2901, 0x812f, 0x812f, 0x812f, 0x2901};
    if (value >= wraps.size()) throw std::out_of_range("CCommonGLTexture::updateParameters 0x2ce9dd: no such wrap mode.");
    return wraps[value];
}

RetailTextureParameters retailLoadedTextureParameters(std::uint32_t levels, bool compressedFile)
{
    if (!compressedFile)
        throw std::logic_error("CCommonGLTexture 0x2cfbbd: a 3D texture that is not a DDS file. The original draws it with mipmaps made "
                               "by the driver, which is not supported.");
    if (levels != 1)
        throw std::logic_error("CCommonGLTexture 0x2cf51d: a texture file with " + std::to_string(levels) +
                               " mip levels, which the original uploads incompletely, is not supported.");
    return {};
}

bool RetailMaterialState::cullsBackFaces() const
{
    if (flags & 0x400)
        throw std::logic_error("setBasicRenderStates 0x2c6661: an SMaterial that culls front faces (flag 0x400) has no pipeline.");
    return (flags & 0x200) != 0;
}

std::uint32_t RetailMaterialState::pipelineVariant(bool blended) const
{
    if (!(flags & 1))
        throw std::logic_error("setBasicRenderStates 0x2c6661: a flat shaded SMaterial (flag 1 clear) has no pipeline.");
    if (!blended && testsDepth() && !(flags & 0x100))
        throw std::logic_error("setBasicRenderStates 0x2c6661: an opaque SMaterial without the depth mask (flag 0x100) has no pipeline.");
    return (cullsBackFaces() ? 1u : 0u) | (testsDepth() ? 0u : 2u);
}
