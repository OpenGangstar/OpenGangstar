#include "bres_material.h"
#include "bres_reader.h"
#include "bres_texture.h"
#include "retail_material_renderer.h"

#include <cmath>
#include <cstdint>
#include <string>
#include <utility>
#include <vector>

void readMaterials(const BresReader& bres, CityScene& scene)
{
    const auto root = scene.rootOffset;
    const auto imageCount = bres.word(root + 52);
    const auto imageTable = bres.word(root + 56);
    const auto effectCount = bres.word(root + 60);
    const auto effectTable = bres.word(root + 64);
    const auto materialCount = bres.word(root + 68);
    const auto materialTable = bres.word(root + 72);
    bres.checkSpan(imageTable, imageCount, 20);
    bres.checkSpan(effectTable, effectCount, 88);
    bres.checkSpan(materialTable, materialCount, 64);
    scene.images.reserve(imageCount);
    for (uint32_t i = 0; i < imageCount; ++i) {
        const auto uri = bres.word(imageTable + i * 20 + 8);
        scene.images.push_back(uri ? bres.string(uri) : std::string{});
        rejectCityImageFileList(bres.word(imageTable + i * 20 + 12), i, scene.path);
    }
    const auto imageName = [&](uint32_t image) -> const std::string& {
        if (image >= imageCount) bres.fail();
        return scene.images[image];
    };
    struct Effect {
        CityMaterial material;
        uint8_t transparency, lightmap;
        float opacity;
        uint32_t lightmapImage;
        std::optional<uint32_t> ambient, emissive, specular;
        bool suppressSourceFlags;
    };
    std::vector<Effect> effects;
    effects.reserve(effectCount);
    const auto scaledByte = [&](uint32_t byte, float scale) {
        const float value = float(byte) * scale;
        if (!std::isfinite(value) || value < 0 || value >= 4294967296.f) bres.fail();
        return static_cast<uint32_t>(value) & 255u;
    };
    for (uint32_t i = 0; i < effectCount; ++i) {
        const auto effect = effectTable + i * 88;
        CityMaterial material;
        const auto textureImage = [&](uint32_t record) {
            const auto samplerCount = bres.word(effect + 72), samplers = bres.word(effect + 76);
            const auto imageListCount = bres.word(effect + 80), imageList = bres.word(effect + 84);
            bres.checkSpan(samplers, samplerCount, 4);
            bres.checkSpan(imageList, imageListCount, 4);
            const auto sampler = bres.word(record);
            if (sampler >= samplerCount) bres.fail();
            const auto entry = bres.word(samplers + sampler * 4);
            if (entry >= imageListCount) bres.fail();
            const auto image = bres.word(imageList + entry * 4);
            if (image >= imageCount) bres.fail();
            return image;
        };
        uint32_t lightmapImage = UINT32_MAX;
        if (bres.byte(effect + 8) == 1) {
            const auto vector = bres.word(effect + 12);
            bres.checkSpan(vector, 1, 8);
            const auto count = bres.word(vector), records = bres.word(vector + 4);
            if (!count) bres.fail();
            bres.checkSpan(records, count, 28);
            lightmapImage = textureImage(records);
        }
        const auto diffuse = bres.word(effect + 20);
        const auto type = bres.byte(effect + 16);
        const auto opacity = bres.scalar(effect + 56);
        if (!diffuse) bres.fail(); // Original color/vector dereference has no null-effect fallback.
        if (type != 1) {
            const auto color = bres.word(diffuse);
            material.state.setColor((color & 0xffffff) | (scaledByte(color >> 24, opacity) << 24), 0);
        } else {
            // postLoadProcess fixes texture record -> sampler -> image-list -> SImage.
            const auto textureCount = bres.word(diffuse);
            const auto textures = bres.word(diffuse + 4);
            bres.checkSpan(textures, textureCount, 28);
            for (uint32_t slot = 0; slot < textureCount; ++slot) {
                const auto record = textures + slot * 28;
                const auto image = textureImage(record);
                if (slot == 0) material.texture = imageName(image);
                else material.additionalTextures.push_back(imageName(image));
                if (slot < material.textureTransforms.size())
                    material.textureTransforms[slot] = cityTextureTransform(bres.scalar(record + 16),
                        {bres.scalar(record + 8), bres.scalar(record + 12)},
                        {bres.scalar(record + 20), bres.scalar(record + 24)});
            }
        }
        const auto ambient = bres.byte(effect + 8) == 1 ? std::nullopt :
            std::optional<uint32_t>{bres.word(bres.word(effect + 12))};
        const auto emissionByte = bres.byte(effect + 8) == 1 ? 0 : scaledByte(255, bres.scalar(effect + 64));
        const auto emissive = bres.byte(effect + 8) == 1 ? std::nullopt :
            std::optional<uint32_t>{emissionByte * 0x01010101u};
        const auto specular = bres.byte(effect + 24) == 1 ? std::nullopt :
            std::optional<uint32_t>{bres.word(bres.word(effect + 28))};
        effects.push_back(Effect{std::move(material), bres.byte(effect + 48), bres.byte(effect + 8),
            opacity, lightmapImage, ambient, emissive, specular, bres.word(effect + 68) != 0});
    }
    for (uint32_t i = 0; i < materialCount; ++i) {
        const auto material = materialTable + i * 64;
        // Original post-load fixup resolves this index even with a null URL at +12.
        const auto effectIndex = bres.word(material + 24);
        if (effectIndex >= effectCount) bres.fail();
        const auto& effect = effects.at(effectIndex);
        auto resolved = effect.material;
        const auto reflection = bres.word(material + 40);
        const auto baseImage = bres.word(material + 36);
        if ((reflection != UINT32_MAX && reflection >= imageCount) ||
            (baseImage != UINT32_MAX && baseImage >= imageCount)) bres.fail();
        if (reflection != UINT32_MAX && baseImage == UINT32_MAX) bres.fail();
        const auto bindSecond = [&](uint32_t image) {
            if (image >= imageCount) bres.fail();
            if (resolved.additionalTextures.empty()) resolved.additionalTextures.emplace_back();
            resolved.additionalTextures[0] = imageName(image);
        };
        if (reflection != UINT32_MAX) bindSecond(reflection);
        if (effect.lightmap == 1) bindSecond(effect.lightmapImage);
        // prepareMaterial assigns this image to stage zero after effect textures.
        if (baseImage != UINT32_MAX) {
            resolved.texture = imageName(baseImage);
            resolved.state.setColor(bres.word(material + 32), 0);
        }
        resolved.mode = selectCityMaterialMode({reflection != UINT32_MAX, bres.word(material + 48),
            bres.word(material + 28) != 0, effect.transparency,
            effect.opacity, effect.lightmap});
        if (resolved.mode != CityMaterialMode::solid) resolved.state.dirtyFlags |= 1;
        resolved.state.setFlag(512, bres.word(material + 56) != 0);
        resolved.state.setFlag(1024, bres.word(material + 60) != 0);
        // The original additive branch follows both reflection and ordinary-alpha
        // selection. It copies source color even without a base image; lightmap follows it.
        if (bres.word(material + 28))
            resolved.state.setColor(bres.word(material + 32), 0);
        if (effect.ambient) resolved.state.setColor(*effect.ambient, 1);
        if (effect.emissive) resolved.state.setColor(*effect.emissive, 3);
        if (effect.specular) resolved.state.setColor(*effect.specular, 2);
        if (effect.suppressSourceFlags) {
            resolved.state.setFlag(512, false);
            resolved.state.setFlag(1024, false);
        }
        const auto uid = bres.string(bres.word(material));
        const auto effectName = bres.word(effectTable + effectIndex * 88);
        scene.materialCatalog.push_back({uid, resolved, effectName ? bres.string(effectName) : std::string{}});
        scene.materials.emplace(uid, std::move(resolved));
    }
}

CityMaterialMode selectCityMaterialMode(const CityMaterialSelection& selection)
{
    auto mode = CityMaterialMode::solid;
    if (selection.reflectionImage)
        mode = selection.sourceTransparency == 1 ? CityMaterialMode::transparentReflection : CityMaterialMode::reflection;
    else if (selection.effectTransparency == 1 || selection.sourceTransparency == 1 || selection.opacity != 1.f)
        mode = CityMaterialMode::alphaChannel;
    if (selection.additive) mode = CityMaterialMode::additive;
    if (selection.lightmap == 1) mode = CityMaterialMode::lightmap;
    return mode;
}

CityMaterialMode cityParticleMaterialMode(CityMaterialMode mode)
{
    // CParticleSystemSceneNode::prepareMaterial preserves 13/25 and converts
    // the other listed transparent built-ins to texture-times-vertex alpha.
    switch (static_cast<uint32_t>(mode)) {
    case 14: case 16: case 17: case 26: return CityMaterialMode::textureVertexAlpha;
    default: return mode;
    }
}

CityTextureTransform cityTextureTransform(float rotation, const std::array<float, 2>& translation,
                                         const std::array<float, 2>& scale)
{
    const auto cosine = std::cos(rotation), sine = std::sin(rotation);
    // Original buildTextureTransform at0x0028f1c5, zero center, output-axis scaling.
    return {scale[0] * cosine, scale[0] * -sine, translation[0],
            scale[1] * sine, scale[1] * cosine, translation[1]};
}

void CityMaterialStageState::bind(CityMaterialMode mode)
{
    // Original lightmap sets both alpha sources to PREVIOUS; unset/reset never clears them.
    if (mode == CityMaterialMode::lightmap) alpha = CityStageOneAlpha::previousSquared;
}

bool cityMaterialModeSupported(CityMaterialMode mode)
{
    // OG-168: a built-in material type (COpenGLESDriver::createMaterialRenderers 0x2d00e1) whose
    // original renderer has a city material pipeline (MATERIAL_RENDERERS.md).
    return retailBuiltInVulkanMaterialPath(static_cast<uint32_t>(mode)) == RetailVulkanMaterialPath::cityMaterial;
}

bool cityMaterialTransparent(CityMaterialMode mode)
{
    // The original renderer's isTransparent (vt+0xc); unsupported modes are not transparent.
    return cityMaterialModeSupported(mode) &&
        retailMaterialRendererRecord(retailBuiltInMaterialRendererClass(static_cast<uint32_t>(mode))).transparent;
}
