#pragma once

// The pipelines of the world's materials with their textures and constants, and the sky.
#include "retail_material.h"
#include "texture.h"
#include "vulkan_device.h"
#include "world_static_batches.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <map>
#include <memory>
#include <string>
#include <tuple>
#include <vector>

struct RetailBillboardVertex;
struct RetailVideoDriverFog;

struct CityTexture {
    VkImage image = VK_NULL_HANDLE;
    VkDeviceMemory memory = VK_NULL_HANDLE;
    VkImageView view = VK_NULL_HANDLE;
    VkDescriptorSet descriptor = VK_NULL_HANDLE;
    TextureBaseFormat baseFormat = TextureBaseFormat::rgba;
    bool enabled = true;
    // OG-648: what a new device uploads again (CityRender::rebuildDevice). None for a CityMaterialPipelines::textures
    // entry: that one is read from the game data again.
    std::shared_ptr<const Image> source;
    bool minimapSampler = false;
};

struct CityFragmentConstants {
    std::array<float, 4> tintAndCutoff;
    float brightness;
    uint32_t materialMode = 0;
    float diffuseAlpha = 1;
    uint32_t stageState = 0;
};

// OG-460: the 8-bit SColor (alpha << 24 | red << 16 | green << 8 | blue) a -2 tint-mode draw carries: city.frag's
// tint.rgb and diffuseAlpha, each rounded back to its byte.
inline uint32_t cityFragmentColour(const CityFragmentConstants& fragment)
{
    const auto byte = [](float value) {
        return static_cast<uint32_t>(std::lround(std::clamp(value, 0.f, 1.f) * 255.f));
    };
    return byte(fragment.diffuseAlpha) << 24 | byte(fragment.tintAndCutoff[0]) << 16 |
           byte(fragment.tintAndCutoff[1]) << 8 | byte(fragment.tintAndCutoff[2]);
}

// OG-237: city.frag stageState bit for GL_FOG (setBasicRenderStates from flags40 & 0x10).
constexpr uint32_t cityFogStageBit = 64u;

CityFragmentConstants cityFragment(const CitySurface& surface, float brightness,
                                   const RetailMaterialState* replacement = nullptr);

using CityTextureBinding = std::tuple<std::string, std::string,
    CityTextureTransform, CityTextureTransform>;

CityTextureBinding cityTextureBinding(const CitySurface& surface);

using CityUvConstants = std::array<std::array<float, 4>, 4>;

CityUvConstants cityUvConstants(const CityTextureTransform& first, const CityTextureTransform& second);

// OG-286b: the city material renderer's Vulkan objects, one owner for both frames that draw the original's
// materials: the switch-off CityRender (its base) and the switch-on session frame (SessionFrameRenderer). It holds
// the render pass and targets (prepareCityTargets), the city.vert / city.frag pipelines per original material type
// (prepareCityPipeline), the material textures with their descriptors (prepareCityMaterialTextures /
// ensureCityTexture) and the texture-matrix uniform buffer.
struct CityMaterialPipelines {
    explicit CityMaterialPipelines(Vulkan& context) : context(context) {}
    CityMaterialPipelines(const CityMaterialPipelines&) = delete;
    CityMaterialPipelines& operator=(const CityMaterialPipelines&) = delete;
    ~CityMaterialPipelines();

    Vulkan& context;
    VkRenderPass renderPass = VK_NULL_HANDLE;
    VkPipelineLayout layout = VK_NULL_HANDLE;
    VkPipeline pipeline = VK_NULL_HANDLE;
    VkPipeline captionPipeline = VK_NULL_HANDLE;
    VkPipeline vehicleExteriorPipeline = VK_NULL_HANDLE;
    // By RetailMaterialState::pipelineVariant: both sides, back faces culled, and both without the depth test (session).
    std::array<std::array<VkPipeline, 4>, 26> materialPipelines{};
    // What each pipeline was created with (a handle is not reproducible): culling and front face, depth test, mask and function,
    // blending and its factors. The session's 3D digest contains it, so a lost render state moves the digest (OG-754 review).
    std::map<VkPipeline, std::array<uint32_t, 8>> pipelineStates;
    VkPipeline skyPipeline = VK_NULL_HANDLE, sunGlowPipeline = VK_NULL_HANDLE;
    VkImage depth = VK_NULL_HANDLE;
    VkFormat depthFormat = VK_FORMAT_UNDEFINED;
    VkDeviceMemory depthMemory = VK_NULL_HANDLE;
    VkImageView depthView = VK_NULL_HANDLE;
    // OG-758: one sampler for each set of ITexture parameters (cityTextureSampler). `sampler` is a loaded texture's own.
    std::map<RetailTextureParameters, VkSampler> samplers;
    VkSampler sampler = VK_NULL_HANDLE;
    // What each sampler was created with: filters, mip mode, wrap modes, LOD bias and limit, anisotropy; and the samplers of
    // the two textures of each descriptor. The session's 3D digest contains both.
    std::map<VkSampler, std::array<float, 8>> samplerStates;
    std::map<VkDescriptorSet, std::array<VkSampler, 2>> descriptorSamplers;
    VkDescriptorSetLayout textureLayout = VK_NULL_HANDLE;
    VkDescriptorPool texturePool = VK_NULL_HANDLE;
    std::map<std::string, CityTexture> textures;
    // OG-758: the textures whose parameters the game changed after loading them. The session has one: the sky's.
    std::map<std::string, RetailTextureParameters> textureParameters;
    struct Binding { VkDescriptorSet descriptor = VK_NULL_HANDLE; VkDeviceSize offset = 0; };
    std::map<CityTextureBinding, Binding> materialBindings;
    VkBuffer uvBuffer = VK_NULL_HANDLE;
    VkDeviceMemory uvMemory = VK_NULL_HANDLE;
    std::vector<VkImageView> colorViews;
    std::vector<VkFramebuffer> frames;
    // OG-648: prepareCityMaterialTextures' arguments and prepareCityTargets', for the next device or swapchain.
    FileSystemBase* textureAssets = nullptr;
    uint32_t extraTextureSets = 0;
    VkFormat targetFormat = VK_FORMAT_UNDEFINED;
    VkExtent2D targetSize{};
};

void releaseCityTargets(CityMaterialPipelines& city);
void releaseCityPipelines(CityMaterialPipelines& city);
void releaseCityTexture(Vulkan& vk, CityTexture& texture);
void releaseCityMaterialTextures(CityMaterialPipelines& city);
VkDescriptorSet cityMaterialDescriptor(CityMaterialPipelines& city, const CitySurface& surface,
                                       CityFragmentConstants& fragment);
std::array<std::array<float, 4>, 2> cityReflectionView(const CityCameraMatrix& camera);
CityFragmentConstants citySkyFragment(const CityTexture& texture, const CitySurface& surface, float brightness);
void uploadCityTexture(Vulkan& vk, CityTexture& texture, const Image& pixels);
void allocateCityTextureDescriptor(CityMaterialPipelines& city, CityTexture& texture, VkDescriptorPool pool, VkSampler sampler);
void writeCityTextureDescriptor(CityMaterialPipelines& city, const CityTexture& texture, VkSampler sampler);
CityVertex citySkyVertex(const RetailBillboardVertex& source, const std::array<float, 3>& position);
void reserveCityMaterial(CityMaterialPipelines& city, const CitySurface& surface);
void loadCityMaterialTexture(CityMaterialPipelines& city, FileSystemBase& assets, const std::string& path,
                             CityTexture& texture);
void writeCityMaterialBinding(CityMaterialPipelines& city, const CityTextureBinding& key,
                              CityMaterialPipelines::Binding& binding, VkBuffer matrices);
VkDescriptorPool createCityTexturePool(Vulkan& vk, uint32_t count);
void prepareCityMaterialTextures(CityMaterialPipelines& city, FileSystemBase& assets, uint32_t extraSets);
VkSubpassDependency citySubpassDependency();
void prepareCityTargets(CityMaterialPipelines& city, VkFormat color, VkExtent2D size, const std::vector<VkImage>& images,
                        VkImageLayout finalLayout);

// OG-286b: which of the city pipelines one frame needs (prepareCityPipeline). The fog is GS3DStuff::load step 12's
// driver fog (city.vert / city.frag specialization constants). dynamicViewport: the viewport is set per draw (the
// switch-on frame's glDepthRangef calls, CCommonGLDriver::setDepthRange 0x2c50d9), and the scissor each frame (OG-752: the
// pipelines stay when the picture gets another size).
struct CityPipelineOptions {
    const RetailVideoDriverFog* fog = nullptr;
    bool vehicleExterior = false, sky = false, overlay = false, dynamicViewport = false;
    bool withoutDepthTest = false; // the blended types' pipelines without the depth test, too
};

void prepareCityPipeline(CityMaterialPipelines& city, VkExtent2D size, const CityPipelineOptions& options);
