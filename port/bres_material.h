#pragma once

// The materials of a BRES scene: the original material type, the texture transforms and the source table.

#include "retail_material.h"

#include <array>
#include <cstdint>
#include <string>
#include <vector>

enum class CityMaterialMode : uint32_t {
    solid = 0, lightmap = 3, reflection = 12, additive = 13,
    alphaChannel = 14, alphaReference = 15, transparentReflection = 17,
    textureVertexAlpha = 25
};

// Decoded scalar selectors, not the pointer-containing original SMaterial layout.
struct CityMaterialSelection {
    bool reflectionImage;
    uint32_t sourceTransparency;
    bool additive;
    uint8_t effectTransparency;
    float opacity;
    uint8_t lightmap;
};

CityMaterialMode selectCityMaterialMode(const CityMaterialSelection& selection);
CityMaterialMode cityParticleMaterialMode(CityMaterialMode mode);
bool cityMaterialModeSupported(CityMaterialMode mode);
bool cityMaterialTransparent(CityMaterialMode mode);

using CityTextureTransform = std::array<float, 6>;
inline constexpr CityTextureTransform cityIdentityTextureTransform{1, 0, 0, 0, 1, 0};
CityTextureTransform cityTextureTransform(float rotation, const std::array<float, 2>& translation,
                                         const std::array<float, 2>& scale);
enum class CityStageOneAlpha { textureTimesPrevious, previousSquared };

struct CityMaterialStageState {
    CityStageOneAlpha alpha = CityStageOneAlpha::textureTimesPrevious;
    void bind(CityMaterialMode mode);
};

struct CityMaterial {
    RetailMaterialState state;
    std::string texture;
    CityMaterialMode mode = CityMaterialMode::solid;
    std::vector<std::string> additionalTextures;
    std::array<CityTextureTransform, 2> textureTransforms{
        cityIdentityTextureTransform, cityIdentityTextureTransform};
};

// Literal source-table order, including duplicate/case-colliding UIDs. The
// renderer's compatibility map remains a separate name lookup.
struct CityMaterialSource {
    std::string uid;
    CityMaterial material;
    // OG-246: the bound SEffect's UID (SMaterial+24 -> SEffect+0), which IRootSceneNode::getLibraryEffect
    // 0x2b34a5 matches (CMaterial+0x1c -> +0x18 -> +0).
    std::string effectUid;
};
