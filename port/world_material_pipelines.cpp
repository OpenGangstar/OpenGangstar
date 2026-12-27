#include "world_material_pipelines.h"

#include "bres_texture.h"
#include "filesystem.h"
#include "retail_fog.h"
#include "retail_material_renderer.h"
#include "retail_scene_manager.h"
#include "retail_sky.h"
#include "world_host_boundary.h"

namespace {
// OG-168: the glBlendFunc factor an original material renderer sets (retail_material_renderer.h).
VkBlendFactor glBlendFactor(uint32_t factor) {
    switch (factor) {
    case 0: return VK_BLEND_FACTOR_ZERO;
    case 1: return VK_BLEND_FACTOR_ONE;
    case 0x300: return VK_BLEND_FACTOR_SRC_COLOR;
    case 0x301: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case 0x302: return VK_BLEND_FACTOR_SRC_ALPHA;
    case 0x303: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    default: throw std::runtime_error("Unmapped original glBlendFunc factor " + std::to_string(factor));
    }
}

// The stageState bits cityFragment derives from the material; the draw paths add the texture bits.
constexpr uint32_t cityMaterialStageBits = 48u | cityFogStageBit;
}

CityFragmentConstants cityFragment(const CitySurface& surface, float brightness,
                                   const RetailMaterialState* replacement)
{
    CityFragmentConstants result{surface.tintAndCutoff, brightness, static_cast<uint32_t>(surface.materialMode)};
    const auto* material = replacement ? replacement : surface.material ? &*surface.material : nullptr;
    if (material) {
        const auto rgba = retailMaterialRgba(material->diffuse);
        std::copy_n(rgba.begin(), 3, result.tintAndCutoff.begin());
        result.diffuseAlpha = rgba[3];
        result.stageState = 32u | (material->usesVertexColors(surface.primaryStreamPresent) ? 0u : 16u) |
                            (retailMaterialFogEnabled(*material) ? cityFogStageBit : 0u);
    }
    return result;
}

CityTextureBinding cityTextureBinding(const CitySurface& surface)
{
    return {surface.texture, surface.additionalTextures.empty() ? std::string{} : surface.additionalTextures[0],
            surface.textureTransforms[0], surface.textureTransforms[1]};
}

CityUvConstants cityUvConstants(const CityTextureTransform& first, const CityTextureTransform& second)
{
    return {{{first[0], first[1], first[2], 0}, {first[3], first[4], first[5], 0},
             {second[0], second[1], second[2], 0}, {second[3], second[4], second[5], 0}}};
}

// OG-648: the three parts a new swapchain or device replaces. Each leaves null handles and may run again; the device is
// idle. None has anything to do once recoverVulkan has closed the device (every handle is null then).
void releaseCityTargets(CityMaterialPipelines& city)
{
    auto& vk = city.context;
    for (auto frame : city.frames) VK_CALL(vkDestroyFramebuffer)(vk.device, frame, nullptr);
    for (auto view : city.colorViews) VK_CALL(vkDestroyImageView)(vk.device, view, nullptr);
    if (city.renderPass) VK_CALL(vkDestroyRenderPass)(vk.device, city.renderPass, nullptr);
    if (city.depthView) VK_CALL(vkDestroyImageView)(vk.device, city.depthView, nullptr);
    if (city.depth) VK_CALL(vkDestroyImage)(vk.device, city.depth, nullptr);
    if (city.depthMemory) VK_CALL(vkFreeMemory)(vk.device, city.depthMemory, nullptr);
    city.frames.clear();
    city.colorViews.clear();
    city.renderPass = VK_NULL_HANDLE;
    city.depthView = VK_NULL_HANDLE;
    city.depth = VK_NULL_HANDLE;
    city.depthMemory = VK_NULL_HANDLE;
}

void releaseCityPipelines(CityMaterialPipelines& city)
{
    auto& vk = city.context;
    // Mode 0 is `pipeline` and `vehicleExteriorPipeline`.
    for (size_t mode = 1; mode < city.materialPipelines.size(); ++mode)
        for (auto handle : city.materialPipelines[mode])
            if (handle) VK_CALL(vkDestroyPipeline)(vk.device, handle, nullptr);
    city.materialPipelines = {};
    for (auto* handle : {&city.captionPipeline, &city.skyPipeline, &city.sunGlowPipeline, &city.vehicleExteriorPipeline,
                         &city.pipeline}) {
        if (*handle) VK_CALL(vkDestroyPipeline)(vk.device, *handle, nullptr);
        *handle = VK_NULL_HANDLE;
    }
    if (city.layout) VK_CALL(vkDestroyPipelineLayout)(vk.device, city.layout, nullptr);
    city.layout = VK_NULL_HANDLE;
}

void releaseCityTexture(Vulkan& vk, CityTexture& texture)
{
    if (texture.view) VK_CALL(vkDestroyImageView)(vk.device, texture.view, nullptr);
    if (texture.image) VK_CALL(vkDestroyImage)(vk.device, texture.image, nullptr);
    if (texture.memory) VK_CALL(vkFreeMemory)(vk.device, texture.memory, nullptr);
    texture.view = VK_NULL_HANDLE;
    texture.image = VK_NULL_HANDLE;
    texture.memory = VK_NULL_HANDLE;
}

void releaseCityMaterialTextures(CityMaterialPipelines& city)
{
    auto& vk = city.context;
    if (city.uvBuffer) VK_CALL(vkDestroyBuffer)(vk.device, city.uvBuffer, nullptr);
    if (city.uvMemory) VK_CALL(vkFreeMemory)(vk.device, city.uvMemory, nullptr);
    if (city.texturePool) VK_CALL(vkDestroyDescriptorPool)(vk.device, city.texturePool, nullptr);
    if (city.textureLayout) VK_CALL(vkDestroyDescriptorSetLayout)(vk.device, city.textureLayout, nullptr);
    for (const auto& entry : city.samplers) VK_CALL(vkDestroySampler)(vk.device, entry.second, nullptr);
    city.samplers.clear();
    city.samplerStates.clear();
    city.descriptorSamplers.clear();
    for (auto& entry : city.textures) releaseCityTexture(vk, entry.second);
    city.uvBuffer = VK_NULL_HANDLE;
    city.uvMemory = VK_NULL_HANDLE;
    city.texturePool = VK_NULL_HANDLE;
    city.textureLayout = VK_NULL_HANDLE;
    city.sampler = VK_NULL_HANDLE;
}

CityMaterialPipelines::~CityMaterialPipelines()
{
    auto& vk = context;
    if (vk.device) VK_CALL(vkDeviceWaitIdle)(vk.device);
    releaseCityPipelines(*this);
    releaseCityMaterialTextures(*this);
    releaseCityTargets(*this);
}

// OG-286b: a surface's texture descriptor (its texture-matrix binding when it has one) and the city.frag stage bits
// its textures and the material stage state add to `fragment` (the material bits cityFragment set are kept). Both
// frames bind their surfaces through it.
VkDescriptorSet cityMaterialDescriptor(CityMaterialPipelines& city, const CitySurface& surface,
                                       CityFragmentConstants& fragment)
{
    auto& vk = city.context;
    const auto key = cityTextureBinding(surface);
    const auto binding = city.materialBindings.find(key);
    const auto descriptor = binding == city.materialBindings.end()
        ? city.textures.at(surface.texture).descriptor : binding->second.descriptor;
    vk.materialStages.bind(surface.materialMode);
    fragment.stageState = (fragment.stageState & cityMaterialStageBits) |
        (city.textures.at(surface.texture).baseFormat == TextureBaseFormat::rgb ? 1u : 0u) |
        (!std::get<1>(key).empty() && city.textures.at(std::get<1>(key)).enabled ? 2u : 0u) |
        (vk.materialStages.alpha == CityStageOneAlpha::previousSquared ? 4u : 0u) |
        (city.textures.at(surface.texture).enabled ? 8u : 0u);
    return descriptor;
}

// city.vert's reflection rows (original softTexGen mode 2: the camera's first two rows, normalized; the second one
// keeps the GL window's y axis). Both frames push them.
std::array<std::array<float, 4>, 2> cityReflectionView(const CityCameraMatrix& camera)
{
    std::array<std::array<float, 4>, 2> reflectionView{};
    for (size_t row = 0; row < 2; ++row) {
        const auto length = std::hypot(camera[row][0], camera[row][1], camera[row][2]);
        for (size_t axis = 0; axis < 3; ++axis)
            reflectionView[row][axis] = (row ? -1.f : 1.f) * camera[row][axis] / length;
    }
    return reflectionView;
}

// The sky box's city.frag constants (custom renderer GL_DECAL over the S3DVertex colors, mode 28). Both frames.
CityFragmentConstants citySkyFragment(const CityTexture& texture, const CitySurface& surface, float brightness)
{
    auto fragment = cityFragment(surface, brightness);
    fragment.materialMode = retailSkyBoxMaterialType;
    fragment.stageState = (fragment.stageState & cityMaterialStageBits) |
                          (texture.baseFormat == TextureBaseFormat::rgb ? 1u : 0u) | (texture.enabled ? 8u : 0u);
    return fragment;
}

void uploadCityTexture(Vulkan& vk, CityTexture& texture, const Image& pixels)
{
    texture.baseFormat = pixels.baseFormat;
    constexpr auto format = VK_FORMAT_B8G8R8A8_UNORM;
    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image.imageType = VK_IMAGE_TYPE_2D;
    image.format = format;
    image.extent = {pixels.width, pixels.height, 1};
    image.mipLevels = static_cast<uint32_t>(1 + pixels.mipLevels.size());
    image.arrayLayers = 1;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    image.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    check(VK_CALL(vkCreateImage)(vk.device, &image, nullptr, &texture.image), "vkCreateImage (city texture)");
    VkMemoryRequirements memory{};
    VK_CALL(vkGetImageMemoryRequirements)(vk.device, texture.image, &memory);
    texture.memory = allocate(vk, memory, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    check(VK_CALL(vkBindImageMemory)(vk.device, texture.image, texture.memory, 0), "vkBindImageMemory (city texture)");
    texture.view = imageView(vk, texture.image, format, VK_IMAGE_ASPECT_COLOR_BIT, image.mipLevels);

    struct Staging {
        Vulkan& context;
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDeviceMemory memory = VK_NULL_HANDLE;
        ~Staging() {
            auto& vk = context;
            if (buffer) VK_CALL(vkDestroyBuffer)(vk.device, buffer, nullptr);
            if (memory) VK_CALL(vkFreeMemory)(vk.device, memory, nullptr);
        }
    } staging{vk};
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    std::vector<VkBufferImageCopy> copies;
    for (uint32_t level = 0; level < image.mipLevels; ++level) {
        const auto& source = level ? pixels.mipLevels[level - 1] : pixels;
        VkBufferImageCopy copy{};
        copy.bufferOffset = buffer.size;
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, level, 0, 1};
        copy.imageExtent = {source.width, source.height, 1};
        copies.push_back(copy);
        buffer.size += source.bgra.size() * sizeof(uint32_t);
    }
    buffer.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
    check(VK_CALL(vkCreateBuffer)(vk.device, &buffer, nullptr, &staging.buffer), "vkCreateBuffer (city texture)");
    VK_CALL(vkGetBufferMemoryRequirements)(vk.device, staging.buffer, &memory);
    staging.memory = allocate(vk, memory, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    check(VK_CALL(vkBindBufferMemory)(vk.device, staging.buffer, staging.memory, 0), "vkBindBufferMemory (city texture)");
    void* mapped = nullptr;
    check(VK_CALL(vkMapMemory)(vk.device, staging.memory, 0, buffer.size, 0, &mapped), "vkMapMemory (city texture)");
    for (uint32_t level = 0; level < image.mipLevels; ++level) {
        const auto& source = level ? pixels.mipLevels[level - 1] : pixels;
        std::memcpy(static_cast<char*>(mapped) + copies[level].bufferOffset,
                    source.bgra.data(), source.bgra.size() * sizeof(uint32_t));
    }
    VK_CALL(vkUnmapMemory)(vk.device, staging.memory);

    check(VK_CALL(vkResetCommandPool)(vk.device, vk.pool, 0), "vkResetCommandPool (city texture)");
    VkCommandBufferBeginInfo begin{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    check(VK_CALL(vkBeginCommandBuffer)(vk.command, &begin), "vkBeginCommandBuffer (city texture)");
    VkImageMemoryBarrier barrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
    barrier.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    barrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    barrier.srcQueueFamilyIndex = barrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    barrier.image = texture.image;
    barrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, image.mipLevels, 0, 1};
    VK_CALL(vkCmdPipelineBarrier)(vk.command, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT,
                                  0, 0, nullptr, 0, nullptr, 1, &barrier);
    VK_CALL(vkCmdCopyBufferToImage)(vk.command, staging.buffer, texture.image, barrier.newLayout,
                                   image.mipLevels, copies.data());
    barrier.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
    barrier.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
    barrier.oldLayout = barrier.newLayout;
    barrier.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    VK_CALL(vkCmdPipelineBarrier)(vk.command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                                  0, 0, nullptr, 0, nullptr, 1, &barrier);
    check(VK_CALL(vkEndCommandBuffer)(vk.command), "vkEndCommandBuffer (city texture)");
    VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    submit.commandBufferCount = 1;
    submit.pCommandBuffers = &vk.command;
    submitAndWait(vk, submit, "vkQueueSubmit (city texture)");
}

void allocateCityTextureDescriptor(CityMaterialPipelines& city, CityTexture& texture, VkDescriptorPool pool, VkSampler sampler)
{
    auto& vk = city.context;
    VkDescriptorSetAllocateInfo descriptor{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    descriptor.descriptorPool = pool;
    descriptor.descriptorSetCount = 1;
    descriptor.pSetLayouts = &city.textureLayout;
    check(VK_CALL(vkAllocateDescriptorSets)(vk.device, &descriptor, &texture.descriptor), "vkAllocateDescriptorSets");
    writeCityTextureDescriptor(city, texture, sampler);
}

void writeCityTextureDescriptor(CityMaterialPipelines& city, const CityTexture& texture, VkSampler sampler)
{
    auto& vk = city.context;
    city.descriptorSamplers[texture.descriptor] = {sampler, sampler};
    const VkDescriptorImageInfo image{sampler, texture.view,
                      VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
    const VkDescriptorBufferInfo matrix{city.uvBuffer, 0, sizeof(CityUvConstants)};
    VkWriteDescriptorSet writes[3]{};
    for (uint32_t i = 0; i < 3; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = texture.descriptor;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = i == 2 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        if (i == 2) writes[i].pBufferInfo = &matrix;
        else writes[i].pImageInfo = &image;
    }
    VK_CALL(vkUpdateDescriptorSets)(vk.device, std::size(writes), writes, 0, nullptr);
}

CityVertex citySkyVertex(const RetailBillboardVertex& source, const std::array<float, 3>& position)
{
    CityVertex vertex{position, source.texture};
    vertex.color = retailMaterialRgba(source.color);
    vertex.normal = source.normal;
    return vertex;
}

// OG-286b: the material texture names and texture-matrix bindings a surface needs (CityMaterialPipelines).
void reserveCityMaterial(CityMaterialPipelines& city, const CitySurface& surface)
{
    city.textures.try_emplace(surface.texture);
    const auto second = surface.additionalTextures.empty() ? std::string{} : surface.additionalTextures[0];
    if (!second.empty()) city.textures.try_emplace(second);
    if (!second.empty() || surface.textureTransforms[0] != cityIdentityTextureTransform ||
        surface.textureTransforms[1] != cityIdentityTextureTransform)
        city.materialBindings.try_emplace(cityTextureBinding(surface));
}

namespace {
// OG-758: the sampler of a texture's ITexture parameters (retail_material.h; TEXTURES.md "Texture parameters").
VkSampler cityTextureSampler(CityMaterialPipelines& city, const RetailTextureParameters& parameters)
{
    auto& vk = city.context;
    const auto found = city.samplers.find(parameters);
    if (found != city.samplers.end()) return found->second;
    const auto filter = [](uint8_t value) {
        switch (retailTextureFilter(value)) {
        case 0x2600: return VK_FILTER_NEAREST;
        case 0x2601: return VK_FILTER_LINEAR;
        default: throw std::logic_error("A mipmap filter on a 3D texture: no texture of the game has mip levels.");
        }
    };
    const auto wrap = [](uint8_t value) {
        return retailTextureWrap(value) == 0x2901 ? VK_SAMPLER_ADDRESS_MODE_REPEAT : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    };
    VkSamplerCreateInfo info{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
    info.minFilter = filter(parameters.minFilter);
    info.magFilter = filter(parameters.magFilter);
    // GL_NEAREST / GL_LINEAR minification reads level 0 only: the Vulkan equivalent is a nearest mip mode and maxLod 0.25.
    info.mipmapMode = VK_SAMPLER_MIPMAP_MODE_NEAREST;
    info.maxLod = 0.25f;
    info.addressModeU = info.addressModeW = wrap(parameters.wrapS);
    info.addressModeV = wrap(parameters.wrapT);
    VkSampler sampler = VK_NULL_HANDLE;
    check(VK_CALL(vkCreateSampler)(vk.device, &info, nullptr, &sampler), "vkCreateSampler");
    city.samplers.emplace(parameters, sampler);
    city.samplerStates[sampler] = {float(info.minFilter), float(info.magFilter), float(info.mipmapMode), float(info.addressModeU),
                                   float(info.addressModeV), info.mipLodBias, info.maxLod, float(info.anisotropyEnable)};
    return sampler;
}

VkSampler cityTextureSampler(CityMaterialPipelines& city, const std::string& name)
{
    const auto changed = city.textureParameters.find(name);
    return changed == city.textureParameters.end() ? city.sampler : cityTextureSampler(city, changed->second);
}
}

// OG-286b: one material texture by name: decoded from its owning BRES (the empty name is the neutral texel),
// uploaded and given its descriptor (OG-758: with the sampler of its parameters).
void loadCityMaterialTexture(CityMaterialPipelines& city, FileSystemBase& assets, const std::string& path,
                             CityTexture& texture)
{
    auto& vk = city.context;
    bool enabled = false;
    Image pixels{1, 1, {0xffffffff}};
    if (!path.empty()) {
        // Original updateExternalResources 0x2adb90 order, from the owning BRES.
        // The texture map is keyed by name, so the first decoded owner is used.
        const auto owners = cityImageOwners(path);
        auto loaded = loadCityBresTexture(assets, owners.empty() ? std::string_view{} : owners.front(), path, true);
        pixels = std::move(loaded.image);
        enabled = loaded.stageEnabled();
        // OG-758: throws for a file that has or gets mipmaps in the original.
        if (enabled) retailLoadedTextureParameters(static_cast<uint32_t>(1 + pixels.mipLevels.size()), loaded.compressedFile);
        // The neutral texel lets the shader use the material's diffuse color, the
        // disabled stage of original setTexture(null) at 0x2c6ecc.
        // Original getTexture logs each decode failure at ELL_ERROR (0x2b8758).
        for (size_t i = 0; i < loaded.errors.size(); ++i)
            if (!loaded.errors[i].empty())
                std::cerr << "Could not load texture " << loaded.attempts[i] << ": " << loaded.errors[i] << '\n';
        if (loaded.status == CityBresTextureStatus::missing) {
            // The asset audit reports the unresolved texture separately.
            std::cerr << "Missing city texture " << path << ". Using the material diffuse color.\n";
        } else if (loaded.status == CityBresTextureStatus::decodeFailed) {
            std::cerr << "City texture " << path << " did not decode. Stage disabled.\n";
        }
    }
    uploadCityTexture(vk, texture, pixels);
    allocateCityTextureDescriptor(city, texture, city.texturePool, cityTextureSampler(city, path));
    texture.enabled = enabled;
}

// A texture-matrix binding's descriptor set from the city texture pool: its two textures (both loaded) and its
// matrix region at `binding.offset` of `matrices`. OG-286c: prepareCityMaterialTextures writes the reserved ones; the
// switch-on frame writes an actor material's at its first draw (SessionFrameRenderer::actorBinding).
void writeCityMaterialBinding(CityMaterialPipelines& city, const CityTextureBinding& key,
                              CityMaterialPipelines::Binding& binding, VkBuffer matrices)
{
    auto& vk = city.context;
    VkDescriptorSetAllocateInfo descriptor{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    descriptor.descriptorPool = city.texturePool;
    descriptor.descriptorSetCount = 1;
    descriptor.pSetLayouts = &city.textureLayout;
    check(VK_CALL(vkAllocateDescriptorSets)(vk.device, &descriptor, &binding.descriptor), "vkAllocateDescriptorSets (material)");
    const auto& first = std::get<0>(key);
    const auto& second = std::get<1>(key).empty() ? first : std::get<1>(key);
    const std::array<VkSampler, 2> samplers{cityTextureSampler(city, first), cityTextureSampler(city, second)};
    city.descriptorSamplers[binding.descriptor] = samplers;
    const VkDescriptorImageInfo images[]{
        {samplers[0], city.textures.at(first).view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
        {samplers[1], city.textures.at(second).view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
    const VkDescriptorBufferInfo matrix{matrices, binding.offset, sizeof(CityUvConstants)};
    VkWriteDescriptorSet writes[3]{};
    for (uint32_t i = 0; i < 3; ++i) {
        writes[i].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
        writes[i].dstSet = binding.descriptor;
        writes[i].dstBinding = i;
        writes[i].descriptorCount = 1;
        writes[i].descriptorType = i == 2 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        if (i == 2) writes[i].pBufferInfo = &matrix;
        else writes[i].pImageInfo = &images[i];
    }
    VK_CALL(vkUpdateDescriptorSets)(vk.device, std::size(writes), writes, 0, nullptr);
}

// A city texture descriptor pool of `count` textureLayout sets (two combined image samplers and one uniform buffer
// each). OG-286c review: also the switch-on frame's next pool when its driver-time sets fill one
// (SessionFrameRenderer::reserveDriverSet).
VkDescriptorPool createCityTexturePool(Vulkan& vk, uint32_t count)
{
    const VkDescriptorPoolSize sizes[]{
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, count * 2},
        {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, count}};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets = count;
    pool.poolSizeCount = std::size(sizes);
    pool.pPoolSizes = sizes;
    VkDescriptorPool handle = VK_NULL_HANDLE;
    check(VK_CALL(vkCreateDescriptorPool)(vk.device, &pool, nullptr, &handle), "vkCreateDescriptorPool");
    return handle;
}

// OG-286b: the descriptor layout, the texture-matrix buffer (one region per reserved binding), the descriptor pool
// (the reserved textures and bindings plus `extraSets`), the samplers, every reserved texture and every binding.
void prepareCityMaterialTextures(CityMaterialPipelines& city, FileSystemBase& assets, uint32_t extraSets)
{
    auto& vk = city.context;
    city.textureAssets = &assets; // OG-648
    city.extraTextureSets = extraSets;
    const VkDescriptorSetLayoutBinding bindings[]{
        {0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr},
        {2, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr}};
    VkDescriptorSetLayoutCreateInfo layout{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
    layout.bindingCount = std::size(bindings);
    layout.pBindings = bindings;
    check(VK_CALL(vkCreateDescriptorSetLayout)(vk.device, &layout, nullptr, &city.textureLayout),
          "vkCreateDescriptorSetLayout (city texture)");
    VkPhysicalDeviceProperties matrixProperties{};
    VK_CALL(vkGetPhysicalDeviceProperties)(vk.gpu, &matrixProperties);
    const auto alignment = matrixProperties.limits.minUniformBufferOffsetAlignment;
    const VkDeviceSize stride = (sizeof(CityUvConstants) + alignment - 1) / alignment * alignment;
    VkBufferCreateInfo uniform{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    uniform.size = stride * (city.materialBindings.size() + 1);
    uniform.usage = VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    check(VK_CALL(vkCreateBuffer)(vk.device, &uniform, nullptr, &city.uvBuffer), "vkCreateBuffer (texture matrices)");
    VkMemoryRequirements requirements{};
    VK_CALL(vkGetBufferMemoryRequirements)(vk.device, city.uvBuffer, &requirements);
    city.uvMemory = allocate(vk, requirements, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    check(VK_CALL(vkBindBufferMemory)(vk.device, city.uvBuffer, city.uvMemory, 0), "vkBindBufferMemory (texture matrices)");
    void* mapped = nullptr;
    check(VK_CALL(vkMapMemory)(vk.device, city.uvMemory, 0, uniform.size, 0, &mapped), "vkMapMemory (texture matrices)");
    const auto identity = cityUvConstants(cityIdentityTextureTransform, cityIdentityTextureTransform);
    std::memcpy(mapped, &identity, sizeof identity);
    VkDeviceSize offset = stride;
    for (auto& [key, binding] : city.materialBindings) {
        const auto data = cityUvConstants(std::get<2>(key), std::get<3>(key));
        std::memcpy(static_cast<char*>(mapped) + offset, &data, sizeof data);
        binding.offset = offset;
        offset += stride;
    }
    VK_CALL(vkUnmapMemory)(vk.device, city.uvMemory);
    city.texturePool = createCityTexturePool(vk, static_cast<uint32_t>(city.textures.size() +
                                                                        city.materialBindings.size() + extraSets));

    city.sampler = cityTextureSampler(city, retailLoadedTextureParameters(1, true));
    for (auto& [path, texture] : city.textures) loadCityMaterialTexture(city, assets, path, texture);
    for (auto& [key, binding] : city.materialBindings) writeCityMaterialBinding(city, key, binding, city.uvBuffer);
}

// OG-445: the city render pass's subpass dependency. Render pass compatibility (Vulkan 1.0 "Render Pass Compatibility",
// VUID-vkCmdDraw-renderPass-02684) requires identical dependencies, so every pass that draws with the city pipelines
// takes it from here. What follows the pass waits by itself: presentation on the submission's semaphore, the 2D layers of the
// session frame with their own pass (OG-752, SessionUiRenderer).
VkSubpassDependency citySubpassDependency()
{
    VkSubpassDependency dependency{};
    dependency.srcSubpass = VK_SUBPASS_EXTERNAL;
    dependency.dstSubpass = 0;
    dependency.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    dependency.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT | VK_PIPELINE_STAGE_EARLY_FRAGMENT_TESTS_BIT;
    dependency.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT | VK_ACCESS_DEPTH_STENCIL_ATTACHMENT_WRITE_BIT;
    return dependency;
}

// OG-286b: the depth image, the render pass and one framebuffer per color image (`finalLayout` is the color
// attachment's layout after the pass: the swapchain's present layout, or the color attachment that the session frame's
// 2D layers go on drawing on).
void prepareCityTargets(CityMaterialPipelines& city, VkFormat color, VkExtent2D size, const std::vector<VkImage>& images,
                        VkImageLayout finalLayout)
{
    auto& vk = city.context;
    city.targetFormat = color; // OG-648
    city.targetSize = size;
    VkFormatProperties depthProperties{};
    VK_CALL(vkGetPhysicalDeviceFormatProperties)(vk.gpu, VK_FORMAT_D32_SFLOAT, &depthProperties);
    const auto depth = (depthProperties.optimalTilingFeatures & VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT)
        ? VK_FORMAT_D32_SFLOAT : VK_FORMAT_D16_UNORM;
    city.depthFormat = depth;
    VkImageCreateInfo depthInfo{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    depthInfo.imageType = VK_IMAGE_TYPE_2D;
    depthInfo.format = depth;
    depthInfo.extent = {size.width, size.height, 1};
    depthInfo.mipLevels = 1;
    depthInfo.arrayLayers = 1;
    depthInfo.samples = VK_SAMPLE_COUNT_1_BIT;
    depthInfo.usage = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT;
    check(VK_CALL(vkCreateImage)(vk.device, &depthInfo, nullptr, &city.depth), "vkCreateImage (city depth)");
    VkMemoryRequirements memory{};
    VK_CALL(vkGetImageMemoryRequirements)(vk.device, city.depth, &memory);
    city.depthMemory = allocate(vk, memory, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    check(VK_CALL(vkBindImageMemory)(vk.device, city.depth, city.depthMemory, 0), "vkBindImageMemory (city depth)");
    city.depthView = imageView(vk, city.depth, depth, VK_IMAGE_ASPECT_DEPTH_BIT);

    const VkAttachmentDescription attachments[]{
        {0, color, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
         VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
         VK_IMAGE_LAYOUT_UNDEFINED, finalLayout},
        {0, depth, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_DONT_CARE,
         VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
         VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL}
    };
    const VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference depthRef{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &colorRef;
    subpass.pDepthStencilAttachment = &depthRef;
    const auto dependency = citySubpassDependency();
    VkRenderPassCreateInfo passInfo{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    passInfo.attachmentCount = 2;
    passInfo.pAttachments = attachments;
    passInfo.subpassCount = 1;
    passInfo.pSubpasses = &subpass;
    passInfo.dependencyCount = 1;
    passInfo.pDependencies = &dependency;
    check(VK_CALL(vkCreateRenderPass)(vk.device, &passInfo, nullptr, &city.renderPass), "vkCreateRenderPass");

    city.colorViews.reserve(images.size());
    city.frames.reserve(images.size());
    for (const auto image : images) {
        city.colorViews.push_back(imageView(vk, image, color, VK_IMAGE_ASPECT_COLOR_BIT));
        const VkImageView views[]{city.colorViews.back(), city.depthView};
        VkFramebufferCreateInfo frame{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
        frame.renderPass = city.renderPass;
        frame.attachmentCount = 2;
        frame.pAttachments = views;
        frame.width = size.width;
        frame.height = size.height;
        frame.layers = 1;
        VkFramebuffer handle = VK_NULL_HANDLE;
        check(VK_CALL(vkCreateFramebuffer)(vk.device, &frame, nullptr, &handle), "vkCreateFramebuffer");
        city.frames.push_back(handle);
    }
}

void prepareCityPipeline(CityMaterialPipelines& city, VkExtent2D size, const CityPipelineOptions& options)
{
    auto& vk = city.context;
    constexpr uint32_t vertexCode[] =
#include "city_vert.inc"
    ;
    constexpr uint32_t fragmentCode[] =
#include "city_frag.inc"
    ;
    struct ShaderModules {
        Vulkan& context;
        VkShaderModule handles[2]{};
        ~ShaderModules() {
            auto& vk = context;
            for (auto module : handles) if (module) VK_CALL(vkDestroyShaderModule)(vk.device, module, nullptr);
        }
    } modules{vk};
    VkShaderModuleCreateInfo code{VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO};
    code.codeSize = sizeof vertexCode;
    code.pCode = vertexCode;
    check(VK_CALL(vkCreateShaderModule)(vk.device, &code, nullptr, &modules.handles[0]), "vkCreateShaderModule (vertex)");
    code.codeSize = sizeof fragmentCode;
    code.pCode = fragmentCode;
    check(VK_CALL(vkCreateShaderModule)(vk.device, &code, nullptr, &modules.handles[1]), "vkCreateShaderModule (fragment)");
    // OG-237: the step-12 GL fog state as city.vert constants 0/1 (GL_FOG_START / GL_FOG_END) and
    // city.frag constants 2..4 (GL_FOG_COLOR RGB). The shader has the GL_LINEAR equation only.
    if (!options.fog) throw std::logic_error("The city pipeline needs the GS3DStuff::load step-12 fog state.");
    const auto& fog = *options.fog;
    if (fog.glMode != RetailVideoDriverFog::glLinear) throw std::runtime_error("The original fog state is not GL_LINEAR.");
    const std::array<float, 5> fogConstants{fog.glStart, fog.glEnd, fog.glColor[0], fog.glColor[1], fog.glColor[2]};
    const VkSpecializationMapEntry fogEntries[]{
        {0, 0, sizeof(float)}, {1, sizeof(float), sizeof(float)},
        {2, 2 * sizeof(float), sizeof(float)}, {3, 3 * sizeof(float), sizeof(float)}, {4, 4 * sizeof(float), sizeof(float)}};
    const VkSpecializationInfo vertexFog{2, fogEntries, 2 * sizeof(float), fogConstants.data()};
    const VkSpecializationInfo fragmentFog{3, fogEntries + 2, sizeof fogConstants, fogConstants.data()};
    const VkPipelineShaderStageCreateInfo stages[]{
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT,
         modules.handles[0], "main", &vertexFog},
        {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT,
         modules.handles[1], "main", &fragmentFog}
    };
    const VkVertexInputBindingDescription vertices{0, sizeof(CityVertex), VK_VERTEX_INPUT_RATE_VERTEX};
    const VkVertexInputAttributeDescription coordinates[]{
        {0, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(CityVertex, position)},
        {1, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(CityVertex, uv)},
        {2, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(CityVertex, color)},
        {3, 0, VK_FORMAT_R32G32B32_SFLOAT, offsetof(CityVertex, normal)},
        {4, 0, VK_FORMAT_R32G32_SFLOAT, offsetof(CityVertex, auxiliaryUv)},
        {5, 0, VK_FORMAT_R32G32B32A32_SFLOAT, offsetof(CityVertex, reflectionNormal)}
    };
    VkPipelineVertexInputStateCreateInfo input{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
    input.vertexBindingDescriptionCount = 1;
    input.pVertexBindingDescriptions = &vertices;
    input.vertexAttributeDescriptionCount = static_cast<uint32_t>(std::size(coordinates));
    input.pVertexAttributeDescriptions = coordinates;
    VkPipelineInputAssemblyStateCreateInfo assembly{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
    assembly.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    const VkViewport viewport{0, 0, float(size.width), float(size.height), 0, 1};
    const VkRect2D scissor{{0, 0}, size};
    VkPipelineViewportStateCreateInfo view{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
    view.viewportCount = 1;
    view.pViewports = &viewport;
    view.scissorCount = 1;
    view.pScissors = &scissor;
    VkPipelineRasterizationStateCreateInfo raster{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
    raster.polygonMode = VK_POLYGON_MODE_FILL;
    raster.cullMode = VK_CULL_MODE_NONE;
    raster.frontFace = VK_FRONT_FACE_COUNTER_CLOCKWISE; // genericDriverInit 0x2c7c05: GL_CCW
    raster.lineWidth = 1;
    VkPipelineMultisampleStateCreateInfo samples{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
    samples.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
    VkPipelineDepthStencilStateCreateInfo depth{VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO};
    depth.depthTestEnable = VK_TRUE;
    depth.depthWriteEnable = VK_TRUE;
    // The retail SMaterial default selects GL_LEQUAL through the driver's comparison table.
    depth.depthCompareOp = VK_COMPARE_OP_LESS_OR_EQUAL;
    VkPipelineColorBlendAttachmentState attachment{};
    attachment.colorWriteMask = VK_COLOR_COMPONENT_R_BIT | VK_COLOR_COMPONENT_G_BIT |
                                VK_COLOR_COMPONENT_B_BIT | VK_COLOR_COMPONENT_A_BIT;
    VkPipelineColorBlendStateCreateInfo blend{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
    blend.attachmentCount = 1;
    blend.pAttachments = &attachment;
    const VkDynamicState dynamicStates[]{VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipelineDynamicStateCreateInfo dynamic{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
    dynamic.dynamicStateCount = 2;
    dynamic.pDynamicStates = dynamicStates;
    const VkPushConstantRange constants[]{
        {VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, 128}
    };
    VkPipelineLayoutCreateInfo layout{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
    layout.setLayoutCount = 1;
    layout.pSetLayouts = &city.textureLayout;
    layout.pushConstantRangeCount = std::size(constants);
    layout.pPushConstantRanges = constants;
    check(VK_CALL(vkCreatePipelineLayout)(vk.device, &layout, nullptr, &city.layout), "vkCreatePipelineLayout");
    VkGraphicsPipelineCreateInfo info{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
    info.stageCount = 2;
    info.pStages = stages;
    info.pVertexInputState = &input;
    info.pInputAssemblyState = &assembly;
    info.pViewportState = &view;
    info.pRasterizationState = &raster;
    info.pMultisampleState = &samples;
    info.pDepthStencilState = &depth;
    info.pColorBlendState = &blend;
    if (options.dynamicViewport) info.pDynamicState = &dynamic;
    info.layout = city.layout;
    info.renderPass = city.renderPass;
    const auto create = [&](VkPipeline& made, const char* what) {
        check(VK_CALL(vkCreateGraphicsPipelines)(vk.device, VK_NULL_HANDLE, 1, &info, nullptr, &made), what);
        const bool culls = raster.cullMode != VK_CULL_MODE_NONE, tests = depth.depthTestEnable, blends = attachment.blendEnable;
        city.pipelineStates[made] = {raster.cullMode, culls ? uint32_t(raster.frontFace) : 0u, depth.depthTestEnable,
                                     tests ? depth.depthWriteEnable : 0u, tests ? uint32_t(depth.depthCompareOp) : 0u,
                                     attachment.blendEnable, blends ? uint32_t(attachment.srcColorBlendFactor) : 0u,
                                     blends ? uint32_t(attachment.dstColorBlendFactor) : 0u};
    };
    create(city.pipeline, "vkCreateGraphicsPipelines (city)");
    if (options.vehicleExterior) {
        raster.cullMode = VK_CULL_MODE_BACK_BIT;
        create(city.vehicleExteriorPipeline, "vkCreateGraphicsPipelines (vehicle exterior)");
        raster.cullMode = VK_CULL_MODE_NONE;
    }
    city.materialPipelines[0] = {city.pipeline, city.vehicleExteriorPipeline, VK_NULL_HANDLE, VK_NULL_HANDLE};
    // OG-168: one pipeline per built-in material type whose original renderer has a city
    // material path (retail_material_renderer.h); its blend state is the renderer's glBlendFunc.
    for (uint32_t type = 1; type < city.materialPipelines.size(); ++type) {
        const auto mode = static_cast<CityMaterialMode>(type);
        if (!cityMaterialModeSupported(mode)) continue;
        const auto renderer = RetailMaterialRenderer(retailBuiltInMaterialRendererClass(type)).state(type);
        const bool transparent = cityMaterialTransparent(mode);
        if (renderer.blend != transparent || renderer.blendFromMaterial)
            throw std::runtime_error("Original material renderer blend state differs from its transparency");
        // Retail option 0x40 is clear by default: transparent materials do not write depth.
        depth.depthWriteEnable = transparent ? VK_FALSE : VK_TRUE;
        attachment.blendEnable = transparent ? VK_TRUE : VK_FALSE;
        attachment.srcColorBlendFactor = transparent ? glBlendFactor(renderer.blendSrc) : VK_BLEND_FACTOR_SRC_ALPHA;
        attachment.dstColorBlendFactor = transparent ? glBlendFactor(renderer.blendDst) : VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        // glBlendFunc applies the same factors to color and alpha. For the alpha channel
        // ONE_MINUS_SRC_COLOR is 1 - As, which ONE_MINUS_SRC_ALPHA states directly.
        attachment.srcAlphaBlendFactor = attachment.srcColorBlendFactor;
        attachment.dstAlphaBlendFactor = attachment.dstColorBlendFactor == VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR
            ? VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA : attachment.dstColorBlendFactor;
        auto& pipelines = city.materialPipelines[type];
        for (const uint32_t untested : {0u, 2u}) {
            if (untested && !(options.withoutDepthTest && transparent)) continue;
            depth.depthTestEnable = untested ? VK_FALSE : VK_TRUE;
            create(pipelines[untested], "vkCreateGraphicsPipelines (retail material)");
            if (city.vehicleExteriorPipeline) {
                raster.cullMode = VK_CULL_MODE_BACK_BIT;
                create(pipelines[untested + 1], "vkCreateGraphicsPipelines (retail exterior material)");
                raster.cullMode = VK_CULL_MODE_NONE;
            }
        }
        depth.depthTestEnable = VK_TRUE;
    }
    if (options.sky) {
        // OG-132 sky box, type 28: the original setBasicRenderStates 0x2c6661 for its flags
        // (4, 2, 256, 16 off) keeps GL_DEPTH_TEST/LEQUAL and GL_CULL_FACE(BACK), with depth mask
        // off. The custom renderer (onSetMaterial 0x2d6af1, GL_DECAL) sets no blending and is
        // not transparent. Culling uses the vehicle exterior pipeline's front-face mapping.
        // OG-168: the custom renderer class has the sky DECAL path and issues no blend call.
        const RetailMaterialRenderer custom(RetailMaterialRendererClass::customVertexColorAlpha);
        if (retailVulkanMaterialPath(custom.rendererClass, retailSkyBoxMaterialType) != RetailVulkanMaterialPath::skyDecal ||
            custom.state(retailSkyBoxMaterialType).blend)
            throw std::runtime_error("The sky pipeline does not match the custom material renderer");
        depth.depthTestEnable = VK_TRUE;
        depth.depthWriteEnable = VK_FALSE;
        attachment.blendEnable = VK_FALSE;
        raster.cullMode = VK_CULL_MODE_BACK_BIT;
        create(city.skyPipeline, "vkCreateGraphicsPipelines (sky box)");
        // Sun glow, type 13 trans_add with flags 2/128/256/512 off: depth test and culling off,
        // depth mask off, glBlendFunc(SRC_ALPHA, ONE) from the trans_add renderer.
        depth.depthTestEnable = VK_FALSE;
        raster.cullMode = VK_CULL_MODE_NONE;
        const auto additive = RetailMaterialRenderer(RetailMaterialRendererClass::transparentAddColor)
                                  .state(static_cast<uint32_t>(CityMaterialMode::additive));
        attachment.blendEnable = VK_TRUE;
        attachment.srcColorBlendFactor = attachment.srcAlphaBlendFactor = glBlendFactor(additive.blendSrc);
        attachment.dstColorBlendFactor = attachment.dstAlphaBlendFactor = glBlendFactor(additive.blendDst);
        create(city.sunGlowPipeline, "vkCreateGraphicsPipelines (sun glow)");
        depth.depthTestEnable = depth.depthWriteEnable = VK_TRUE;
        attachment.blendEnable = VK_FALSE;
    }
    if (options.overlay) {
        depth.depthTestEnable = depth.depthWriteEnable = VK_FALSE;
        attachment.blendEnable = VK_TRUE;
        attachment.srcColorBlendFactor = VK_BLEND_FACTOR_SRC_ALPHA;
        attachment.dstColorBlendFactor = VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
        attachment.srcAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        attachment.dstAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        create(city.captionPipeline, "vkCreateGraphicsPipelines (caption)");
    }
}
