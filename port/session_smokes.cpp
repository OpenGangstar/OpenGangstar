#include "session_smokes.h"

#include "IFileStream.h"
#include "intro_movie.h"
#include "menu_navigation.h" // OG-705
#include "menu_runtime_fx.h"
#include "menu_swf.h"
#include "private_desktop.h"
#include "retail_device_screen.h"
#include "retail_fog.h"
#include "retail_mission.h"
#include "retail_save.h"
#include "retail_script_vm.h"
#include "session_achievement_smoke.h"
#include "session_damage_smoke.h"
#include "startup_logo.h"
#include "startup_movie_skip.h"
#include "StateMachine.h"
#include "window_pause.h"
#include "world_material_pipelines.h"
#include "world_session.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <filesystem>
#include <iostream>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <stdexcept>
#include <utility>
#include <vector>

namespace {
// Draws every material mode with the session's own pipelines, descriptors and constants into an image of its own and compares
// the pixels with the original's GL equations. `fog` is the driver's fog that the pipelines were made with. The pipelines take
// the viewport and the scissor with each command buffer (OG-752).
void verifyCityMaterialPixels(CityMaterialPipelines& city, const RetailVideoDriverFog& fog)
{
    auto& vk = city.context;
    const auto colorFormat = city.targetFormat;
    const auto size = city.targetSize;
    struct RestoreStages {
        Vulkan& context;
        CityMaterialStageState saved;
        ~RestoreStages() { context.materialStages = saved; }
    } restore{vk, vk.materialStages};
    struct Proof {
        Vulkan& context;
        VkImage image = VK_NULL_HANDLE;
        VkImageView view = VK_NULL_HANDLE;
        VkDeviceMemory imageMemory = VK_NULL_HANDLE, bufferMemory = VK_NULL_HANDLE;
        VkRenderPass pass = VK_NULL_HANDLE;
        VkFramebuffer frame = VK_NULL_HANDLE;
        VkBuffer buffer = VK_NULL_HANDLE;
        VkDescriptorPool descriptors = VK_NULL_HANDLE;
        VkCommandPool commands = VK_NULL_HANDLE;
        std::array<CityTexture, 4> textures;
        ~Proof() {
            auto& vk = context;
            VK_CALL(vkDeviceWaitIdle)(vk.device);
            if (commands) VK_CALL(vkDestroyCommandPool)(vk.device, commands, nullptr);
            if (frame) VK_CALL(vkDestroyFramebuffer)(vk.device, frame, nullptr);
            if (pass) VK_CALL(vkDestroyRenderPass)(vk.device, pass, nullptr);
            if (descriptors) VK_CALL(vkDestroyDescriptorPool)(vk.device, descriptors, nullptr);
            if (view) VK_CALL(vkDestroyImageView)(vk.device, view, nullptr);
            if (image) VK_CALL(vkDestroyImage)(vk.device, image, nullptr);
            if (imageMemory) VK_CALL(vkFreeMemory)(vk.device, imageMemory, nullptr);
            if (buffer) VK_CALL(vkDestroyBuffer)(vk.device, buffer, nullptr);
            if (bufferMemory) VK_CALL(vkFreeMemory)(vk.device, bufferMemory, nullptr);
            for (const auto& texture : textures) {
                if (texture.view) VK_CALL(vkDestroyImageView)(vk.device, texture.view, nullptr);
                if (texture.image) VK_CALL(vkDestroyImage)(vk.device, texture.image, nullptr);
                if (texture.memory) VK_CALL(vkFreeMemory)(vk.device, texture.memory, nullptr);
            }
        }
    } proof{vk};
    for (size_t i = 0; i < 2; ++i)
        uploadCityTexture(vk, proof.textures[i], Image{1, 1, {uint32_t((128 - i) << 24) | 0x00ffffff}});
    constexpr std::array<uint32_t, 4> basePixels{0x99408020, 0x66802040, 0xcc204080, 0xff102030};
    constexpr std::array<uint32_t, 4> secondPixels{0x40204080, 0x80602010, 0xc0206040, 0xe0103050};
    uploadCityTexture(vk, proof.textures[2], Image{2, 2, {basePixels.begin(), basePixels.end()}});
    uploadCityTexture(vk, proof.textures[3], Image{2, 2, {secondPixels.begin(), secondPixels.end()}});
    VkImageCreateInfo image{VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO};
    image.imageType = VK_IMAGE_TYPE_2D;
    image.format = colorFormat;
    image.extent = {size.width, size.height, 1};
    image.mipLevels = image.arrayLayers = 1;
    image.samples = VK_SAMPLE_COUNT_1_BIT;
    image.usage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    check(VK_CALL(vkCreateImage)(vk.device, &image, nullptr, &proof.image), "vkCreateImage (material proof)");
    VkMemoryRequirements requirements{};
    VK_CALL(vkGetImageMemoryRequirements)(vk.device, proof.image, &requirements);
    proof.imageMemory = allocate(vk, requirements, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    check(VK_CALL(vkBindImageMemory)(vk.device, proof.image, proof.imageMemory, 0), "vkBindImageMemory (material proof)");
    proof.view = imageView(vk, proof.image, colorFormat, VK_IMAGE_ASPECT_COLOR_BIT);
    const VkAttachmentDescription attachments[]{
        {0, colorFormat, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_STORE,
         VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
         VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL},
        {0, city.depthFormat, VK_SAMPLE_COUNT_1_BIT, VK_ATTACHMENT_LOAD_OP_CLEAR, VK_ATTACHMENT_STORE_OP_DONT_CARE,
         VK_ATTACHMENT_LOAD_OP_DONT_CARE, VK_ATTACHMENT_STORE_OP_DONT_CARE,
         VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL}
    };
    const VkAttachmentReference color{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
    const VkAttachmentReference depth{1, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL};
    VkSubpassDescription subpass{};
    subpass.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
    subpass.colorAttachmentCount = 1;
    subpass.pColorAttachments = &color;
    subpass.pDepthStencilAttachment = &depth;
    VkRenderPassCreateInfo pass{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
    pass.attachmentCount = 2;
    pass.pAttachments = attachments;
    pass.subpassCount = 1;
    pass.pSubpasses = &subpass;
    // OG-445: the proof draws with the scene pass's pipelines, so it takes that pass's dependency (it had none:
    // VUID-vkCmdDraw-renderPass-02684 on every proof draw). Its copy after the pass keeps its own barrier below.
    const auto dependency = citySubpassDependency();
    pass.dependencyCount = 1;
    pass.pDependencies = &dependency;
    check(VK_CALL(vkCreateRenderPass)(vk.device, &pass, nullptr, &proof.pass), "vkCreateRenderPass (material proof)");
    const VkImageView views[]{proof.view, city.depthView};
    VkFramebufferCreateInfo frame{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
    frame.renderPass = proof.pass;
    frame.attachmentCount = 2;
    frame.pAttachments = views;
    frame.width = size.width;
    frame.height = size.height;
    frame.layers = 1;
    check(VK_CALL(vkCreateFramebuffer)(vk.device, &frame, nullptr, &proof.frame), "vkCreateFramebuffer (material proof)");
    std::vector<CityVertex> vertices;
    for (size_t quad = 0; quad < 7; ++quad)
        for (const auto& xy : std::array<std::array<float, 2>, 6>{{{-1, -1}, {1, -1}, {1, 1}, {-1, -1}, {1, 1}, {-1, 1}}}) {
            CityVertex vertex{{xy[0] + (quad == 3 ? 4.f : 0.f), xy[1], quad == 1 ? 0.5f : 0.25f},
                quad >= 2 ? std::array<float, 2>{0.25f, 0.25f} : std::array<float, 2>{0.5f, 0.5f},
                quad == 1 ? std::array<float, 4>{0, 0, 1, 1} : std::array<float, 4>{1, 0, 0, 0.25f},
                {-0.35f, -0.45f, 1}};
            vertex.auxiliaryUv = {0.25f, 0.25f};
            vertex.reflectionNormal = {0.5f, -0.5f, 2.f, quad == 4 ? 0.f : 1.f};
            if (quad >= 5) {
                vertex.color = {51.f / 255, 153.f / 255, 230.f / 255, 64.f / 255};
                vertex.normal = quad == 5 ? std::array<float, 3>{1, 2, 3} : std::array<float, 3>{-1, -2, -3};
            }
            vertices.push_back(vertex);
        }
    const VkDeviceSize pixelOffset = vertices.size() * sizeof(CityVertex);
    VkPhysicalDeviceProperties properties{};
    VK_CALL(vkGetPhysicalDeviceProperties)(vk.gpu, &properties);
    const auto alignment = properties.limits.minUniformBufferOffsetAlignment;
    const VkDeviceSize matrixStride = (sizeof(CityUvConstants) + alignment - 1) / alignment * alignment;
    const VkDeviceSize matrixOffset = (pixelOffset + 4 + alignment - 1) / alignment * alignment;
    VkBufferCreateInfo buffer{VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO};
    buffer.size = matrixOffset + 3 * matrixStride;
    buffer.usage = VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT;
    check(VK_CALL(vkCreateBuffer)(vk.device, &buffer, nullptr, &proof.buffer), "vkCreateBuffer (material proof)");
    VK_CALL(vkGetBufferMemoryRequirements)(vk.device, proof.buffer, &requirements);
    proof.bufferMemory = allocate(vk, requirements, VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
    check(VK_CALL(vkBindBufferMemory)(vk.device, proof.buffer, proof.bufferMemory, 0), "vkBindBufferMemory (material proof)");
    void* mapped = nullptr;
    check(VK_CALL(vkMapMemory)(vk.device, proof.bufferMemory, 0, buffer.size, 0, &mapped), "vkMapMemory (material proof)");
    std::memcpy(mapped, vertices.data(), static_cast<size_t>(pixelOffset));
    for (size_t i = 0; i < 3; ++i) {
        auto first = cityIdentityTextureTransform, second = cityIdentityTextureTransform;
        if (i == 1) first[2] = 0.5f;
        if (i == 2) second[2] = 0.5f;
        const auto matrices = cityUvConstants(first, second);
        std::memcpy(static_cast<char*>(mapped) + matrixOffset + i * matrixStride, &matrices, sizeof matrices);
    }
    VK_CALL(vkUnmapMemory)(vk.device, proof.bufferMemory);
    const VkDescriptorPoolSize poolSizes[]{
        {VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 12}, {VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, 6}};
    VkDescriptorPoolCreateInfo pool{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
    pool.maxSets = 6;
    pool.poolSizeCount = std::size(poolSizes);
    pool.pPoolSizes = poolSizes;
    check(VK_CALL(vkCreateDescriptorPool)(vk.device, &pool, nullptr, &proof.descriptors), "vkCreateDescriptorPool (material proof)");
    const VkDescriptorSetLayout layouts[]{city.textureLayout, city.textureLayout, city.textureLayout, city.textureLayout, city.textureLayout};
    VkDescriptorSetAllocateInfo sets{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
    sets.descriptorPool = proof.descriptors;
    sets.descriptorSetCount = 5;
    sets.pSetLayouts = layouts;
    std::array<VkDescriptorSet, 5> descriptors{};
    check(VK_CALL(vkAllocateDescriptorSets)(vk.device, &sets, descriptors.data()), "vkAllocateDescriptorSets (material proof)");
    for (size_t i = 0; i < descriptors.size(); ++i) {
        const VkDescriptorImageInfo images[]{
            {city.sampler, proof.textures[i < 2 ? i : 2].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL},
            {city.sampler, proof.textures[i < 2 ? i : 3].view, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL}};
        const VkDescriptorBufferInfo matrix{i < 2 ? city.uvBuffer : proof.buffer,
            i < 2 ? 0 : matrixOffset + (i - 2) * matrixStride, sizeof(CityUvConstants)};
        VkWriteDescriptorSet writes[3]{};
        for (uint32_t slot = 0; slot < 3; ++slot) {
            writes[slot].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            writes[slot].dstSet = descriptors[i];
            writes[slot].dstBinding = slot;
            writes[slot].descriptorCount = 1;
            writes[slot].descriptorType = slot == 2 ? VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER : VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            if (slot == 2) writes[slot].pBufferInfo = &matrix;
            else writes[slot].pImageInfo = &images[slot];
        }
        VK_CALL(vkUpdateDescriptorSets)(vk.device, std::size(writes), writes, 0, nullptr);
    }
    // Exercise the production one-stage descriptor writer with a nonuniform image and its real identity buffer.
    allocateCityTextureDescriptor(city, proof.textures[2], proof.descriptors, city.sampler);
    VkCommandPoolCreateInfo commands{VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO};
    commands.queueFamilyIndex = vk.family;
    check(VK_CALL(vkCreateCommandPool)(vk.device, &commands, nullptr, &proof.commands), "vkCreateCommandPool (material proof)");
    VkCommandBufferAllocateInfo allocateCommands{VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO};
    allocateCommands.commandPool = proof.commands;
    allocateCommands.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
    allocateCommands.commandBufferCount = 1;
    VkCommandBuffer command = VK_NULL_HANDLE;
    check(VK_CALL(vkAllocateCommandBuffers)(vk.device, &allocateCommands, &command), "vkAllocateCommandBuffers (material proof)");
    using Mode = CityMaterialMode;
    enum class StageCase { legacy, rgba, rgb, disabledFirst, disabledSecond, firstTransform,
                           secondTransform, rotatedView, missingNormal, inheritedAlpha, interveningOneStage, carryAlpha };
    enum class PrimaryCase { legacy, stream, current, noLighting, vertexFlag, trackedCurrent, noStream, oppositeNormal,
                             wreckStream, wreckCurrent, fogNear, fogMiddle, fogFar, fogOff };
    // OG-237: the eye distance (camera w) of a fog case; the flag-16 material state enables GL_FOG
    // except in fogOff.
    const auto fogDistance = [](PrimaryCase primary) {
        return primary == PrimaryCase::fogNear ? 4000.f : primary == PrimaryCase::fogMiddle ? 16500.f :
               primary == PrimaryCase::fogFar || primary == PrimaryCase::fogOff ? 30000.f : 0.f;
    };
    struct Case {
        const char* name;
        Mode mode;
        bool lowAlpha = false, behind = false, equalDepth = false;
        StageCase stages = StageCase::legacy;
        PrimaryCase primary = PrimaryCase::legacy;
    };
    constexpr Case cases[]{
        {"solid modulation", Mode::solid}, {"alpha channel", Mode::alphaChannel}, {"additive", Mode::additive},
        {"alpha reference passes", Mode::alphaReference}, {"alpha reference discards", Mode::alphaReference, true},
        {"texture vertex alpha", Mode::textureVertexAlpha},
        {"alpha depth writes disabled", Mode::alphaChannel, false, true},
        {"additive depth writes disabled", Mode::additive, false, true},
        {"solid depth writes enabled", Mode::solid, false, true},
        {"alpha reference depth writes enabled", Mode::alphaReference, false, true},
        {"equal depth passes", Mode::solid, false, true, true},
        {"lightmap RGBA ignores primary RGB and stage1 alpha", Mode::lightmap, false, false, false, StageCase::rgba},
        {"lightmap RGB preserves primary alpha before squaring", Mode::lightmap, false, false, false, StageCase::rgb},
        {"lightmap disabled first stage", Mode::lightmap, false, false, false, StageCase::disabledFirst},
        {"lightmap disabled second stage", Mode::lightmap, false, false, false, StageCase::disabledSecond},
        {"lightmap authored UV1 and static stage1 matrix", Mode::lightmap, false, false, false, StageCase::secondTransform},
        {"lightmap static stage0 matrix", Mode::lightmap, false, false, false, StageCase::firstTransform},
        {"reflection fresh alpha and nonunit normal", Mode::reflection, false, false, false, StageCase::rgba},
        {"reflection camera view rotation", Mode::reflection, false, false, false, StageCase::rotatedView},
        {"reflection missing float normals retains authored UV1", Mode::reflection, false, false, false, StageCase::missingNormal},
        {"reflection static stage1 matrix after texgen", Mode::reflection, false, false, false, StageCase::secondTransform},
        {"reflection inherited lightmap alpha", Mode::reflection, false, false, false, StageCase::inheritedAlpha},
        {"reflection alpha survives intervening one-stage bind", Mode::reflection, false, false, false, StageCase::interveningOneStage},
        {"transparent reflection screen RGB and alpha", Mode::transparentReflection, false, false, false, StageCase::rgba},
        {"transparent reflection inherited alpha", Mode::transparentReflection, false, false, false, StageCase::inheritedAlpha},
        {"lightmap writes depth", Mode::lightmap, false, true, false, StageCase::rgba},
        {"reflection writes depth", Mode::reflection, false, true, false, StageCase::rgba},
        {"transparent reflection does not write depth", Mode::transparentReflection, false, true, false, StageCase::rgba},
        {"lightmap primes next command buffer", Mode::lightmap, false, false, false, StageCase::rgba},
        {"reflection inherits across command buffers", Mode::reflection, false, false, false, StageCase::carryAlpha},
        {"literal RGBA stream without material multiplication", Mode::solid, false, false, false, StageCase::legacy, PrimaryCase::stream},
        {"literal RGBA current without stream multiplication", Mode::solid, false, false, false, StageCase::legacy, PrimaryCase::current},
        {"flag2 false uses stream despite public flag4 false", Mode::solid, false, false, false, StageCase::legacy, PrimaryCase::noLighting},
        {"public flag4 true restores stream", Mode::solid, false, false, false, StageCase::legacy, PrimaryCase::vertexFlag},
        {"internal flags4 tracks color but does not select stream", Mode::solid, false, false, false, StageCase::legacy, PrimaryCase::trackedCurrent},
        {"absent primary stream uses current", Mode::solid, false, false, false, StageCase::legacy, PrimaryCase::noStream},
        {"opposite normals preserve literal primary brightness", Mode::solid, false, false, false, StageCase::legacy, PrimaryCase::oppositeNormal},
        {"additive stream alpha", Mode::additive, false, false, false, StageCase::legacy, PrimaryCase::stream},
        {"additive current alpha", Mode::additive, false, false, false, StageCase::legacy, PrimaryCase::current},
        {"alpha14 stream RGB and texture alpha", Mode::alphaChannel, false, false, false, StageCase::legacy, PrimaryCase::stream},
        {"alpha14 current RGB and texture alpha", Mode::alphaChannel, false, false, false, StageCase::legacy, PrimaryCase::current},
        {"alpha15 stream RGB and texture alpha", Mode::alphaReference, false, false, false, StageCase::legacy, PrimaryCase::stream},
        {"alpha15 current RGB and texture alpha", Mode::alphaReference, false, false, false, StageCase::legacy, PrimaryCase::current},
        {"mode25 stream alpha", Mode::textureVertexAlpha, false, false, false, StageCase::legacy, PrimaryCase::stream},
        {"mode25 current alpha", Mode::textureVertexAlpha, false, false, false, StageCase::legacy, PrimaryCase::current},
        {"wreck flag2 false keeps authored stream", Mode::solid, false, false, false, StageCase::legacy, PrimaryCase::wreckStream},
        {"wreck current literal byte25 25 35", Mode::solid, false, false, false, StageCase::legacy, PrimaryCase::wreckCurrent},
        {"fog flag16 inside GL_FOG_START keeps the color", Mode::solid, false, false, false, StageCase::legacy, PrimaryCase::fogNear},
        {"fog flag16 linear factor 0.5", Mode::solid, false, false, false, StageCase::legacy, PrimaryCase::fogMiddle},
        {"fog flag16 beyond GL_FOG_END is the fog color", Mode::solid, false, false, false, StageCase::legacy, PrimaryCase::fogFar},
        {"fog flag16 off leaves a distant draw unfogged", Mode::solid, false, false, false, StageCase::legacy, PrimaryCase::fogOff}
    };
    constexpr std::array<float, 4> background{0.125f, 0.25f, 0.375f, 0.75f};
    const bool bgra = colorFormat == VK_FORMAT_B8G8R8A8_UNORM || colorFormat == VK_FORMAT_B8G8R8A8_SRGB;
    const bool srgb = colorFormat == VK_FORMAT_B8G8R8A8_SRGB || colorFormat == VK_FORMAT_R8G8B8A8_SRGB;
    for (const auto& test : cases) {
        const bool twoStage = test.stages != StageCase::legacy;
        if (test.stages != StageCase::carryAlpha) vk.materialStages = {};
        const bool previousSquared = test.stages == StageCase::inheritedAlpha ||
            test.stages == StageCase::interveningOneStage || test.stages == StageCase::carryAlpha;
        check(VK_CALL(vkResetCommandPool)(vk.device, proof.commands, 0), "vkResetCommandPool (material proof)");
        VkCommandBufferBeginInfo start{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
        start.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
        check(VK_CALL(vkBeginCommandBuffer)(command, &start), "vkBeginCommandBuffer (material proof)");
        VkClearValue clear[2]{};
        std::copy(background.begin(), background.end(), clear[0].color.float32);
        clear[1].depthStencil = {1, 0};
        VkRenderPassBeginInfo begin{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
        begin.renderPass = proof.pass;
        begin.framebuffer = proof.frame;
        begin.renderArea = {{0, 0}, size};
        begin.clearValueCount = 2;
        begin.pClearValues = clear;
        VK_CALL(vkCmdBeginRenderPass)(command, &begin, VK_SUBPASS_CONTENTS_INLINE);
        const VkViewport viewport{0, 0, float(size.width), float(size.height), 0, 1};
        VK_CALL(vkCmdSetViewport)(command, 0, 1, &viewport);
        VK_CALL(vkCmdSetScissor)(command, 0, 1, &begin.renderArea);
        const VkDeviceSize offset = 0;
        VK_CALL(vkCmdBindVertexBuffers)(command, 0, 1, &proof.buffer, &offset);
        const auto draw = [&](Mode mode, uint32_t first, bool equal) {
            const auto pipeline = city.materialPipelines.at(static_cast<size_t>(mode))[0];
            VK_CALL(vkCmdBindPipeline)(command, VK_PIPELINE_BIND_POINT_GRAPHICS, pipeline);
            const bool materialQuad = twoStage && first != 6;
            const auto descriptor = test.primary != PrimaryCase::legacy ? proof.textures[2].descriptor : descriptors[materialQuad ?
                test.stages == StageCase::firstTransform ? 3 : test.stages == StageCase::secondTransform ? 4 : 2 :
                first ? 0 : test.lowAlpha ? 1 : 0];
            VK_CALL(vkCmdBindDescriptorSets)(command, VK_PIPELINE_BIND_POINT_GRAPHICS, city.layout,
                                             0, 1, &descriptor, 0, nullptr);
            // A fog case scales every row by its eye distance d: the same NDC quad with w = d.
            const float scale = first == 30 && fogDistance(test.primary) > 0 ? fogDistance(test.primary) : 1.f;
            const CityCameraMatrix camera{{{scale, 0, 0, 0}, {0, scale, 0, 0}, {0, 0, scale, equal ? -0.25f : 0},
                                           {0, 0, 0, scale}}};
            CityFragmentConstants fragment{{first == 6 ? 1.f : 0.6f, 1, 1, mode == Mode::alphaReference ? 0.5f : 0},
                                                  1, static_cast<uint32_t>(mode), first == 6 ? 1.f : 0.4f};
            if (test.primary != PrimaryCase::legacy) {
                CitySurface surface{};
                surface.tintAndCutoff = {1, 1, 1, mode == Mode::alphaReference ? 0.5f : 0};
                surface.materialMode = mode;
                surface.material.emplace();
                surface.material->setColor(0xb31a4dcc, 0);
                surface.material->setColor(0xff112233, 1);
                surface.primaryStreamPresent = test.primary != PrimaryCase::noStream && test.primary != PrimaryCase::wreckCurrent;
                if (test.primary == PrimaryCase::current || test.primary == PrimaryCase::noLighting ||
                    test.primary == PrimaryCase::vertexFlag || test.primary == PrimaryCase::trackedCurrent)
                    surface.material->setFlag(4, false);
                if (test.primary == PrimaryCase::noLighting) surface.material->setFlag(2, false);
                if (test.primary == PrimaryCase::vertexFlag) surface.material->setFlag(4, true);
                if (test.primary == PrimaryCase::trackedCurrent) surface.material->setColor(0xb31a4dcc, 1);
                if (test.primary == PrimaryCase::fogNear || test.primary == PrimaryCase::fogMiddle ||
                    test.primary == PrimaryCase::fogFar)
                    surface.material->setFlag(retailMaterialFogFlag, true);
                fragment = cityFragment(surface, 1);
                if (test.primary == PrimaryCase::wreckStream || test.primary == PrimaryCase::wreckCurrent) {
                    auto wreck = *surface.material;
                    wreck.setFlag(2, false);
                    wreck.setColor(0xff231919, 0);
                    fragment = cityFragment(surface, 1, &wreck);
                }
            }
            vk.materialStages.bind(mode);
            if (materialQuad) fragment.stageState = (test.stages == StageCase::rgb ? 1u : 0u) |
                (test.stages == StageCase::disabledSecond ? 0u : 2u) |
                (vk.materialStages.alpha == CityStageOneAlpha::previousSquared ? 4u : 0u) |
                (test.stages == StageCase::disabledFirst ? 0u : 8u);
            VK_CALL(vkCmdPushConstants)(command, city.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT, 0, sizeof camera, camera.data());
            auto reflectionView = std::array<std::array<float, 4>, 2>{{{1, 0, 0, 0}, {0, 1, 0, 0}}};
            if (test.stages == StageCase::rotatedView) reflectionView = {{{0, 1, 0, 0}, {-1, 0, 0, 0}}};
            VK_CALL(vkCmdPushConstants)(command, city.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                        96, sizeof reflectionView, reflectionView.data());
            VK_CALL(vkCmdPushConstants)(command, city.layout, VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT,
                                        sizeof camera, sizeof fragment, &fragment);
            VK_CALL(vkCmdDraw)(command, 6, 1, first, 0);
        };
        if (test.stages == StageCase::inheritedAlpha || test.stages == StageCase::interveningOneStage)
            draw(Mode::lightmap, 18, false); // Clipped geometry still executes material binding.
        if (test.stages == StageCase::interveningOneStage) draw(Mode::alphaChannel, 18, false);
        draw(test.mode, test.primary != PrimaryCase::legacy ? test.primary == PrimaryCase::oppositeNormal ? 36 : 30 :
             twoStage ? test.stages == StageCase::missingNormal ? 24 : 12 : 0, false);
        if (test.behind) draw(Mode::solid, 6, test.equalDepth);
        VK_CALL(vkCmdEndRenderPass)(command);
        VkImageMemoryBarrier imageBarrier{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        imageBarrier.srcAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        imageBarrier.dstAccessMask = VK_ACCESS_TRANSFER_READ_BIT;
        // OG-445 review: this barrier performs the transition to the copy's layout. A render pass final layout
        // transition would run in the implicit outgoing dependency (dstStage BOTTOM_OF_PIPE), which this barrier's
        // COLOR_ATTACHMENT_OUTPUT scope does not chain with (SYNC-HAZARD-READ-AFTER-WRITE on every readback).
        imageBarrier.oldLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        imageBarrier.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        imageBarrier.srcQueueFamilyIndex = imageBarrier.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        imageBarrier.image = proof.image;
        imageBarrier.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        VK_CALL(vkCmdPipelineBarrier)(command, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT,
                                      VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr, 0, nullptr, 1, &imageBarrier);
        VkBufferImageCopy copy{};
        copy.bufferOffset = pixelOffset;
        copy.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        copy.imageOffset = {int32_t(size.width / 2), int32_t(size.height / 2), 0};
        copy.imageExtent = {1, 1, 1};
        VK_CALL(vkCmdCopyImageToBuffer)(command, proof.image, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, proof.buffer, 1, &copy);
        VkBufferMemoryBarrier host{VK_STRUCTURE_TYPE_BUFFER_MEMORY_BARRIER};
        host.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        host.dstAccessMask = VK_ACCESS_HOST_READ_BIT;
        host.srcQueueFamilyIndex = host.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        host.buffer = proof.buffer;
        host.offset = pixelOffset;
        host.size = 4;
        VK_CALL(vkCmdPipelineBarrier)(command, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_HOST_BIT,
                                      0, 0, nullptr, 1, &host, 0, nullptr);
        check(VK_CALL(vkEndCommandBuffer)(command), "vkEndCommandBuffer (material proof)");
        VkSubmitInfo submit{VK_STRUCTURE_TYPE_SUBMIT_INFO};
        submit.commandBufferCount = 1;
        submit.pCommandBuffers = &command;
        check(VK_CALL(vkQueueSubmit)(vk.queue, 1, &submit, VK_NULL_HANDLE), "vkQueueSubmit (material proof)");
        check(VK_CALL(vkQueueWaitIdle)(vk.queue), "vkQueueWaitIdle (material proof)");
        std::array<uint8_t, 4> pixel{};
        check(VK_CALL(vkMapMemory)(vk.device, proof.bufferMemory, 0, buffer.size, 0, &mapped), "vkMapMemory (material pixel)");
        std::memcpy(pixel.data(), static_cast<const uint8_t*>(mapped) + pixelOffset, pixel.size());
        VK_CALL(vkUnmapMemory)(vk.device, proof.bufferMemory);
        const float textureAlpha = (test.lowAlpha ? 127.f : 128.f) / 255;
        const float alpha = test.mode == Mode::alphaChannel || test.mode == Mode::alphaReference
            ? textureAlpha : textureAlpha * 0.25f * 0.4f;
        auto expected = std::array<float, 4>{0.6f, 0, 0, alpha};
        if (test.lowAlpha && test.mode == Mode::alphaReference) expected = background;
        else if (cityMaterialTransparent(test.mode))
            for (size_t channel = 0; channel < expected.size(); ++channel)
                expected[channel] = expected[channel] * alpha + background[channel] *
                    (test.mode == Mode::additive ? 1.f : 1 - alpha);
        if (twoStage) {
            const auto decode = [](uint32_t pixel) {
                return std::array<float, 4>{float((pixel >> 16) & 255) / 255, float((pixel >> 8) & 255) / 255,
                                          float(pixel & 255) / 255, float(pixel >> 24) / 255};
            };
            const auto base = decode(basePixels[test.stages == StageCase::firstTransform ? 1 : 0]);
            size_t secondIndex = test.mode == Mode::lightmap || test.stages == StageCase::rotatedView ||
                test.stages == StageCase::missingNormal ? 0 : 1;
            if (test.stages == StageCase::secondTransform) secondIndex = 1 - secondIndex;
            const auto second = decode(secondPixels[secondIndex]);
            // Independent original GL equations: stage0 clamps, then stage1 clamps, then framebuffer blends.
            expected = {base[0] * 0.6f, 0, 0, base[3] * 0.1f};
            if (test.mode == Mode::lightmap) {
                expected = {base[0], base[1], base[2], test.stages == StageCase::rgb ? 0.1f : base[3]};
                if (test.stages == StageCase::disabledFirst) expected = {0.6f, 0, 0, 0.1f};
                if (test.stages != StageCase::disabledSecond) {
                    for (size_t channel = 0; channel < 3; ++channel) expected[channel] *= second[channel];
                    expected[3] *= expected[3];
                }
            } else if (test.stages != StageCase::disabledSecond) {
                for (size_t channel = 0; channel < 3; ++channel)
                    expected[channel] = std::min(1.f, expected[channel] + second[channel]);
                expected[3] *= previousSquared ? expected[3] : second[3];
            }
            if (test.mode == Mode::transparentReflection)
                for (size_t channel = 0; channel < 4; ++channel)
                    expected[channel] += background[channel] * (1 - expected[channel]);
        }
        if (test.primary != PrimaryCase::legacy) {
            // Independent literal GL inputs; do not call the production selector or color decoder for expectations.
            const bool current = test.primary == PrimaryCase::current || test.primary == PrimaryCase::trackedCurrent ||
                                 test.primary == PrimaryCase::noStream;
            const std::array<float, 4> primary = test.primary == PrimaryCase::wreckCurrent ?
                std::array<float, 4>{25.f / 255, 25.f / 255, 35.f / 255, 1} :
                current ? std::array<float, 4>{204.f / 255, 77.f / 255, 26.f / 255, 179.f / 255} :
                          std::array<float, 4>{51.f / 255, 153.f / 255, 230.f / 255, 64.f / 255};
            const float alpha = test.mode == Mode::alphaChannel || test.mode == Mode::alphaReference ? 153.f / 255 :
                (153.f / 255) * primary[3];
            expected = {(64.f / 255) * primary[0], (128.f / 255) * primary[1], (32.f / 255) * primary[2], alpha};
            if (test.mode == Mode::additive || test.mode == Mode::alphaChannel || test.mode == Mode::textureVertexAlpha)
                for (size_t channel = 0; channel < 4; ++channel)
                    expected[channel] = expected[channel] * alpha + background[channel] *
                        (test.mode == Mode::additive ? 1.f : 1 - alpha);
            // OG-237: the shader's per-vertex fog against the CPU statement of GL ES 1.1 3.8
            // (retail_fog.h, itself checked against the specification by retail_fog_test).
            if (test.primary == PrimaryCase::fogNear || test.primary == PrimaryCase::fogMiddle ||
                test.primary == PrimaryCase::fogFar)
                expected = retailGlFogBlend(fog, expected, retailGlLinearFogFactor(fog, fogDistance(test.primary)));
        }
        if (test.behind && (test.equalDepth || cityMaterialTransparent(test.mode))) expected = {0, 0, 1, 128.f / 255};
        for (size_t channel = 0; channel < expected.size(); ++channel) {
            float value = std::clamp(expected[channel], 0.f, 1.f);
            if (srgb && channel < 3) value = value <= 0.0031308f ? 12.92f * value : 1.055f * std::pow(value, 1.f / 2.4f) - 0.055f;
            const int wanted = static_cast<int>(std::lround(value * 255));
            const int actual = pixel[bgra && channel < 3 ? 2 - channel : channel];
            if (std::abs(actual - wanted) > 3)
                throw std::runtime_error(std::string("Vulkan material pixel mismatch: ") + test.name +
                    " channel " + std::to_string(channel) + " expected " + std::to_string(wanted) +
                    " observed " + std::to_string(actual));
        }
    }
    std::cout << "Vulkan material pixel checks: " << std::size(cases) << " passed (blend, alpha, cutoff, depth, LEQUAL, two-stage UV/matrices and draw sequences).\n";
    // The set that allocateCityTextureDescriptor made goes with the proof's pool.
    city.descriptorSamplers.erase(proof.textures[2].descriptor);
}

// One run of the smokes over the loop's objects, in the order of run().
struct SessionSmokes : SessionSmokeOptions, SessionSmokeLoop {
    SessionSmokes(const SessionSmokeOptions& options, const SessionSmokeLoop& loop)
        : SessionSmokeOptions(options), SessionSmokeLoop(loop) {}

    // OG-724 (--focus-pause-smoke-test): the messages of a window that loses the focus, sent to this run's own window,
    // which is never activated. `kind` 0 to 5: another window is activated, minimised, the session locked, asleep, a
    // loss that is over before the next frame, minimised by the player (both messages, given back one by one).
    struct {
        int cycles = 0, saves = 0, menus = 0, maps = 0;
        int closed = 0, closedInMission = 0; // OG-739
        int sessionsEnded = 0;               // OG-750
        std::chrono::steady_clock::duration slowestEnd{};
        int displays = 0;
    } awayCounts;

    void sendAway(int kind, bool lose)
    {
        const auto activation = [&] {
            // HIWORD 1 (minimised): DefWindowProc then leaves the keyboard focus where it is.
            SendMessageW(window, WM_ACTIVATE, lose ? WPARAM(WA_INACTIVE) : MAKEWPARAM(WA_ACTIVE, 1), 0);
            if (lose) SendMessageW(window, WM_KILLFOCUS, 0, 0);
        };
        // Messages only: ShowWindow's minimise and restore of the real window took the foreground.
        const auto size = [&] { SendMessageW(window, WM_SIZE, lose ? SIZE_MINIMIZED : SIZE_RESTORED, 0); };
        if (kind == 1) size();
        else if (kind == 2) SendMessageW(window, WM_WTSSESSION_CHANGE, lose ? WTS_SESSION_LOCK : WTS_SESSION_UNLOCK, 0);
        else if (kind == 3) SendMessageW(window, WM_POWERBROADCAST, lose ? PBT_APMSUSPEND : PBT_APMRESUMEAUTOMATIC, 0);
        else activation();
        if (kind == 5) {
            if (!lose && (!pausedTick() || !windowPause->paused()))
                throw std::runtime_error("Focus pause smoke: the minimised window's activation ended the pause.");
            size();
        }
    }

    // One loss and return. Without `expected`, the original's rule on the state before gives it.
    void awayCycle(const std::string& state, int kind, std::optional<AfterPause> expected, int ticks)
    {
        const auto fail = [&](const std::string& what) {
            throw std::runtime_error("Focus pause smoke, " + state + ", loss " + std::to_string(kind) + ": " + what + '.');
        };
        const auto sounds = [&] {
            std::vector<unsigned> playing;
            for (unsigned id = 0; id < applicationSound->soundSlots().size(); ++id)
                if (applicationSound->playing(id)) playing.push_back(id);
            return playing;
        };
        const auto background = [&] {
            if (!onPrivateDesktop()) fail("the window is not on a desktop of its own"); // OG-749
        };
        auto* const session = applicationWorld ? &applicationWorld->session() : nullptr;
        const auto depth = [&] { return menu ? menu->menuHost().depth() : 0; };
        const auto mapView = [&] { return menu ? menu->menuManager().mapView : 0; };
        const auto& hud = applicationHud->hud;
        if (!expected)
            expected = hud.minimap().element.isVisible() && !hud.isLocked() ? AfterPause::pauseMenu
                       : mapView() ? AfterPause::map : AfterPause::same;
        const bool quick = kind == 4, mainMenu = !session;
        const bool loaded = session && session->loader().gameLoaded();
        const auto file = std::filesystem::u8path(assets->getSaveFilesPath()) / retailSaveFilename;
        std::optional<SaveBytes> sampled;
        std::optional<std::filesystem::file_time_type> written;
        const auto savedState = [&] {
            const std::unique_ptr<IFileStream> stream(assets->openSavedFile(retailSaveFilename));
            if (!stream) fail("the game was not saved");
            SaveBytes bytes(static_cast<size_t>(stream->size()));
            stream->seek(0);
            if (stream->read(bytes.data(), bytes.size()) != bytes.size() || bytes != *sampled)
                fail("the save is not the game's state");
            (void)decodeRetailSave(bytes);
        };
        if (loaded) {
            sampled = retailSampleAndSave(session->saveSource());
            if (!sampled) fail("a loaded game has nothing to save");
            std::filesystem::remove(file); // the smoke's own
            if (awayCounts.cycles % 2) {
                // OG-739: the player closes the window here, in any Mission state. The loss that follows finds the
                // application paused and must not write again.
                const auto* const mission = session->host().mission();
                if (!mission) fail("a loaded game has no Mission");
                if (awayCounts.cycles % 4 == 1) {
                    closeApplication();
                } else {
                    // OG-750: Windows asks, another program says no, Windows asks again and ends the session.
                    windowPause->onSessionEnd(closeApplication); // it is called once
                    const auto quits = [] { // Windows gives WM_QUIT after every other message
                        MSG next{};
                        while (PeekMessageW(&next, nullptr, 0, 0, PM_REMOVE)) {
                            if (next.message == WM_QUIT) return true;
                            DispatchMessageW(&next);
                        }
                        return false;
                    };
                    for (const BOOL ends : {FALSE, TRUE}) {
                        if (!SendMessageW(window, WM_QUERYENDSESSION, 0, 0)) fail("the game does not let the session end");
                        if (std::filesystem::exists(file)) fail("Windows' question alone saved the game");
                        const auto asked = std::chrono::steady_clock::now();
                        if (SendMessageW(window, WM_ENDSESSION, WPARAM(ends), 0) != 0) fail("WM_ENDSESSION was not answered");
                        // Printed, not judged: the save waits for the disk, which other programs may keep busy.
                        awayCounts.slowestEnd = std::max(awayCounts.slowestEnd, std::chrono::steady_clock::now() - asked);
                        if (std::filesystem::exists(file) != bool(ends)) fail("the session's end did not decide the save");
                        if (quits() != bool(ends))
                            fail("the session's end did not decide the end of the program");
                    }
                    ++awayCounts.sessionsEnded;
                }
                savedState();
                ++awayCounts.closed;
                awayCounts.closedInMission += mission->getState() == 4;
            }
        } else if (std::filesystem::exists(file)) {
            written = std::filesystem::last_write_time(file);
        }
        const auto saved = [&] {
            if (loaded) {
                savedState();
            } else if (std::filesystem::exists(file) != written.has_value() ||
                       (written && std::filesystem::last_write_time(file) != *written)) {
                fail("a save was written that the original does not write");
            }
        };
        StateBase* const top = retailStateMachineTop(machine);
        const auto frame = vk.frame;
        const auto depthBefore = depth();
        background();
        // The hours away, and the part of a millisecond before them. A smoke counts its own time and does not see these.
        lastTick -= std::chrono::hours(1);
        applicationClock = 0.5;
        vk.waited = dispatched = std::chrono::hours(1);
        // Every fifth loss loses the display too, the device or the swapchain by turns.
        const bool displayLost = !quick && awayCounts.cycles % 5 == 2;
        const auto displayLoss = awayCounts.cycles % 2 ? VulkanRecovery::device : VulkanRecovery::swapchain;
        if (displayLost) vk.loss = displayLoss;
        sendAway(kind, true);
        if (quick) sendAway(kind, false);
        for (int tick = 0; !quick && tick < ticks; ++tick) {
            if (!pausedTick() || !windowPause->paused()) fail("a frame ran");
            if (session) smokeClock.advance(20000);
            if (vk.frame != frame) fail("a picture was drawn");
            if (displayLost && vk.loss != displayLoss) fail("the display came back while the game was away");
            if (!sounds().empty()) fail("a sound plays on");
            if (retailStateMachineTop(machine) != top || depth() != depthBefore) fail("the pause changed the state");
            saved();
        }
        if (loaded && !quick) { // OG-739: the paused window is closed: the pause's save stays as it is
            closeApplication();
            saved();
        }
        if (!quick) sendAway(kind, false);
        // The click and the keys that a returning player presses before the first frame.
        touch->message(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(427, 240));
        touch->message(window, WM_LBUTTONUP, 0, MAKELPARAM(427, 240));
        touch->message(window, WM_KEYDOWN, VK_ESCAPE, 0);
        touch->message(window, WM_KEYUP, VK_ESCAPE, 0);
        touch->message(window, WM_KEYDOWN, VK_RETURN, 0);
        for (int tick = 0;; ++tick) {
            if (tick == 500) fail("the application did not come back");
            if (!pausedTick()) fail("the return ran a frame");
            if (!windowPause->paused()) break;
            Sleep(10); // the display device
        }
        background();
        saved();
        if (vk.frame != frame) fail("the return drew a picture");
        if (vk.loss != VulkanRecovery::none) fail("the return did not wait for the display device");
        awayCounts.displays += displayLost;
        if (std::chrono::steady_clock::now() - lastTick > std::chrono::seconds(5)) fail("the time away would be played");
        if (vk.waited.count() || dispatched.count()) fail("the time away would be taken off the game's");
        if ((session || mainMenu) && !moviePlays() && applicationClock != 0) fail("the clock's rest is not gone");
        if (touch->pointerDown() || touch->getTouchIDList().count) fail("a finger is on the screen after the return");
        if (session && session->gameState() && session->lastTime() != smokeClock.getRealTime())
            fail("the time away is the game's time");
        StateBase* const topNow = retailStateMachineTop(machine);
        if (*expected == AfterPause::pauseMenu) {
            if (topNow == top || !topNow || !topNow->isKindOf(16)) fail("the pause menu did not open");
        } else if (topNow != top) {
            fail("the state changed");
        }
        if (*expected == AfterPause::map && !mapView()) fail("the pause menu's Map is gone");
        if (*expected == AfterPause::same && depth() != depthBefore) fail("the menus changed");
        if (mainMenu && sounds() != std::vector<unsigned>{RetailAudio::mainMenuMusic}) fail("the menu's music is not back");
        ++awayCounts.cycles;
        awayCounts.saves += loaded;
        awayCounts.menus += *expected == AfterPause::pauseMenu;
        awayCounts.maps += *expected == AfterPause::map;
    }

    void away(const std::string& state, AfterPause expected)
    {
        const int kind = awayCounts.cycles % 6;
        awayCycle(state, kind, expected, 3);
        std::cout << "Focus pause smoke: " << state << ", loss " << kind << ": "
                  << (expected == AfterPause::pauseMenu ? "the pause menu" : expected == AfterPause::map ? "back to the map"
                                                                                                     : "as before")
                  << ".\n" << std::flush;
    }

    // OPENGANGSTAR_OG724_SOAK=<seed>:<frames>[:1]: another soak's random input, with random losses between its frames.
    unsigned awaySeed = 0, awayFrames = 0, awayOther = 0;
    std::minstd_rand awayRandom;
    std::vector<std::string> awayHistory; // the soak's losses, printed when it fails

    std::string awayPlace()
    {
        StateBase* const top = retailStateMachineTop(machine);
        std::string text = "state";
        for (int kind = 0; top && kind < 32; ++kind)
            if (top->isKindOf(kind)) text += ' ' + std::to_string(kind);
        if (menu) {
            text += ", menus";
            for (const auto& page : menu->menuHost().menuFXStack().stack) text += ' ' + std::string(page->name);
            text += ", map view " + std::to_string(menu->menuManager().mapView);
        }
        const auto& hud = applicationHud->hud;
        return text + (hud.isLocked() ? ", HUD locked" : "") +
               (hud.minimap().element.isVisible() ? ", minimap" : "");
    }

    uint32_t awayFrame = 0;

    void soakAway()
    {
        ++awayFrame;
        if (!awayFrames || awayRandom() % 150 != 0) return;
        const int kind = int(awayRandom() % 6);
        awayHistory.push_back("frame " + std::to_string(awayFrame) + ", loss " + std::to_string(kind) + ": " + awayPlace());
        awayCycle("soak", kind, std::nullopt, 1 + int(awayRandom() % 3));
        awayHistory.back() += " -> " + awayPlace();
    }

    void awayFailed()
    {
        std::cerr << "The last losses before frame " << awayFrame << " (now " << awayPlace() << "):\n";
        for (size_t i = awayHistory.size() - std::min<size_t>(awayHistory.size(), 12); i < awayHistory.size(); ++i)
            std::cerr << "  " << awayHistory[i] << '\n';
    }

    void awayDone()
    {
        std::cout << "Focus pause smoke: " << awayCounts.cycles << " losses, " << awayCounts.saves << " saves, "
                  << awayCounts.menus << " pause menus, " << awayCounts.maps << " returns to the map; closed "
                  << awayCounts.closed << " times with a save, " << awayCounts.closedInMission << " of them in Mission state 4 and "
                  << awayCounts.sessionsEnded << " by the end of the Windows session; "
                  << awayCounts.displays << " with a lost display.\n"
                  << "Focus pause smoke timing: the end of the Windows session took "
                  << std::chrono::duration_cast<std::chrono::milliseconds>(awayCounts.slowestEnd).count()
                  << " ms at most; Windows waits about 5000.\n"
                  << std::flush;
    }

    void startupAwaySmoke()
    {
        if (!windowPause) throw std::logic_error("Focus pause smoke: no WindowPause.");
        for (int kind = 0; kind < 4; ++kind) { // an automated run does not listen
            if (windowPause->listening()) throw std::runtime_error("Focus pause smoke: an automated run listens.");
            sendAway(kind, true);
            if (pausedTick()) throw std::runtime_error("Focus pause smoke: an automated run was paused.");
            sendAway(kind, false);
        }
        windowPause->listen(true);
        if (!moviePlays()) throw std::runtime_error("Focus pause smoke: the startup is not at the movie.");
        // OG-763: the movie's skip button is gone after every loss of the focus, and the finger shows it again.
        for (int kind = 0; kind < 4; ++kind) {
            movieSkip.tap(StartupMovieSkip::enableSkipMs + 1);
            if (!movieSkip.shown()) throw std::runtime_error("Focus pause smoke: the finger did not show the skip button.");
            sendAway(kind, true);
            if (!pausedTick() || movieSkip.shown())
                throw std::runtime_error("Focus pause smoke: the skip button stayed over the paused movie.");
            sendAway(kind, false);
            // The click and the key that bring the player back are no tap.
            touch->message(window, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(427, 450));
            touch->message(window, WM_KEYDOWN, VK_RETURN, 0);
            if (!pausedTick() || windowPause->paused() || movieSkip.shown())
                throw std::runtime_error("Focus pause smoke: the skip button came back with the focus.");
            touch->message(window, WM_LBUTTONUP, 0, MAKELPARAM(427, 450));
            touch->message(window, WM_KEYUP, VK_RETURN, 0);
            if (touch->takePress() || touch->takeConfirmPress() || touch->takeSkipButtonRelease())
                throw std::runtime_error("Focus pause smoke: the click on the paused movie was a tap.");
        }
        movie->startAudio(true);
        for (int waited = 0; waited < 300 && movie->audioPositionMs().value_or(1e9) <= 0; ++waited) Sleep(10);
        if (const auto playing = movie->audioPositionMs()) {
            sendAway(0, true);
            if (!pausedTick()) throw std::runtime_error("Focus pause smoke: the movie was not paused.");
            // The audio device answers in its own time: the sound stands still once its position holds for 300 ms.
            auto later = movie->audioPositionMs();
            if (!later || *later < *playing) throw std::runtime_error("Focus pause smoke: the paused movie lost its place.");
            for (int still = 0, waited = 0; still < 30; ++waited) {
                if (waited > 500) throw std::runtime_error("Focus pause smoke: the movie's sound went on.");
                Sleep(10);
                const auto now = movie->audioPositionMs();
                if (!now) throw std::runtime_error("Focus pause smoke: the paused movie lost its sound.");
                still = *now == *later ? still + 1 : 0;
                later = now;
            }
            sendAway(0, false);
            if (!pausedTick() || windowPause->paused()) throw std::runtime_error("Focus pause smoke: the movie did not go on.");
            for (int waited = 0; movie->audioPositionMs().value_or(0) <= *later; ++waited) {
                if (waited > 1000) throw std::runtime_error("Focus pause smoke: the movie's sound did not go on.");
                Sleep(10);
            }
            std::cout << "Focus pause smoke: the movie's sound stood still and went on.\n" << std::flush;
        } else {
            std::cout << "Focus pause smoke: no audio output, the movie's sound was not checked.\n" << std::flush;
        }
        movie->stopAudio();
        // GSSplash: the smokes do not wait for its tap, so its state is set here.
        introFinished = true;
        applicationSound->playLowFpsMusic(RetailAudio::mainMenuMusic, true);
        for (int kind = 0; kind < 6; ++kind) away("the splash", AfterPause::same);
        introFinished = false;
    }

    void menuFrames(int frames)
    {
        for (int i = 0; i < frames; ++i) menu->advance(1000. / 30);
    }

    // A touch: MenuManager's cursor 0 pressed, then released, at the button centre.
    void touchMenu(const char* name)
    {
        const auto centre = menu->centreOf(name);
        if (!centre) throw std::runtime_error(std::string("The menu shows no ") + name + ".");
        menu->pointer(centre->first, centre->second, true);
        menuFrames(2);
        menu->pointer(centre->first, centre->second, false);
        menuFrames(30);
    }

    std::function<void()> afterSessionFrame; // OG-724

    // OG-474 / OG-476: Application::Update frames of 33 ms on the retail session until `done` (Application::Update,
    // then _Draw: the session frame; the light pass needs the draw). Returns the update that met it.
    int32_t runSession(const char* what, const std::function<bool()>& done, int32_t limit = 400)
    {
        for (int32_t updates = 1; updates <= limit; ++updates) {
            smokeClock.advance(33);
            const bool switched = applicationWorld->update(33);
            if (retiredWorld) {
                // OG-478: a quit to the main menu ran inside that update; the world ends once it returned.
                retiredWorld.reset();
                if (done()) return updates;
                throw std::runtime_error(std::string("The retail session smoke test quit to the main menu "
                                                     "before ") + what + '.');
            }
            if (!switched) drawState();
            if (afterSessionFrame) afterSessionFrame();
            if (done()) return updates;
        }
        throw std::runtime_error(std::string("The retail session smoke test did not reach ") + what + '.');
    }

    // The save directory's Gangstar2.sav, the file the session's SaveGame::LoadAndApply reads.
    SaveBytes readSessionSave()
    {
        const std::unique_ptr<IFileStream> savedFile(assets->openSavedFile(retailSaveFilename));
        if (!savedFile) throw std::runtime_error("The save directory has no Gangstar2.sav.");
        SaveBytes saved(static_cast<size_t>(savedFile->size()));
        savedFile->seek(0);
        if (savedFile->read(saved.data(), saved.size()) != saved.size())
            throw std::runtime_error("The save directory's Gangstar2.sav could not be read.");
        return saved;
    }

    // OG-474: the retail session's Continue over `saved`, the save directory's Gangstar2.sav. The main menu offers
    // Continue (FileStream::Exist), and Continue loads the save through RetailSessionHost::loadScript ->
    // ScriptManager::loadGame(false) 0x33ef25 -> SaveGame::LoadAndApply 0x34425d. After GS3DStuff::load step 11
    // the session's SampleAndSave source must give back the file it loaded, with LoadAndApply's own changes alone.
    void sessionContinue(const SaveBytes& saved)
    {
        if (saved.empty() || !menu->canContinue())
            throw std::runtime_error("The main menu did not offer Continue over the save directory's Gangstar2.sav.");
        const auto savedState = restoreRetailSavedState(decodeRetailSave(saved), 0);
        touchMenu("btnMain0");
        if (!menu->hasPendingRequest()) throw std::runtime_error("Menu navigation did not activate Continue.");
        update(0);
        if (!applicationWorld) throw std::runtime_error("Continue built no RetailWorldSession.");
        auto& session = applicationWorld->session();
        // GS3DStuff::load step 11 (setGameLoaded, loadMissions, loadScript -> loadGame) has run once the
        // loader reports step 12.
        const auto loadedAt = runSession("GS3DStuff::load step 12", [&] {
            return session.loading().step() >= 12;
        });
        const auto* scripts = session.host().scripts();
        const auto resampled = retailSampleAndSave(session.saveSource());
        if (!scripts || !resampled) throw std::runtime_error("Continue left no ScriptManager or no loaded game.");
        const auto restored = restoreRetailSavedState(decodeRetailSave(*resampled), 0);
        std::string running;
        for (const auto& script : restored.completedScripts)
            running += (running.empty() ? "" : ", ") + std::to_string(script.script) + " (context " +
                       std::to_string(script.context) + ")";
        std::cout << "Session Continue smoke: step 12 at update " << loadedAt << ", ScriptManager +0x5c "
                  << session.host().scriptUnknown92() << ", running scripts [" << running << "], cash "
                  << restored.cash.value_or(0) << ", wanted level " << session.host().wanted().level()
                  << ", resampled save " << (*resampled == saved ? "identical" : "different") << ".\n"
                  << std::flush;
        {
            // The blocks the resampled save differs in (by position in the file), for the log.
            const auto before = decodeRetailSave(saved);
            const auto after = decodeRetailSave(*resampled);
            for (size_t i = 0; i < std::max(before.size(), after.size()); ++i)
                if (i >= before.size() || i >= after.size() || before[i].id != after[i].id ||
                    encodeRetailSave({before[i]}) != encodeRetailSave({after[i]}))
                    std::cout << "Session Continue smoke: resampled block " << i << " differs (id "
                              << (i < before.size() ? before[i].id : -2) << " -> "
                              << (i < after.size() ? after[i].id : -2) << ").\n" << std::flush;
        }
        // Block 4: Character::SetPosition, then PlayerTest::Respawn 0x3049e5, which teleports the player to the
        // Respawn object of GameObjectManager list 2 nearest to that position (0x304ac4..0x304b7a, OG-468).
        if (!session.city() || !savedState.position)
            throw std::runtime_error("The session Continue smoke test has no city or no saved position.");
        const auto respawns = loadCityRespawnTargets(*session.city());
        const auto nearest = cityNearestRespawnTarget(respawns, *savedState.position);
        if (!nearest) throw std::runtime_error("The city has no Respawn object for LoadAndApply's block 4.");
        const auto respawned = respawns[*nearest].position;
        std::cout << "Session Continue smoke: block 4 saved (" << (*savedState.position)[0] << ", "
                  << (*savedState.position)[1] << ", " << (*savedState.position)[2] << "), Respawn object "
                  << respawns[*nearest].actor << " (" << respawned[0] << ", " << respawned[1] << ", "
                  << respawned[2] << "), resampled (" << restored.position.value_or(SavePosition{})[0] << ", "
                  << restored.position.value_or(SavePosition{})[1] << ", "
                  << restored.position.value_or(SavePosition{})[2] << ").\n" << std::flush;
        // LoadAndApply returned true: its resetGame(true, -1) left +0x5c 0 (loadGame's New Game reset would
        // count the automatic scripts it starts), the saved scripts run with their saved context, and the
        // session samples back the file it loaded but for LoadAndApply's own changes: the respawned block 4,
        // and block 14, whose case stores 1 in PlayerTest +0x17f whatever the saved value (`movs r2, #1;
        // strb` at 0x344442), so SampleAndSave writes 1 back.
        auto expectedBlocks = decodeRetailSave(saved);
        for (auto& block : expectedBlocks) {
            if (block.id == 4) block.value = SavePosition{respawned[0], respawned[1], respawned[2]};
            if (block.id == 14) block.value = int32_t{1};
        }
        const bool sameFile = encodeRetailSave(expectedBlocks) == *resampled;
        std::cout << "Session Continue smoke: the resampled save is " << (sameFile ? "" : "not ")
                  << "the loaded file with the respawned block 4 and block 14 set.\n" << std::flush;
        const auto sameScripts = std::equal(
            restored.completedScripts.begin(), restored.completedScripts.end(),
            savedState.completedScripts.begin(), savedState.completedScripts.end(),
            [](const auto& left, const auto& right) {
                return left.script == right.script && left.context == right.context;
            });
        if (session.host().scriptUnknown92() != 0 || !sameScripts ||
            savedState.completedScripts.empty() || session.host().wanted().level() != 0 || !sameFile)
            throw std::runtime_error("The session's Continue did not restore the save directory's Gangstar2.sav.");
        for (const auto& script : savedState.completedScripts) // OG-702: frozen in the context the player is not in
            if (scripts->vm().state(static_cast<uint32_t>(script.script)) !=
                (script.context == restored.context.value_or(0) ? RetailScriptVm::State::running
                                                                : RetailScriptVm::State::frozen))
                throw std::runtime_error("Continue did not restart saved script " + std::to_string(script.script) + '.');
    }

    void continueFallbackSmoke()
    {
        // OG-476: the session's Continue over a Gangstar2.sav SaveGame::LoadAndApply refuses (main.cpp's
        // writeSessionContinueFallbackSave): empty (Size() <= 0, nothing applied) or cut inside its last block
        // (the blocks before the cut applied). ScriptManager::loadGame 0x33ef25 then runs resetGame(false, -1)
        // 0x33ed95 at 0x33ef74, which resets only what it stores: cash 0, the active context's armor 0, the
        // seven tutorial / cutscene statics, WeaponManager::lockAllWeapons 0x3319a1 on the active context
        // (weapons 1..9 locked, its ammo 0, stat 28's bits of the locked weapon types cleared), stats 24 / 49
        // and achievements 0..5 (resetNumMissionStat), and the scripts (the New Game's automatic ones start).
        // The rest of what the blocks applied stays: the other context's ammo (3) and weapons, the weapons'
        // clips (2), the respawned position (4), the other stats (8) and achievements (16), the context (12),
        // the weapon limit (13) and +0x17f (14).
        const auto saved = readSessionSave();
        if (!menu->canContinue())
            throw std::runtime_error("The main menu did not offer Continue over the save directory's Gangstar2.sav.");
        // What the blocks before the cut applied (the save codec's state model under LoadAndApply), then
        // resetGame(false, -1)'s stores.
        RetailSavedStateTarget applied(0);
        if (retailLoadAndApply(saved, applied))
            throw std::runtime_error("SaveGame::LoadAndApply accepted the session Continue fallback save.");
        applied.lockAllWeapons(); // WeaponManager::lockAllWeapons 0x3319a1 (0x33ee48): the active context
        auto expected = applied.state;
        expected.cash.reset();
        expected.armor.at(static_cast<size_t>(applied.playerContext())).reset();
        for (auto* flag : {&expected.callContactTutorial, &expected.wantedTutorial, &expected.deathCutscene,
                           &expected.bustedCutscene, &expected.failedMissionCutscene, &expected.cameraTutorial,
                           &expected.sniperTutorial})
            flag->reset();
        expected.completedScripts.clear();
        std::map<int32_t, int32_t> expectedStats;
        for (const auto& stat : expected.statUpdates) expectedStats[stat.first] = stat.second;
        for (const int32_t mission : {24, 49})
            if (expectedStats.count(mission)) expectedStats[mission] = 0;
        std::set<int32_t> expectedAchievements;
        for (const auto id : expected.completedAchievements)
            if (id < 0 || id > 5) expectedAchievements.insert(id);
        touchMenu("btnMain0");
        if (!menu->hasPendingRequest()) throw std::runtime_error("Menu navigation did not activate Continue.");
        update(0);
        if (!applicationWorld) throw std::runtime_error("Continue built no RetailWorldSession.");
        auto& session = applicationWorld->session();
        const auto loadedAt = runSession("GS3DStuff::load step 12", [&] { return session.loading().step() >= 12; });
        const auto resampled = retailSampleAndSave(session.saveSource());
        if (!resampled) throw std::runtime_error("The session Continue fallback left no loaded game.");
        // Stat 28 (AchievementManager::recordWeapon 0x345935's unlocked-type mask): each Weapon::lock of
        // lockAllWeapons clears its weapon type's bit (Weapon::getType 0x330355, the session's catalogue).
        if (const auto stat28 = expectedStats.find(28); stat28 != expectedStats.end()) {
            auto* weapons = session.weaponManager();
            if (!weapons) throw std::runtime_error("The session Continue fallback has no WeaponManager.");
            const auto context = applied.playerContext();
            auto mask = static_cast<uint32_t>(stat28->second);
            if (weapons->hasWeaponList(context))
                for (int32_t id = 1; id < 10; ++id)
                    if (const auto* weapon = weapons->weapons(context)[static_cast<size_t>(id)]) {
                        const auto type = static_cast<uint32_t>(weapon->weaponType()) & 0xffu;
                        if (type < 32) mask &= ~(1u << type);
                    }
            stat28->second = static_cast<int32_t>(mask);
        }
        const auto restored = restoreRetailSavedState(decodeRetailSave(*resampled), 0);
        std::map<int32_t, int32_t> restoredStats;
        for (const auto& stat : restored.statUpdates) restoredStats[stat.first] = stat.second;
        const std::set<int32_t> restoredAchievements(restored.completedAchievements.begin(),
                                                     restored.completedAchievements.end());
        std::vector<std::string> unmet;
        if (restored.cash.value_or(0) != 0) unmet.push_back("cash");
        if (restored.armor.at(static_cast<size_t>(restored.context.value_or(0))).value_or(0) != 0)
            unmet.push_back("armor");
        for (const auto& [key, count] : expected.ammo) {
            const auto found = restored.ammo.find(key);
            if (found == restored.ammo.end() || found->second != count)
                unmet.push_back("ammo type " + std::to_string(key.second) + " context " + std::to_string(key.first) +
                                " (" + std::to_string(count) + " -> " +
                                (found == restored.ammo.end() ? std::string("none") : std::to_string(found->second)) + ')');
        }
        for (const auto& [key, weapon] : expected.weapons) {
            const auto found = restored.weapons.find(key);
            if (found == restored.weapons.end() || !found->second.locked != !weapon.locked ||
                found->second.clip != weapon.clip ||
                found->second.clipSize != weapon.clipSize)
                unmet.push_back("weapon " + std::to_string(key.second) + " context " + std::to_string(key.first) +
                                " (clip " + std::to_string(weapon.clip) + '/' + std::to_string(weapon.clipSize) +
                                " -> " + (found == restored.weapons.end() ? std::string("none") :
                                std::to_string(found->second.clip) + '/' + std::to_string(found->second.clipSize) +
                                (found->second.locked ? " locked" : " unlocked")) + ')');
        }
        for (const auto& [id, value] : expectedStats) {
            const auto found = restoredStats.find(id);
            if (found == restoredStats.end() || found->second != value)
                unmet.push_back("stat " + std::to_string(id) + " (" + std::to_string(value) + " -> " +
                                (found == restoredStats.end() ? std::string("none") : std::to_string(found->second)) + ')');
        }
        for (const auto id : expectedAchievements)
            if (!restoredAchievements.count(id)) unmet.push_back("achievement " + std::to_string(id));
        for (int32_t id = 0; id <= 5; ++id)
            if (restoredAchievements.count(id)) unmet.push_back("achievement " + std::to_string(id) + " not reset");
        if (restored.context.value_or(0) != expected.context.value_or(0)) unmet.push_back("context");
        if (expected.weaponLimit && restored.weaponLimit != expected.weaponLimit) unmet.push_back("weapon limit");
        // SampleAndSave writes block 14 with the byte itself (0x344c02), and the codec's state model reads any
        // block 14 as set (LoadAndApply's `movs r2, #1`), so the byte is the resampled block's value.
        std::optional<int32_t> resampledFlag;
        for (const auto& block : decodeRetailSave(*resampled))
            if (block.id == 14) resampledFlag = std::get<int32_t>(block.value);
        if (resampledFlag != int32_t{expected.playerFlag383 ? 1 : 0})
            unmet.push_back("PlayerTest +0x17f (" + std::to_string(expected.playerFlag383) + " -> " +
                            (resampledFlag ? std::to_string(*resampledFlag) : std::string("none")) + ')');
        if (session.host().scriptUnknown92() == 0) unmet.push_back("ScriptManager +0x5c (no New Game scripts)");
        if (expected.position) {
            if (!session.city()) throw std::runtime_error("The session Continue fallback smoke test has no city.");
            const auto respawns = loadCityRespawnTargets(*session.city());
            const auto nearest = cityNearestRespawnTarget(respawns, *expected.position);
            if (!nearest) throw std::runtime_error("The city has no Respawn object for LoadAndApply's block 4.");
            const auto respawned = respawns[*nearest].position;
            if (restored.position != SavePosition{respawned[0], respawned[1], respawned[2]})
                unmet.push_back("respawned position");
        }
        std::string missed;
        for (const auto& what : unmet) missed += (missed.empty() ? "" : ", ") + what;
        std::cout << "Session Continue fallback smoke: step 12 at update " << loadedAt << ", ScriptManager +0x5c "
                  << session.host().scriptUnknown92() << ", kept " << expected.ammo.size() << " ammo, "
                  << expected.weapons.size() << " weapons, " << expectedStats.size() << " stats, "
                  << expectedAchievements.size() << " achievements, context " << expected.context.value_or(0)
                  << ", weapon limit " << expected.weaponLimit.value_or(-1) << ", +0x17f "
                  << expected.playerFlag383 << "; " << (missed.empty() ? std::string("all held") : "not held: " + missed)
                  << ".\n" << std::flush;
        if (!unmet.empty())
            throw std::runtime_error("The session's Continue fallback did not keep what the blocks before the "
                                     "cut applied: " + missed + '.');
        quitApplication();
        std::cout << "Session Continue fallback smoke: ScriptManager::loadGame's resetGame(false, -1) New Game "
                     "kept what resetGame does not reset.\n" << std::flush;
    }

    // OG-677, OG-705 (menuKeysTest), OG-724 (focusPauseTest)
    void sessionKeysSmoke()
    {
        uint32_t smokeDraws = 0;
        int awayStep = -1;
        if (focusPauseTest)
            afterSessionFrame = [&] {
                auto& loading = applicationWorld->session();
                if (const auto at = loading.loading().step(); !loading.gameState() && at != awayStep) {
                    awayStep = at;
                    away("load step " + std::to_string(at) + (loading.loader().gameLoaded() ? " with a loaded game" : ""),
                         AfterPause::same);
                }
            };
        sessionContinue(readSessionSave());
        auto& session = applicationWorld->session();
        runSession("GS3DStuff", [&] { return session.gameState() != nullptr; });
        afterSessionFrame = {};
        const SessionInputSmoke game{session, *touch, window, applicationHud->hud, *menu, applicationWorld->soundManager(),
                                     machine, applicationWorld->cameraManager(), [&] {
                                         smokeClock.advance(33);
                                         // OG-705: a menu's frame is slow to draw and tells its smoke nothing new.
                                         skipSmokeDraws = (menuKeysTest || focusPauseTest) && menu->menuHost().depth() > 0 &&
                                                          ++smokeDraws % 8 != 0 && !std::getenv("OPENGANGSTAR_FRAME_DUMP");
                                         updateWorld(33);
                                         if (!applicationWorld)
                                             throw std::runtime_error("Session keys smoke: the run quit to the main menu.");
                                         soakAway(); // OG-724
                                     }};
        if (focusPauseTest) {
            try {
                if (awayFrames && awayOther) runSessionMenuSoak(game, awaySeed, awayFrames);
                else if (awayFrames) runSessionInputSoak(game, awaySeed, awayFrames);
                else runSessionPauseSmoke(game, [&](const std::string& state, AfterPause after) { away(state, after); });
            } catch (...) {
                if (awayFrames && applicationWorld) awayFailed();
                throw;
            }
            awayDone();
            quitApplication();
            return;
        }
        const char* soak = std::getenv(menuKeysTest ? "OPENGANGSTAR_OG705_SOAK" : "OPENGANGSTAR_OG677_SOAK");
        unsigned seed = 0, frames = 0;
        if (menuKeysTest) {
            if (soak && sscanf_s(soak, "%u:%u", &seed, &frames) == 2) {
                runSessionMenuSoak(game, seed, frames);
                quitApplication();
                return;
            }
            runSessionMenuSmoke(game, std::getenv("OPENGANGSTAR_OG705_EVERY") != nullptr);
            // The quit question's Yes, by the gamepad's A, and the main menu by both devices after it.
            const auto pad = [&](WORD buttons) {
                XINPUT_GAMEPAD state{};
                state.wButtons = buttons;
                touch->updateGamepad(state);
            };
            skipSmokeDraws = false;
            pad(XINPUT_GAMEPAD_A);
            for (int waited = 0; applicationWorld; ++waited) {
                if (waited > 600) throw std::runtime_error("Menu keys smoke: Yes did not quit to the main menu.");
                smokeClock.advance(33);
                updateWorld(33);
            }
            pad(0);
            // Not `update`: in the opening smokes the main menu starts a game by itself.
            const auto wait = [&](int count) {
                for (int i = 0; i < count; ++i) {
                    applicationKeyEvents();
                    stepMainMenu(33);
                }
            };
            const auto leadsTo = [&](const char* what, const char* state) {
                for (int waited = 0; menu->menuHost().currentStateName() != state; ++waited) {
                    if (waited > 300) throw std::runtime_error(std::string("Menu keys smoke: the main menu's ") + what +
                                                               " did not lead to " + state + '.');
                    wait(1);
                }
                wait(40);
            };
            for (const bool byPad : {false, true}) {
                const auto use = [&](WPARAM key, WORD button) {
                    if (byPad) pad(button);
                    else touch->message(window, WM_KEYDOWN, key, 0);
                    wait(2);
                    if (byPad) pad(0);
                    else touch->message(window, WM_KEYUP, key, 0);
                    wait(3);
                };
                wait(40);
                std::minstd_rand turns(705);
                const auto goTo = [&](const std::string& button) {
                    for (int moves = 0; moves < 60; ++moves) {
                        const auto focus = menu->keys().focus();
                        if (focus.size() > button.size() &&
                            focus.compare(focus.size() - button.size(), button.size(), button) == 0)
                            return;
                        static const std::array<std::pair<WPARAM, WORD>, 4> ways{
                            {{VK_DOWN, WORD(XINPUT_GAMEPAD_DPAD_DOWN)}, {VK_RIGHT, WORD(XINPUT_GAMEPAD_DPAD_RIGHT)},
                             {VK_UP, WORD(XINPUT_GAMEPAD_DPAD_UP)}, {VK_LEFT, WORD(XINPUT_GAMEPAD_DPAD_LEFT)}}};
                        const auto& way = ways[turns() % ways.size()];
                        use(way.first, way.second);
                    }
                    throw std::runtime_error("Menu keys smoke: the main menu's " + button + " is not reached, focus " +
                                             menu->keys().focus() + '.');
                };
                // OG-763: ProcessKeyEvent 0x2d40fd has no answer to Menu on a page of the main menu, and at its root Back
                // only puts the application into the background, which Windows does not have.
                const auto stays = [&](const char* what, WPARAM key, WORD button, const char* state) {
                    use(key, button);
                    wait(40);
                    if (menu->menuHost().currentStateName() != state || menu->hasPendingRequest() || menu->takeExitRequest())
                        throw std::runtime_error(std::string("Menu keys smoke: ") + what + " did something on " + state + '.');
                };
                stays("Back", VK_ESCAPE, XINPUT_GAMEPAD_B, "MainMenu");
                stays("Menu", VK_APPS, XINPUT_GAMEPAD_START, "MainMenu");
                goTo("btnMain2");
                use(VK_RETURN, XINPUT_GAMEPAD_A);
                leadsTo("options", "OptionVolumes");
                stays("Menu", VK_APPS, XINPUT_GAMEPAD_START, "OptionVolumes");
                use(VK_ESCAPE, XINPUT_GAMEPAD_B);
                leadsTo("Back", "MainMenu");
                goTo("btnMain3");
                use(VK_RETURN, XINPUT_GAMEPAD_A);
                leadsTo("exit", "Confirm");
                use(VK_ESCAPE, XINPUT_GAMEPAD_B);
                leadsTo("Back in the question", "MainMenu");
                // New Game over a save asks first, on No.
                goTo("btnMain1");
                use(VK_RETURN, XINPUT_GAMEPAD_A);
                leadsTo("New Game", "Confirm");
                use(VK_DOWN, XINPUT_GAMEPAD_DPAD_DOWN);
                use(VK_RETURN, XINPUT_GAMEPAD_A);
                leadsTo("No in the question", "MainMenu");
                if (menu->hasPendingRequest()) throw std::runtime_error("Menu keys smoke: No started a game.");
                // Continue by the keyboard, then a New Game by the gamepad: the request that the next frame would load.
                goTo(byPad ? "btnMain1" : "btnMain0");
                use(VK_RETURN, XINPUT_GAMEPAD_A);
                if (byPad) {
                    leadsTo("New Game", "Confirm");
                    goTo("btnYes");
                    use(VK_RETURN, XINPUT_GAMEPAD_A);
                }
                for (int waited = 0; !menu->hasPendingRequest(); ++waited) {
                    if (waited > 60) throw std::runtime_error("Menu keys smoke: the main menu started no game.");
                    wait(1);
                }
                const bool continues = menu->takeContinueRequest(), starts = menu->takeNewGameRequest();
                if (continues == byPad || starts != byPad)
                    throw std::runtime_error("Menu keys smoke: the main menu started the wrong game.");
            }
            std::cout << "Menu keys smoke: the keyboard and the gamepad operated the menus of the session and the main "
                         "menu.\n" << std::flush;
            return;
        }
        if (soak && sscanf_s(soak, "%u:%u", &seed, &frames) == 2) runSessionInputSoak(game, seed, frames);
        else runSessionInputSmoke(game);
        quitApplication();
    }

    void sessionStateSmoke()
    {
        // OG-478: Continue on the retail session, then the in-game menu through the production input path: a
        // Win32 left-button touch on the HUD pause button (the MiniMap, VirtualButton type 7: the on-foot /
        // driving control handler's released pause runs SoundManager::pauseAllSounds and
        // StateMachine::pushState<GSInGameMenu> 0x2d40ad), GSInGameMenu::update 0x2e2725's push("Map"), and
        // touches on the Menus::Map widgets that MenuManager::update 0x2e4e7d reads from the same touch screen.
        // --quit-to-menu-smoke-test: IGMenu button 3 (Quit, Menus::Map::Notify 0x2e78ad), the Confirm dialog's
        // btnYes, Menus::Map::Update 0x2ebb31's confirmed quit, then Continue in the same process (OG-476).
        // --pause-resume-smoke-test: the IGMenu btnBack (Menus::InGameMenu::Notify 0x2e7815's pop),
        // GSInGameMenu's phase 2 fade and popState, GS3DStuff::resume 0x2dc361.
        // --drive-radio-smoke-test (OG-664): the HUD's enter-car button on the nearest empty car, a short drive,
        // two swipes on the Radio, the exit button, then the quit to the main menu above.
        // The run starts with Continue over the game data's Gangstar2.sav, which main.cpp copied into the fresh
        // save directory (script 17 running, the player on foot with the HUD up): New Game's opening keeps
        // the HUD hidden (its cinematics and blocking tutorials) for as long as no player input drives it.
        const char* smoke = achievementTest    ? "Achievement smoke"
                            : quitToMenuTest   ? "Quit-to-menu smoke"
                            : missionStartTest ? "Mission start smoke"
                            : driveRadioTest   ? "Drive-radio smoke"
                            : skipAimTest      ? "Skip-aim smoke"
                            : prisonTest       ? "Prison smoke"
                                               : "Pause smoke";
        sessionContinue(readSessionSave());
        auto* session = &applicationWorld->session();
        const auto switchedAt = runSession("GS3DStuff", [&] { return session->gameState() != nullptr; });
        // Application::Update frames of 33 ms through updateWorld (which releases a world a quit ended, and
        // draws the session frame: the pause map's MenuManager::draw included).
        int32_t frame = 0;
        const auto step = [&] {
            smokeClock.advance(33);
            ++frame;
            updateWorld(33);
        };
        const auto frames = [&](const char* what, int32_t limit, const std::function<bool()>& done) {
            for (int32_t updates = 1; updates <= limit; ++updates) {
                step();
                if (done()) return updates;
            }
            throw std::runtime_error(std::string(smoke) + " did not reach " + what + '.');
        };
        // A Win32 left-button touch at a touch-screen point (Win32TouchInput maps the client area onto its
        // width x height touch screen): WM_LBUTTONDOWN, three frames held, WM_LBUTTONUP, then frames until
        // `done`.
        const auto tap = [&](float x, float y, const char* what, const std::function<bool()>& done) {
            RECT client{};
            if (!GetClientRect(window, &client) || client.right <= 0 || client.bottom <= 0)
                throw std::runtime_error(std::string(smoke) + ": the window has no client area.");
            const POINT clientAt = touch->clientPoint(x, y, client);
            const auto at = MAKELPARAM(int(clientAt.x), int(clientAt.y));
            touch->message(window, WM_LBUTTONDOWN, MK_LBUTTON, at);
            for (int held = 0; held < 3; ++held) step();
            touch->message(window, WM_LBUTTONUP, 0, at);
            return frames(what, 200, done);
        };
        // The HUD pause button takes touches while CHudManager is shown and unlocked and the MiniMap is
        // shown (CHudManager::update's routing pass, VirtualButton::processTouch's visible test). Script 17's
        // cutscene after the Continue hides the HUD and waits on its dialogs: a player's tap on the screen
        // centre every second (the left-button touch the dialogs and ScriptManager read) plays it through.
        int32_t steady = 0, waited = 0, dialogTaps = 0;
        const auto pauseButtonUp = [&] {
            const auto& hud = applicationHud->hud;
            steady = hud.isVisible() && !hud.isLocked() && hud.minimap().element.isVisible() ? steady + 1 : 0;
            return steady == 30;
        };
        while (!pauseButtonUp()) {
            if (++waited > 6000) throw std::runtime_error(std::string(smoke) + " did not reach the HUD pause button.");
            if (skipAimTest && session->scriptManagerHost().skipButton().isVisible()) {
                // OG-355: ScriptManager::skipCutscene 0x33d3f1; the button is hidden at the release.
                const auto& at = session->scriptManagerHost().skipButton().touchRegion;
                const auto shown = [&] { return session->scriptManagerHost().skipButton().isVisible(); };
                tap((at[0] + at[2]) / 2, (at[1] + at[3]) / 2, "the skipped cinematic", [&] { return !shown(); });
                std::cout << smoke << ": the skip button ended a cinematic.\n" << std::flush;
            } else if (waited % 30 == 0 && !applicationHud->hud.isVisible()) {
                ++dialogTaps;
                tap(240, 160, "a dialog tap", [] { return true; });
            } else {
                step();
            }
        }
        if (skipAimTest) {
            // OG-355: CControlManager::enterSniping 0x32d299 for the sniper rifle and the camera: the walking
            // attack button, the tutorial's btnClose, the sight's attack and exit buttons.
            auto& hud = applicationHud->hud;
            auto& weapons = *session->weaponManager();
            const auto press = [&](uint16_t slot, const char* what, const std::function<bool()>& done) {
                if (!hud.componentVisible(slot)) throw std::runtime_error(std::string(smoke) + ": no button for " + what);
                const auto at = hud.component(slot)->touchRegion;
                return tap((at[0] + at[2]) / 2, (at[1] + at[3]) / 2, what, done);
            };
            const auto settle = [&](const char* what) { frames(what, 40, [n = 0]() mutable { return ++n == 40; }); };
            for (const int32_t type : {8, 9}) {
                weapons.unlockWeapon(type);
                weapons.setAmmo(weapons.getWeaponInList(type)->ammoType(), 20);
                session->playerWeaponHost().hudSwitchWeapon(type);
                session->playerWeaponHost().characterSwitchWeapon();
                settle("the weapon in hand");
                const auto sight = type == 8 ? RetailHud::ActiveHud::sniper : RetailHud::ActiveHud::camera;
                press(hudAttack, "the sight", [&] { return hud.activeHud() == sight; });
                settle("the sight's tutorial");
                if (const auto close = menu->centreOf("btnClose"))
                    tap(float(close->first), float(close->second), "the closed tutorial",
                        [&] { return menu->menuHost().depth() == 0; });
                settle("the sight");
                const auto clip = weapons.getCurrentWeapon()->clip();
                press(hudButton124, "the shot", [] { return true; });
                settle("the shot");
                if (type == 8 && weapons.getCurrentWeapon()->clip() >= clip)
                    throw std::runtime_error(std::string(smoke) + ": the sniper rifle did not fire.");
                press(hudButton120, "the walking HUD", [&] { return hud.activeHud() == RetailHud::ActiveHud::walking; });
                settle("the follow camera");
                std::cout << smoke << ": weapon " << type << " aimed, clip " << clip << " to "
                          << weapons.getCurrentWeapon()->clip() << ", and left its sight.\n" << std::flush;
            }
            // OG-685: a short fight. Each gun fires until it is empty and reloads, goes out of the hand for
            // another one and comes back (WeaponManager::setWeapon 0x331821's removeAll and addChild). Three
            // rounds are left in the clip, so a few presses are enough.
            const auto equip = [&](int32_t type) {
                session->playerWeaponHost().hudSwitchWeapon(type);
                session->playerWeaponHost().characterSwitchWeapon();
                settle("the weapon in hand");
                const auto* hand = session->player()->sceneNode()->root().findUid("r_h_weapon-node");
                const auto* gun = static_cast<RetailActorScene*>(weapons.getCurrentWeapon()->self().sceneNode());
                if (weapons.getCurrentWeapon()->weaponType() != type || !hand || !gun ||
                    hand->children().size() != 1 || hand->children().front() != &gun->root())
                    throw std::runtime_error(std::string(smoke) + ": the hand does not hold weapon " +
                                             std::to_string(type) + " alone.");
            };
            for (int32_t type = 1; type <= 6; ++type) {
                weapons.unlockWeapon(type);
                weapons.setAmmo(weapons.getWeaponInList(type)->ammoType(), 200);
                equip(type);
                equip(8);
                equip(type);
                weapons.getCurrentWeapon()->setClip(3);
                int32_t rounds = 0, reloads = 0, presses = 0;
                for (; presses < 60 && !reloads; ++presses) {
                    auto clip = weapons.getCurrentWeapon()->clip();
                    press(hudAttack, "the attack button", [&, n = 0]() mutable {
                        const auto now = weapons.getCurrentWeapon()->clip();
                        now > clip ? ++reloads : rounds += clip - now;
                        clip = now;
                        return ++n == 5;
                    });
                }
                if (rounds < 2 || !reloads) // the last shot reloads in its own frame
                    throw std::runtime_error(std::string(smoke) + ": weapon " + std::to_string(type) +
                                             " did not fire and reload (" + std::to_string(rounds) + " rounds, " +
                                             std::to_string(reloads) + " reloads).");
                std::cout << smoke << ": weapon " << type << " went out of the hand and back, fired " << rounds
                          << " rounds and reloaded.\n" << std::flush;
            }
            // The double submachine gun takes two rounds a shot: with one round and no reserve left, the HUD
            // draws clip -1 (Ammo::drawNumber 0x325edd).
            weapons.setAmmo(weapons.getCurrentWeapon()->ammoType(), 0);
            weapons.getCurrentWeapon()->setClip(1);
            press(hudAttack, "the attack button", [n = 0]() mutable { return ++n == 5; });
            settle("the clip of -1 on the HUD");
            if (weapons.getWeaponInList(6)->clip() != -1)
                throw std::runtime_error(std::string(smoke) + ": the last single round left clip " +
                                         std::to_string(weapons.getWeaponInList(6)->clip()) + ", not -1.");
            quitApplication();
            std::cout << smoke << ": the cinematic's skip, both sights and the fight ran.\n" << std::flush;
            return;
        }
        if (driveRadioTest) {
            // OG-664: every input is a left-button touch on a shown HUD element. The smoke only stands the player
            // beside the car (LevelObject::setPosition); the rest is the original's path: the enter-car button,
            // PlayerTest::initDriving, the walk to the door, updateCarInteraction 0x30406d's states, the seat,
            // Vehicle::onCameraEnter 0x30a379's playRadio, and SoundManager::update's track picks.
            const auto fail = [&](const std::string& what) { throw std::runtime_error(std::string(smoke) + ": " + what); };
            auto& hud = applicationHud->hud;
            auto& sound = applicationWorld->soundManager();
            sound.setBusVolumes(0, 0); // as the City path's smokes: the tracks play silently
            RetailPlayerObject* const driver = session->player().get(); // not a share: the world owns it
            if (!driver) fail("no PlayerTest in the running world.");
            const auto centre = [&](std::initializer_list<uint16_t> slots) -> std::optional<std::array<float, 2>> {
                for (const auto slot : slots) {
                    const auto* element = hud.component(slot);
                    if (!element || !element->isVisible()) continue;
                    const auto& at = element->touchRegion;
                    return std::array<float, 2>{(at[0] + at[2]) / 2, (at[1] + at[3]) / 2};
                }
                return std::nullopt;
            };
            const auto post = [&](float x, float y, UINT message) {
                RECT client{};
                if (!GetClientRect(window, &client) || client.right <= 0 || client.bottom <= 0)
                    fail("the window has no client area.");
                const POINT at = touch->clientPoint(x, y, client);
                touch->message(window, message, message == WM_LBUTTONUP ? 0 : MK_LBUTTON,
                               MAKELPARAM(int(at.x), int(at.y)));
            };
            const auto press = [&](std::initializer_list<uint16_t> slots, const char* name, const char* what,
                                   const std::function<bool()>& done) {
                const auto at = centre(slots);
                if (!at) fail(std::string("the HUD shows no ") + name + '.');
                return tap((*at)[0], (*at)[1], what, done);
            };
            const auto seated = [&] { return (driver->flags240() & RetailPlayer::inVehicleFlag) != 0; };
            // The nearest living car without a driver, with its left door.
            RetailVehicle* car = nullptr;
            float nearest = 0;
            const auto from = driver->getPosition();
            auto* objects = session->loader().manager();
            if (!objects) fail("no GameObjectManager in the running world.");
            for (auto* entry = objects->lists().first(0); entry; entry = entry->next()) {
                auto* candidate = dynamic_cast<RetailVehicle*>(entry);
                if (!candidate || !candidate->sceneNode() || !candidate->body() || candidate->isDead() ||
                    candidate->driverObject() || !candidate->pooledScene().leftDoor)
                    continue;
                const auto at = candidate->getPosition();
                const float distance = std::hypot(at[0] - from[0], at[1] - from[1]);
                if (!car || distance < nearest) car = candidate, nearest = distance;
            }
            if (!car) fail("the running world has no empty car.");
            const auto door = car->pooledScene().leftDoor->absolute();
            const auto right = car->getRight();
            driver->setPosition({door[12] + 75.f * right[0], door[13] + 75.f * right[1], door[14] + 75.f * right[2]});
            frames("the enter-car button", 60, [&] { return centre({hudEnterCar}).has_value(); });
            if (sound.radioOn()) fail("the radio plays before the player enters a car.");
            std::string states;
            int32_t last = 0;
            press({hudEnterCar}, "enter-car button", "the walk to the car", [] { return true; });
            const auto seatedAt = frames("the player seated in the car (updateCarInteraction)", 900, [&] {
                const auto state = driver->carState().carState;
                if (state != last) states += (states.empty() ? "" : " ") + std::to_string(state);
                last = state;
                return seated() && state == 0;
            });
            if (states != "2 12 13 3 4 5 0") fail("updateCarInteraction went through the states " + states + '.');
            const auto seat = driver->getVehicle();
            if (!seat || &session->npcVehicles().vehicle(*seat) != car || !hud.drivingActive())
                fail("the player does not sit in the chosen car with the driving HUD.");
            const auto health = car->getHealth();
            const auto undamaged = [&] {
                // A damaged car shows the clipped car bar (OG-666): this smoke must not reach it.
                if (car->getHealth() != health) fail("the car was damaged; the smoke's drive must avoid that.");
            };
            const auto* radio = sound.radioStations();
            if (!radio) fail("the SoundManager has no RadioStationController.");
            const auto stations = radio->stationCount();
            const auto trackOf = [&](int32_t station) {
                const auto& catalog = radio->catalog();
                const auto& tracks = catalog.stations.at(size_t(station));
                const auto id = static_cast<uint32_t>(sound.radioTrackId());
                for (const auto* list : {&tracks.songs, &tracks.jingles, &catalog.ads})
                    if (std::find(list->begin(), list->end(), id) != list->end()) return sound.playing(id);
                return false;
            };
            frames("the first radio track", 300, [&] { return sound.radioOn() && trackOf(sound.radioStationIndex()); });
            std::cout << smoke << ": the enter-car button seated the player " << seatedAt << " frames later "
                      << "(updateCarInteraction states " << states << "); car metatype " << int(car->cachedMetatype())
                      << ", radio station " << sound.radioStationIndex() << " of " << stations << ", track "
                      << sound.radioTrackId() << ".\n" << std::flush;
            if (const char* close = std::getenv("OPENGANGSTAR_OG664_CLOSE_IN_CAR"); close && std::string(close) == "1") {
                // The game closed while the player sits in the car and new AI controllers still wait in the
                // EventManager for the next raise (ctest retail_session_close_in_car). The world's end deletes the
                // controllers and then raises EvPlayer for the seated player: by then no receiver that was waiting
                // may be attached. Such a receiver is a deleted one, so this probe, first in line, takes it out
                // unread and the smoke fails, instead of crashing only when the memory has been used again.
                struct Probe final : RetailEventReceiver {
                    std::vector<RetailEventReceiver*> attached;
                    int raises = 0, late = 0;
                    void onEvent(const RetailEvent& event, RetailEventManager& manager) override
                    {
                        ++raises;
                        for (int32_t group = 0; group < manager.groupCount(); ++group) {
                            if (manager.groupEventId(group) != event.eventId()) continue;
                            for (auto* receiver : manager.receivers(group))
                                if (std::find(attached.begin(), attached.end(), receiver) == attached.end()) {
                                    ++late;
                                    (void)manager.detachNow(event.eventId(), receiver);
                                }
                            return;
                        }
                    }
                } probe;
                constexpr int32_t evPlayer = 22; // every AI controller's constructor attaches to it
                auto& events = session->host().events();
                const auto waitedFor = frames("an AI controller waiting to be attached", 900,
                                              [&] { return seated() && events.pendingAttachCount() > 0; });
                const auto waiting = events.pendingAttachCount();
                // The probe goes in front of the group: its receivers leave and come back behind it.
                for (int32_t group = 0; group < events.groupCount(); ++group)
                    if (events.groupEventId(group) == evPlayer) probe.attached = events.receivers(group);
                for (auto* receiver : probe.attached) (void)events.detachNow(evPlayer, receiver);
                (void)events.attachNow(evPlayer, &probe);
                for (auto* receiver : probe.attached) (void)events.attachNow(evPlayer, receiver);
                probe.attached.push_back(&probe);
                quitApplication();
                if (!probe.raises) fail("closing the game in the car raised no EvPlayer.");
                if (probe.late)
                    fail("closing the game in the car attached " + std::to_string(probe.late) + " deleted AI controllers.");
                std::cout << smoke << ": the game closed in the car after " << waitedFor << " more frames, with " << waiting
                          << " attaches waiting; EvPlayer reached no deleted AI controller.\n" << std::flush;
                return;
            }
            // The drive: the accelerator held, then the brake until the car stands.
            const auto start = car->getPosition();
            auto pedal = centre({hudButton52, hudButton60});
            auto brake = centre({hudButton56, hudButton64});
            if (savedOptionsTest) { // OG-647: the saved throttle mode's vertical slide, up and down
                if (pedal || brake || !centre({hudSlide80}) || !centre({hudSlide84}))
                    fail("the driving HUD does not show the saved options' slides.");
                const auto& ends = hud.component(hudSlide80)->touchRegion;
                pedal = {(ends[0] + ends[2]) / 2, std::ceil(ends[1]) + 4};
                brake = {(ends[0] + ends[2]) / 2, std::floor(ends[3]) - 4};
            }
            if (!pedal) fail("the HUD shows no accelerator.");
            float top = 0;
            post((*pedal)[0], (*pedal)[1], WM_LBUTTONDOWN);
            for (int held = 0; held < 60; ++held) {
                step();
                undamaged();
                top = std::max(top, car->getSpeed());
            }
            post((*pedal)[0], (*pedal)[1], WM_LBUTTONUP);
            step();
            if (!brake) fail("the HUD shows no brake.");
            post((*brake)[0], (*brake)[1], WM_LBUTTONDOWN);
            const auto stoppedAt = frames("the car standing after the brake", 300, [&] {
                undamaged();
                return car->getSpeed() < 3.f;
            });
            post((*brake)[0], (*brake)[1], WM_LBUTTONUP);
            step();
            const auto stop = car->getPosition();
            const float driven = std::hypot(stop[0] - start[0], stop[1] - start[1]);
            if (driven < 500.f || top < 20.f) fail("the car did not drive.");
            std::cout << smoke << ": the accelerator held 60 frames and the brake " << stoppedAt << " drove the car "
                      << driven << " units, top speed " << top << " km/h, health " << car->getHealth() << ".\n"
                      << std::flush;
            // The first car's Tutorial caption covers the Radio until its btnClose.
            if (!centre({hudRadio}))
                if (const auto close = menu->centreOf("btnClose"))
                    tap(float(close->first), float(close->second), "the Radio after the tutorial's btnClose",
                        [&] { return centre({hudRadio}).has_value(); });
            // Two swipes to the right: Radio::processTouch 0x32a88d, SoundManager::nextRadioStation 0x353a55 (the
            // next station, the tuning cue 124), then SoundManager::update's pick once the cue has ended.
            for (int swipe = 1; swipe <= 2; ++swipe) {
                const auto at = centre({hudRadio});
                if (!at) fail("the HUD shows no Radio.");
                const auto before = sound.radioStationIndex();
                post((*at)[0], (*at)[1], WM_LBUTTONDOWN);
                step();
                post((*at)[0] + 20, (*at)[1], WM_MOUSEMOVE);
                step();
                post((*at)[0] + 20, (*at)[1], WM_LBUTTONUP);
                step();
                const auto after = sound.radioStationIndex();
                if (after != (before + 1) % stations || sound.radioTrackId() != 124)
                    fail("swipe " + std::to_string(swipe) + " left station " + std::to_string(after) + " (before " +
                         std::to_string(before) + " of " + std::to_string(stations) + "), track " +
                         std::to_string(sound.radioTrackId()) + '.');
                const auto pickedAt = frames("a track of the new station", 300, [&] {
                    undamaged();
                    return trackOf(after);
                });
                std::cout << smoke << ": swipe " << swipe << " tuned station " << before << " -> " << after
                          << "; SoundManager::update picked track " << sound.radioTrackId() << ' ' << pickedAt
                          << " frames later.\n" << std::flush;
            }
            {
                // OG-746: a paid repair, from GSCarRepairMenu's push (what the repair garage does) to the car's health and the
                // cash. The health is lowered in the frame that hides the HUD, so no damaged car bar is drawn.
                auto& revive = session->reviveHost();
                const auto cashSaved = revive.playerCash();
                const bool rich = revive.richAsCroesus();
                const auto confirm = [&] { return menu->menuHost().depth() > 0 && menu->menuHost().currentStateName() == "CarRepair"; };
                revive.setPlayerCash(1000);
                menu->menuManager().repairCost = 50; // MenuManager::setRepairCost 0x2e3eb5
                car->setHealth(health / 2);
                session->applicationStates().pushCarRepairMenu();
                frames("the repair's question", 200, confirm);
                frames("the menu settling", 30, [n = 0]() mutable { return ++n == 10; });
                if (car->getHealth() != health / 2 || revive.playerCash() != 1000) fail("the car was repaired before the answer.");
                const auto yes = menu->centreOf("btnYes");
                if (!yes) fail("the repair's question has no btnYes.");
                const auto repairedAt = tap(float(yes->first), float(yes->second), "the repaired car", [&] {
                    return !confirm() && hud.isVisible() && centre({hudRadio}).has_value();
                });
                if (car->getHealth() != health || revive.playerCash() != (rich ? 1000 : 950) || !seated())
                    fail("the paid repair left health " + std::to_string(car->getHealth()) + " and cash " +
                         std::to_string(revive.playerCash()) + '.');
                revive.setPlayerCash(cashSaved);
                std::cout << smoke << ": btnYes repaired the car " << repairedAt << " frames after its release: health "
                          << health / 2 << " -> " << car->getHealth() << ", cash 1000 -> " << (rich ? 1000 : 950) << ".\n"
                          << std::flush;
            }
            const auto station = sound.radioStationIndex();
            states.clear();
            last = 0;
            press({hudButton44, hudButton88, hudButton96}, "exit button", "the exit", [&] {
                const auto state = driver->carState().carState;
                if (state != last) states += (states.empty() ? "" : " ") + std::to_string(state);
                last = state;
                return !seated() && state == 0;
            });
            if (driver->getVehicle() || hud.drivingActive()) fail("the player is still in the car after the exit.");
            // Vehicle::_cleanupSounds 0x3090e9: the station goes to the car, the radio stops.
            if (sound.radioOn() || car->radio().savedStation != station)
                fail("leaving the car left the radio " + std::string(sound.radioOn() ? "on" : "off") +
                     " and the car's saved station " + std::to_string(car->radio().savedStation) + '.');
            undamaged();
            std::cout << smoke << ": the exit button left the car (states " << states << "); the radio is off and "
                      << "the car keeps station " << station << ".\n" << std::flush;
            // OG-746: in again, and the exit button above 18 km/h: the player jumps out (PlayerTest::stopDriving 0x3047e0,
            // +372 9, 10, 11; the 9 is over within its frame).
            frames("the enter-car button beside the car", 120, [&] { return centre({hudEnterCar}).has_value(); });
            press({hudEnterCar}, "enter-car button", "the walk back to the car", [] { return true; });
            frames("the player seated again", 900, [&] { return seated() && driver->carState().carState == 0; });
            pedal = savedOptionsTest ? pedal : centre({hudButton52, hudButton60});
            if (!pedal) fail("the HUD shows no accelerator in the second drive.");
            post((*pedal)[0], (*pedal)[1], WM_LBUTTONDOWN);
            frames("30 km/h in the second drive", 200, [&] { return car->getSpeed() > 30.f; });
            post((*pedal)[0], (*pedal)[1], WM_LBUTTONUP);
            step();
            const auto jumpSpeed = car->getSpeed();
            states.clear();
            last = 0;
            press({hudButton44, hudButton88, hudButton96}, "exit button", "the jump out of the car", [&] {
                const auto state = driver->carState().carState;
                if (state != last) states += (states.empty() ? "" : " ") + std::to_string(state);
                last = state;
                return !seated() && state == 0;
            });
            if (states != "10 11 0" || driver->getVehicle() || hud.drivingActive() || driver->isDead())
                fail("the exit at " + std::to_string(jumpSpeed) + " km/h went through the states " + states + '.');
            std::cout << smoke << ": the exit button at " << jumpSpeed << " km/h made the player jump out (states " << states
                      << ").\n" << std::flush;
            // Back on foot: the pause button for the quit below.
            steady = 0;
            frames("the HUD pause button after the drive", 600, pauseButtonUp);
        }
        // OG-702: main.cpp's writePrisonSave: the prison's script 48 runs in context 1, and the optional races 21
        // and 43 wait in the city. Whoever stands in the prison sees its film (CHudManager::retroEffect), and the
        // races are frozen without their checkpoints; back in the city they wait at them again.
        const auto prisonState = [&](const char* when, bool prison) {
            frames("the frames of the context", 20, [n = 0]() mutable { return ++n == 20; });
            auto& vm = session->host().scripts()->vm();
            auto& objects = session->scriptHost();
            const auto check = [&](bool good, const std::string& what) {
                if (!good) throw std::runtime_error(std::string(smoke) + ", " + when + ": " + what);
            };
            check(session->player()->context() == (prison ? 1 : 0), "the player is in the other context.");
            check(applicationHud->hud.retroEffectElement.isVisible() == prison &&
                      menu->menuHost().menuFXStack().widget(29)->isVisible() == prison && sessionFrameResult.drawn,
                  "the prison's film is not drawn, or is drawn in the city.");
            for (const uint32_t race : {21u, 43u}) {
                const auto checkpoint = objects.gameObjectByName(vm.peekCommand(race, 0)->text(1), false);
                check(vm.context(race) == 0 && vm.commandIndex(race) == 0 &&
                          vm.state(race) == (prison ? RetailScriptVm::State::frozen : RetailScriptVm::State::running) &&
                          checkpoint && objects.isEnabled(checkpoint) != prison,
                      "race script " + std::to_string(race) + " is not " + (prison ? "frozen." : "waiting."));
            }
            std::cout << smoke << ": " << when << ": context " << (prison ? 1 : 0) << ", the film is "
                      << (prison ? "drawn and the two races are frozen" : "gone and the two races wait") << ".\n"
                      << std::flush;
        };
        if (prisonTest) {
            prisonState("Continue in the prison", true);
            if (session->host().scripts()->vm().commandIndex(48) != 1)
                throw std::runtime_error("Prison smoke: script 48 does not wait at its first checkpoint.");
            if (focusPauseTest) { // OG-724
                away("the prison", AfterPause::pauseMenu);
                frames("the pause menu of the return", 200, [&] {
                    return menu->menuHost().depth() > 0 && menu->menuHost().currentStateName() == "Map";
                });
                frames("the Map input delay", 30, [n = 0]() mutable { return ++n == 20; });
                const auto back = menu->centreOf("btnBack");
                if (!back) throw std::runtime_error("Focus pause smoke: the pause menu has no btnBack.");
                tap(float(back->first), float(back->second), "the prison after the return", [&] {
                    return menu->menuHost().depth() == 0 && applicationHud->hud.isVisible();
                });
                frames("the HUD pause button", 200, [&] { return pauseButtonUp(); });
            }
        }
        const auto achievementGame = [&]() -> SessionInputSmoke {
            return {*session, *touch, window, applicationHud->hud, *menu, applicationWorld->soundManager(), machine,
                    applicationWorld->cameraManager(), step};
        };
        if (achievementTest) { // OG-581
            runSessionAchievementSmoke(achievementGame(), application->strings());
            steady = 0;
            frames("the HUD pause button", 600, pauseButtonUp);
        }
        const auto shownAt = frame;
        const auto tapMenu = [&](const char* name, const char* what, const std::function<bool()>& done) {
            const auto centre = menu->centreOf(name);
            if (!centre) throw std::runtime_error(std::string(smoke) + ": the in-game menu shows no " + name + '.');
            return tap(float(centre->first), float(centre->second), what, done);
        };
        const auto mapShown = [&] {
            auto& host = menu->menuHost();
            return host.depth() > 0 && host.currentStateName() == "Map";
        };
        // The pause: the HUD pause button is the MiniMap's touch region (CHudManager +0x88, VirtualButton 7).
        const auto region = applicationHud->hud.minimap().element.touchRegion;
        const auto mapAt = tap((region[0] + region[2]) / 2, (region[1] + region[3]) / 2,
                               "the Map state of GSInGameMenu", mapShown);
        if (application->drawAll() || applicationHud->hud.isVisible())
            throw std::runtime_error(std::string(smoke) + ": GSInGameMenu's push(\"Map\") left Application::"
                                     "SetDrawAll or the HUD shown.");
        // The world stands still under the menu: GS3DStuff::update does not run (GS3DStuff::lastTime keeps its
        // value) and the ScriptManager is paused, while Menus::Map::Update and the pause map draw every frame
        // (Menus::Map::OnEvent drops input for its first 250 ms).
        const auto frozen = session->lastTime();
        RetailPlayerObject* const player = session->player().get(); // not a share: the world owns it
        if (!player) throw std::runtime_error(std::string(smoke) + ": no PlayerTest under the in-game menu.");
        const auto position = player->getPosition();
        int32_t held = 0;
        frames("the Map input delay", 30, [&] { return ++held == 15; });
        if (session->lastTime() != frozen || player->getPosition() != position || !mapShown())
            throw std::runtime_error(std::string(smoke) + ": the world moved under GSInGameMenu (GS3DStuff::"
                                     "lastTime " + std::to_string(frozen) + " -> " +
                                     std::to_string(session->lastTime()) + ").");
        std::cout << smoke << ": Continue switched to GS3DStuff at update " << switchedAt
                  << ", the HUD pause button up from frame " << shownAt - 29 << " after " << dialogTaps
                  << " dialog taps; its release pushed GSInGameMenu "
                  << "and Menus::Map " << mapAt << " frames after its release; GS3DStuff::lastTime stayed "
                  << frozen << " for " << held << " frames under the menu.\n" << std::flush;
        if (missionStartTest) {
            // OG-481: the save runs scripts 18 and 19, each waiting on its first command, WaitCheckpoint
            // (writeMissionStartSave). IGMenu button 0 pushes ServiceMissions, whose GotFocus lists them
            // (ScriptManager::getAvailableMissionScripts 0x33fc01) and whose page 0 is the first; its
            // btnStartMission release (Widgets::Mission::OnEvent 0x2ed215) teleports the player onto the
            // checkpoint (PlayerTest::teleportTo 0x304895), sets GSInGameMenu::s_skipFadeIn and Mission +241
            // (ScriptManager::missionSkipFadeOut), pops to below the Map (popTo("Map", true, true)) and runs
            // ScriptManager::finishReviveAnims. GSInGameMenu's phase 2 then starts with no fade and pops, and the
            // resumed ScriptManager::update sees the player in the checkpoint: WaitCheckpoint ends and
            // MissionStart (opcode 65) starts the script's mission.
            const auto stateIs = [&](const char* name) {
                return [&, name] { return menu->menuHost().currentStateName() == name; };
            };
            auto& fx = menu->menuHost().menuFXStack();
            const auto listedAt = tapMenu("btnMenu0", "ServiceMissions", stateIs("ServiceMissions"));
            frames("the submenu settling", 30, [&, n = 0]() mutable { return ++n == 10; });
            auto* arrows = fx.widget(0x12);
            auto* missionWidget = fx.widget(6);
            if (!arrows || !missionWidget)
                throw std::runtime_error("Mission start smoke: ServiceMissions has no Arrows / Mission widget.");
            const auto listed = arrows->word(0x14);
            if (listed < 1)
                throw std::runtime_error("Mission start smoke: ServiceMissions lists no available mission script.");
            const auto stored = missionWidget->word(0x14); // Widgets::Mission +0x14: the Script (identity + 1)
            if (stored <= 0) throw std::runtime_error("Mission start smoke: Widgets::Mission holds no script.");
            const auto script = static_cast<uint32_t>(stored - 1);
            auto* scripts = session->host().scripts();
            auto* mission = session->host().mission();
            if (!scripts || !mission) throw std::runtime_error("Mission start smoke: no Script VM or Mission.");
            const auto* wait = scripts->vm().peekCommand(script, 0);
            if (!wait || wait->opcode != 64)
                throw std::runtime_error("Mission start smoke: the listed script does not wait on WaitCheckpoint.");
            const auto checkpoint = wait->text(1);
            const auto missionId = scripts->vm().missionId(script);
            const auto before = player->getPosition();
            std::cout << smoke << ": btnMenu0 showed ServiceMissions " << listedAt << " frames after its release; "
                      << "it lists " << listed << " available mission scripts, page 0 script " << script
                      << " (mission " << missionId << ", WaitCheckpoint " << checkpoint << ").\n" << std::flush;
            // The release: the teleport, the flags and the pop run inside MenuManager::update; the frames after
            // it run GSInGameMenu's phase 1 (the depth is back below its +0x10) and phase 2.
            bool skipFadeInSeen = false, skipFadeOutSeen = false;
            const auto startedAt = tapMenu("btnStartMission", "the world resumed by the mission start", [&] {
                skipFadeInSeen = skipFadeInSeen || application->menuStatics().skipFadeIn;
                skipFadeOutSeen = skipFadeOutSeen || mission->fields().skipFade;
                return menu->menuHost().depth() == application->menuStatics().additionMenuDepth &&
                       application->drawAll() && session->lastTime() != frozen;
            });
            const auto after = player->getPosition();
            if (after == before)
                throw std::runtime_error("Mission start smoke: PlayerTest::teleportTo did not move the player.");
            if (application->menuStatics().skipFadeIn)
                throw std::runtime_error("Mission start smoke: GSInGameMenu's phase 2 did not consume s_skipFadeIn.");
            if (!applicationHud->hud.isVisible())
                throw std::runtime_error("Mission start smoke: GSInGameMenu's phase 2 did not show the HUD again.");
            std::cout << smoke << ": btnStartMission resumed the world " << startedAt << " frames after its "
                      << "release (s_skipFadeIn " << (skipFadeInSeen ? "set" : "unseen") << ", Mission +241 "
                      << (skipFadeOutSeen || mission->fields().skipFade ? "set" : "unset")
                      << "); the player moved from (" << before[0] << ", " << before[1] << ", " << before[2]
                      << ") to (" << after[0] << ", " << after[1] << ", " << after[2] << ").\n" << std::flush;
            const auto beganAt = frames("MissionStart of the started script", 600, [&] {
                return scripts->vm().commandIndex(script) > 0 && mission->fields().currentMissionId == missionId;
            });
            std::cout << smoke << ": WaitCheckpoint ended and MissionStart started mission " << missionId
                      << " (Mission state " << mission->getState() << ", script " << script << " at command "
                      << scripts->vm().commandIndex(script) << ") " << beganAt << " frames after the resume.\n"
                      << std::flush;
            quitApplication();
            std::cout << smoke << ": ServiceMissions' btnStartMission started a listed mission.\n" << std::flush;
            return;
        }
        if (pauseResumeTest) {
            // OG-479: the pause submenus through the same touches: IGMenu button 0 (0x102d) pushes
            // ServiceMissions, button 2 (0x102f) InfoAchievements, button 1 OptionVolumes, whose button 1
            // switches to OptionControls and whose button 3 to OptionGameSettings (Options::Notify); each
            // btnBack (Menus::InGameMenu::Notify 0x2e7815) pops back to the Map. OptionGameSettings::LostFocus
            // saves Gangstar2.preferences into the smoke's fresh save directory.
            const auto stateIs = [&](const char* name) {
                return [&, name] { return menu->menuHost().currentStateName() == name; };
            };
            const auto submenu = [&](const char* button, const char* name) {
                const auto at = tapMenu(button, name, stateIs(name));
                frames("the submenu settling", 30, [&, n = 0]() mutable { return ++n == 10; });
                if (!stateIs(name)()) throw std::runtime_error(std::string(smoke) + ": " + name + " did not stay.");
                std::cout << smoke << ": " << button << " showed " << name << ' ' << at
                          << " frames after its release.\n" << std::flush;
            };
            const auto back = [&](const char* to) {
                const auto at = tapMenu("btnBack", to, stateIs(to));
                frames("the menu settling", 30, [&, n = 0]() mutable { return ++n == 10; });
                std::cout << smoke << ": btnBack returned to " << to << ' ' << at
                          << " frames after its release.\n" << std::flush;
            };
            const auto depth = menu->menuHost().depth();
            submenu("btnMenu0", "ServiceMissions");
            if (auto* arrows = menu->menuHost().menuFXStack().widget(0x12))
                std::cout << smoke << ": ServiceMissions lists " << arrows->word(0x14)
                          << " available mission scripts (Widgets::Arrows +0x14).\n" << std::flush;
            {
                // OG-481: Services button 3 switches to ServiceCorruption (Menus::Services::Notify 0x2eb5d9).
                // The smoke raises the wanted level to 2 through the K33 facade first (what Script opcode 96
                // SetWantedLevel stores) and the cash to 5000 (PlayerTest::setCash), so btnCorrupt
                // (Widgets::Corruption::OnEvent 0x2ed139 -> Menus::ServiceCorruption::Notify 0x2eb6a9) buys a
                // badge for 1500; level and cash are restored after.
                auto& facade = session->scriptHost();
                auto& revive = session->reviveHost();
                const auto levelSaved = facade.wantedLevel();
                const auto cashSaved = revive.playerCash();
                revive.setPlayerCash(5000);
                const auto cashBefore = revive.playerCash();
                const bool rich = revive.richAsCroesus();
                facade.setWantedLevel(2);
                facade.processWantedLevel();
                submenu("btnMenu3", "ServiceCorruption");
                auto* corruption = menu->menuHost().menuFXStack().widget(5);
                if (!corruption || corruption->word(0x14) != 2)
                    throw std::runtime_error("Pause smoke: ServiceCorruption::GotFocus did not show wanted level 2.");
                const bool affordable = rich || cashBefore > 1499;
                const auto boughtAt = tapMenu("btnCorrupt", "the corruption purchase", [&] {
                    return !affordable || facade.wantedLevel() == 1;
                });
                frames("the menu settling", 30, [&, n = 0]() mutable { return ++n == 10; });
                const auto levelAfter = facade.wantedLevel();
                const auto cashAfter = revive.playerCash();
                const auto expectedCash = affordable && !rich ? cashBefore - 1500 : cashBefore;
                if (levelAfter != (affordable ? 1 : 2) || corruption->word(0x14) != levelAfter ||
                    cashAfter != expectedCash)
                    throw std::runtime_error("Pause smoke: btnCorrupt left wanted level " +
                                             std::to_string(levelAfter) + " and cash " +
                                             std::to_string(cashAfter) + " (cash before " +
                                             std::to_string(cashBefore) + ").");
                std::cout << smoke << ": btnCorrupt " << (affordable ? "bought" : "could not buy")
                          << " a badge " << boughtAt << " frames after its release: wanted level 2 -> "
                          << levelAfter << ", cash " << cashBefore << " -> " << cashAfter << ".\n" << std::flush;
                facade.setWantedLevel(levelSaved);
                facade.processWantedLevel();
                revive.setPlayerCash(cashSaved);
            }
            {
                // OG-483: Services buttons 1 / 2 switch to ServiceWeaponShop and ServiceCarRental (Menus::
                // Services::Notify 0x2eb5d9). The smoke sets the cash to 10000 (PlayerTest::setCash) first.
                // ServiceWeaponShop::GotFocus 0x2e8f0d's SetPageCount fills page 0 (Refresh 0x2e7ac5); a
                // btnItem2 release (Widgets::Shop::OnEvent 0x2ed17d -> Notify 0x2eb921) asks the Confirm, whose
                // btnYes lets Update 0x2eb45d buy the beretta (WeaponManager::unlockWeapon(1) 0x331665, CHudManager::
                // switchWeapon, subCash(250)). ServiceCarRental's btnItem0 / btnYes rent the first
                // ./CarRentals.gmap car (Update 0x2eb12d: the Vehicle on the nearest free parked-car SpawnPoint,
                // PlayerTest::setLastUsedVehicle, Vehicle::rent(true), subCash) and pop to the Map
                // (popTo("Map", false, true)). The cash is restored after; the rented car stays in the world.
                auto& revive = session->reviveHost();
                auto& fx = menu->menuHost().menuFXStack();
                auto* weapons = session->weaponManager();
                if (!weapons) throw std::runtime_error("Pause smoke: no WeaponManager under the in-game menu.");
                const auto cashSaved = revive.playerCash();
                revive.setPlayerCash(10000);
                const bool rich = revive.richAsCroesus();
                const auto settle = [&] { frames("the menu settling", 30, [&, n = 0]() mutable { return ++n == 10; }); };
                submenu("btnMenu1", "ServiceWeaponShop");
                auto* shop = fx.widget(3);
                if (!shop || shop->word(0x14 + 0xc * 2) != 0x303f || shop->word(0x14 + 0xc * 2 + 8) != 7)
                    throw std::runtime_error("Pause smoke: ServiceWeaponShop::Refresh did not list a selectable "
                                             "beretta (text 0x303f, flags 7) as item 2.");
                auto* beretta = weapons->getWeaponInList(1);
                if (!beretta) throw std::runtime_error("Pause smoke: the WeaponManager lists no weapon 1.");
                const bool lockedBefore = beretta->isLocked();
                const auto ammoBefore = weapons->getAmmo(beretta->ammoType());
                const auto cashBefore = revive.playerCash();
                const auto askedAt = tapMenu("btnItem2", "the beretta's Confirm", stateIs("Confirm"));
                settle();
                const auto boughtAt = tapMenu("btnYes", "the beretta purchase", [&] {
                    return stateIs("ServiceWeaponShop")() && weapons->getAmmo(beretta->ammoType()) != ammoBefore;
                });
                settle();
                const auto ammoAfter = weapons->getAmmo(beretta->ammoType());
                const auto cashAfter = revive.playerCash();
                if (beretta->isLocked() || cashAfter != (rich ? cashBefore : cashBefore - 250))
                    throw std::runtime_error("Pause smoke: the beretta purchase left weapon 1 " +
                                             std::string(beretta->isLocked() ? "locked" : "unlocked") +
                                             " and cash " + std::to_string(cashAfter) + " (before " +
                                             std::to_string(cashBefore) + ").");
                std::cout << smoke << ": ServiceWeaponShop's btnItem2 asked the Confirm " << askedAt
                          << " frames after its release and btnYes bought the beretta " << boughtAt
                          << " frames after its: weapon 1 " << (lockedBefore ? "unlocked" : "was unlocked")
                          << ", ammo " << ammoBefore << " -> " << ammoAfter << ", cash " << cashBefore << " -> "
                          << cashAfter << ".\n" << std::flush;
                submenu("btnMenu2", "ServiceCarRental");
                if (fx.carRentals.empty() || shop->word(0x14) != fx.carRentals.front().textId ||
                    shop->word(0x14 + 8) != 7)
                    throw std::runtime_error("Pause smoke: ServiceCarRental did not list the first "
                                             "./CarRentals.gmap car as a selectable item 0.");
                const auto& offer = fx.carRentals.front();
                const auto rentCash = revive.playerCash();
                const auto previous = player->lastUsedVehicle;
                tapMenu("btnItem0", "the rental's Confirm", stateIs("Confirm"));
                settle();
                const auto rentedAt = tapMenu("btnYes", "the car rental", [&] {
                    return stateIs("Map")() && player->lastUsedVehicle != previous;
                });
                settle();
                auto* rented = dynamic_cast<RetailVehicle*>(
                    player->objectWords().object(player->lastUsedVehicle, "Pause smoke: the rented Vehicle"));
                const auto rentCashAfter = revive.playerCash();
                if (!rented || !(rented->aiFlags() & 0x10000u) || rented->cachedMetatype() != offer.metatype ||
                    rentCashAfter != (rich ? rentCash : rentCash - offer.price))
                    throw std::runtime_error("Pause smoke: the car rental left no rented Vehicle of metatype " +
                                             std::to_string(offer.metatype) + " (cash " +
                                             std::to_string(rentCashAfter) + ", before " +
                                             std::to_string(rentCash) + ").");
                const auto at = rented->getPosition();
                std::cout << smoke << ": ServiceCarRental's btnYes rented the " << offer.name << " (metatype "
                          << offer.metatype << ") " << rentedAt << " frames after its release: Vehicle::rent "
                          << "flag set at (" << at[0] << ", " << at[1] << ", " << at[2] << "), cash " << rentCash
                          << " -> " << rentCashAfter << ", back on the Map.\n" << std::flush;
                revive.setPlayerCash(cashSaved);
            }
            submenu("btnMenu2", "InfoAchievements");
            {
                // OG-481: the widgetAchievements timeline's getURL "FSCommand:UpdateAchievements" reaches
                // Menus::InfoAchievements::OnFSCommand 0x2e7a25 (GameSWF's fscommand callback,
                // RenderFX::FSCommand 0x3ec399, MenuFX::OnFSCommand 0x3eca89), which clears the state's +0x69
                // (Menus::Infos::Infos 0x2e7f0d set it) after Widgets::Achievements::Update.
                auto* infoAchievements = menu->menuHost().menuFXStack().getState("InfoAchievements");
                if (!infoAchievements) throw std::runtime_error("Pause smoke: no InfoAchievements state.");
                const auto at = frames("the UpdateAchievements fscommand", 600,
                                       [&] { return infoAchievements->byte(0x69) == 0; });
                std::cout << smoke << ": the UpdateAchievements fscommand reached "
                          << "Menus::InfoAchievements::OnFSCommand (+0x69 cleared) " << at
                          << " frames after the page settled.\n" << std::flush;
            }
            {
                // OG-481: the other Infos pages through the IGMenu buttons 1 / 2 / 3 (Menus::Infos::Notify
                // 0x2ea7f5 switchTo): InfoStatistics (its UpdateStatistics fscommand reaches
                // Menus::InfoStatistics::OnFSCommand 0x2e79d5), InfoHelp (Menus::InfoHelp::GotFocus 0x2e8a55's
                // SetPageCount notifies page 0: the first help entry, text 0x1062, icon "controle") and
                // InfoAbout (UpdateAbout reaches Menus::InfoAbout::OnFSCommand 0x2e7a75).
                auto& fx = menu->menuHost().menuFXStack();
                const auto fsCommandSeen = [&](const char* state, const char* command) {
                    auto* page = fx.getState(state);
                    if (!page) throw std::runtime_error(std::string("Pause smoke: no ") + state + " state.");
                    return frames((std::string("the ") + command + " fscommand").c_str(), 600,
                                  [&] { return page->byte(0x69) == 0; });
                };
                submenu("btnMenu1", "InfoStatistics");
                const auto statisticsAt = fsCommandSeen("InfoStatistics", "UpdateStatistics");
                auto* statistics = fx.widget(0xc);
                if (!statistics || statistics->word(0x60) < 1)
                    throw std::runtime_error("Pause smoke: Widgets::Statistics::Show listed no stat.");
                std::cout << smoke << ": InfoStatistics lists " << statistics->word(0x60) << " stats (Widgets::"
                          << "Statistics +0x60) and its UpdateStatistics fscommand reached "
                          << "Menus::InfoStatistics::OnFSCommand " << statisticsAt << " frames later.\n"
                          << std::flush;
                submenu("btnMenu2", "InfoHelp");
                auto* help = fx.widget(0xd);
                if (!help || help->word(0x14) != 0x1062)
                    throw std::runtime_error("Pause smoke: Menus::InfoHelp::Notify did not show help page 0 "
                                             "(Widgets::Help +0x14 0x1062).");
                std::cout << smoke << ": InfoHelp shows help text 0x" << std::hex << help->word(0x14) << std::dec
                          << " of " << RetailMenuState::infoHelpPages << " pages.\n" << std::flush;
                submenu("btnMenu3", "InfoAbout");
                const auto aboutAt = fsCommandSeen("InfoAbout", "UpdateAbout");
                std::cout << smoke << ": the UpdateAbout fscommand reached Menus::InfoAbout::OnFSCommand "
                          << aboutAt << " frames later.\n" << std::flush;
            }
            back("Map");
            submenu("btnMenu1", "OptionVolumes");
            submenu("btnMenu1", "OptionControls");
            submenu("btnMenu3", "OptionGameSettings");
            back("Map");
            if (menu->menuHost().depth() != depth)
                throw std::runtime_error("Pause smoke: the submenus did not return to the Map's depth.");
            // The Android Back key (Esc, Win32TouchInput -> Application::appKeyPressed / appKeyReleased): above
            // GSInGameMenu's root it is ProcessKeyEvent type 1, the btnBack touch (20, 313).
            const auto key = [&](WPARAM vk, const char* what, const std::function<bool()>& done) {
                touch->message(window, WM_KEYDOWN, vk, 0);
                for (int held = 0; held < 3; ++held) step();
                touch->message(window, WM_KEYUP, vk, 0);
                return frames(what, 200, done);
            };
            submenu("btnMenu2", "InfoAchievements");
            const auto escAt = key(VK_ESCAPE, "the Map after Esc", stateIs("Map"));
            frames("the menu settling", 30, [&, n = 0]() mutable { return ++n == 10; });
            std::cout << smoke << ": Esc (KEYCODE_BACK, ProcessKeyEvent type 1) returned from InfoAchievements "
                      << "to the Map " << escAt << " frames after its release.\n" << std::flush;
            if (!std::unique_ptr<IFileStream>(assets->openSavedFile(retailPreferencesFilename)))
                throw std::runtime_error("Pause smoke: OptionGameSettings::LostFocus saved no Gangstar2.preferences.");
            if (session->lastTime() != frozen || player->getPosition() != position)
                throw std::runtime_error("Pause smoke: the world moved under the pause submenus.");
            // btnBack: Menus::InGameMenu::Notify's pop of the Map, GSInGameMenu phase 2 (CHudManager::show,
            // the 350 ms fade), its popState: the dtor (ScriptManager::resume, CHudManager::unlock, the camera
            // inputs) and GS3DStuff::resume's setLastTime(getRealTime) restamp.
            const auto resumedAt = tapMenu("btnBack", "GS3DStuff resumed", [&] {
                return menu->menuHost().depth() == 0 && application->drawAll() && session->lastTime() != frozen;
            });
            if (!applicationHud->hud.isVisible())
                throw std::runtime_error("Pause smoke: GSInGameMenu's phase 2 did not show the HUD again.");
            // GS3DStuff::resume stamps lastTime with the device clock, so the first GS3DStuff::update after it
            // sees one frame, not the whole pause.
            const auto resumed = session->lastTime();
            if (resumed - frozen < 33u * static_cast<uint32_t>(held))
                throw std::runtime_error("Pause smoke: GS3DStuff::resume did not restamp lastTime.");
            frames("GS3DStuff updates after the resume", 30, [&] { return session->lastTime() >= resumed + 33u * 10; });
            // OG-479: the Android Menu key (the Applications key) under GS3DStuff is ProcessKeyEvent type 2,
            // the (33, 33) touch on the HUD pause button (the MiniMap); at GSInGameMenu's root the Back key is
            // type 3, the (66, 240) touch on IGMenu button 3 (Quit), whose Confirm btnNo keeps the game.
            const auto menuKeyAt = key(VK_APPS, "the Map after the Menu key", mapShown);
            frames("the Map input delay", 30, [&, n = 0]() mutable { return ++n == 15; });
            const auto rootEscAt = key(VK_ESCAPE, "the quit Confirm after Esc", stateIs("Confirm"));
            const auto noAt = tapMenu("btnNo", "the Map after btnNo", mapShown);
            frames("the menu settling", 60, [&, n = 0]() mutable { return ++n == 30; });
            // GSInGameMenu pushed the Map over a MenuManager state the game had up (iAdditionMenuDepth): the
            // resume pops back to that depth.
            const auto under = application->menuStatics().additionMenuDepth;
            const auto againAt = tapMenu("btnBack", "GS3DStuff resumed again", [&] {
                return menu->menuHost().depth() == under && application->drawAll();
            });
            std::cout << "Pause smoke: the Menu key (KEYCODE_MENU, ProcessKeyEvent type 2) pushed GSInGameMenu "
                      << menuKeyAt << " frames after its release; Esc at its root (type 3) showed the quit "
                      << "Confirm " << rootEscAt << " frames after its release; btnNo returned to the Map "
                      << noAt << " and btnBack resumed " << againAt << " frames after their releases.\n"
                      << std::flush;
            {
                // OG-483: the in-world shops. Shop::trigger(true) 0x305e29 (what the walking HUD's enter-shop
                // button runs through COnFootControlHandler::handleEnterShopPressed on the player's closest
                // shop; the smoke calls it on the world's first active weapon Shop, metatype 33) pushes
                // GSWeaponShopMenu, GSCarRentalMenu is pushed directly (below); whose ctor pushes Menus::InGameWeaponShop /
                // InGameCarRental (0.75 prices). Touches buy one item each: the health (after the smoke lowers
                // the player's health), and the first rental car, whose Update pops the menu stack
                // (popTo("Map", false, true) finds no Map) and with it the GS state (InGameCarRental::Hide's
                // StateMachine::popState). The weapon shop's btnBack (Menus::InGameMenu::Notify's pop ->
                // InGameWeaponShop::Hide 0x2e86dd) pops it the same way.
                auto* manager = session->loader().manager();
                if (!manager) throw std::runtime_error("Pause smoke: no GameObjectManager for the shops.");
                // The Continue save's player stands near an active weapon shop (list 0, +4 bit 1, which
                // Shop::trigger requires), but not inside its radius: PlayerTest +320 (closestShop) is NULL and
                // CWalkingHud's enter-shop button is hidden at this point (OG-483 review probe), so there is no
                // button to tap without moving the player; every car rental Shop is far away in list 1 (+4 bit 1 clear, so its
                // trigger does nothing). For the rental the smoke runs what Shop::trigger's metatype-31 case
                // pushes, StateMachine::pushState<GSCarRentalMenu> 0x305d35 (RetailApplicationStates).
                RetailShopObject* weaponShop = nullptr;
                for (int32_t list = 0; list < 3; ++list)
                    for (auto* entry = manager->lists().first(list); entry; entry = entry->next()) {
                        auto* shop = dynamic_cast<RetailShopObject*>(entry);
                        if (shop && shop->cachedMetatype() == 33 && (shop->flags() & 2u) && !weaponShop)
                            weaponShop = shop;
                    }
                if (!weaponShop) throw std::runtime_error("Pause smoke: the world has no active weapon shop.");
                auto& revive = session->reviveHost();
                auto& fx = menu->menuHost().menuFXStack();
                const auto cashSaved = revive.playerCash();
                revive.setPlayerCash(10000);
                const bool rich = revive.richAsCroesus();
                const auto settle = [&] { frames("the menu settling", 30, [&, n = 0]() mutable { return ++n == 10; }); };
                const auto worldBack = [&] {
                    return menu->menuHost().depth() == under && application->drawAll() &&
                           applicationHud->hud.isVisible();
                };
                player->setHealth(player->getMaxHealth() / 2);
                weaponShop->trigger(true);
                const auto weaponAt = frames("Menus::InGameWeaponShop", 200, stateIs("InGameWeaponShop"));
                settle();
                auto* shop = fx.widget(3);
                if (!shop || shop->word(0x14) != 0x3045 || shop->word(0x14 + 4) != 75 || shop->word(0x14 + 8) != 7)
                    throw std::runtime_error("Pause smoke: InGameWeaponShop did not list a selectable health "
                                             "item at 75 (100 * 0.75).");
                const auto cashBefore = revive.playerCash();
                tapMenu("btnItem0", "the health's Confirm", stateIs("Confirm"));
                settle();
                const auto healedAt = tapMenu("btnYes", "the health purchase", [&] {
                    return stateIs("InGameWeaponShop")() && player->getHealth() == player->getMaxHealth();
                });
                settle();
                const auto cashHealed = revive.playerCash();
                if (cashHealed != (rich ? cashBefore : cashBefore - 75))
                    throw std::runtime_error("Pause smoke: the health purchase left cash " +
                                             std::to_string(cashHealed) + " (before " + std::to_string(cashBefore) + ").");
                const auto leftAt = tapMenu("btnBack", "the world after InGameWeaponShop", worldBack);
                settle();
                std::cout << smoke << ": Shop::trigger of the weapon shop showed InGameWeaponShop " << weaponAt
                          << " frames later; btnItem0 / btnYes bought the health " << healedAt
                          << " frames after the release (health back to " << player->getHealth() << ", cash "
                          << cashBefore << " -> " << cashHealed << "), and btnBack popped GSWeaponShopMenu "
                          << leftAt << " frames after its release.\n" << std::flush;
                session->applicationStates().pushCarRentalMenu();
                const auto rentalAt = frames("Menus::InGameCarRental", 200, stateIs("InGameCarRental"));
                settle();
                if (fx.carRentals.empty() || shop->word(0x14) != fx.carRentals.front().textId ||
                    shop->word(0x14 + 8) != 7)
                    throw std::runtime_error("Pause smoke: InGameCarRental did not list the first "
                                             "./CarRentals.gmap car as a selectable item 0.");
                const auto& offer = fx.carRentals.front();
                const auto price = retailF2iz(static_cast<float>(offer.price) * 0.75f);
                const auto rentCash = revive.playerCash();
                const auto previous = player->lastUsedVehicle;
                tapMenu("btnItem0", "the in-game rental's Confirm", stateIs("Confirm"));
                settle();
                // popTo("Map", false, true) finds no Map: it pops every MenuManager state, the ones the game had
                // up below the shop (iAdditionMenuDepth) too.
                const auto rentedAt = tapMenu("btnYes", "the world after the in-game rental", [&] {
                    return menu->menuHost().depth() == 0 && application->drawAll() &&
                           applicationHud->hud.isVisible() && player->lastUsedVehicle != previous;
                });
                settle();
                auto* rented = dynamic_cast<RetailVehicle*>(
                    player->objectWords().object(player->lastUsedVehicle, "Pause smoke: the rented Vehicle"));
                const auto rentCashAfter = revive.playerCash();
                if (!rented || !(rented->aiFlags() & 0x10000u) || rentCashAfter != (rich ? rentCash : rentCash - price))
                    throw std::runtime_error("Pause smoke: the in-game rental left no rented Vehicle (cash " +
                                             std::to_string(rentCashAfter) + ", before " + std::to_string(rentCash) + ").");
                std::cout << smoke << ": pushState<GSCarRentalMenu> showed InGameCarRental " << rentalAt
                          << " frames later; btnItem0 / btnYes rented the " << offer.name << " for " << price
                          << " and returned to the world " << rentedAt << " frames after the release (cash "
                          << rentCash << " -> " << rentCashAfter << ").\n" << std::flush;
                revive.setPlayerCash(cashSaved);
            }
            quitApplication();
            std::cout << "Pause smoke: the HUD pause button, Menus::Map and btnBack paused and resumed the world.\n"
                      << std::flush;
            return;
        }
        // Quit: IGMenu button 3 (Menus::Map::Notify 0x2e78ad pushes Confirm), then btnYes (Confirm's yes
        // pops it with +0x6c set; Menus::Map::Update 0x2ebb31 reads it and runs the quit).
        const auto confirmAt = tapMenu("btnMenu3", "the Confirm dialog", [&] {
            return menu->menuHost().currentStateName() == "Confirm";
        });
        const auto quitAt = tapMenu("btnYes", "the quit to the main menu", [&] { return !applicationWorld; });
        if (!menu->canContinue())
            throw std::runtime_error("The quit to the main menu wrote no Gangstar2.sav (Menus::Map::Update's "
                                     "SaveGame::SampleAndSave).");
        if (applicationHud->hud.isVisible())
            throw std::runtime_error("The application HUD is still shown on the main menu.");
        menuFrames(30);
        if (!menu->centreOf("btnMain0"))
            throw std::runtime_error("The quit to the main menu did not show the main menu.");
        const auto saved = readSessionSave();
        std::cout << "Quit-to-menu smoke: btnMenu3 showed Confirm " << confirmAt << " frames after its release; "
                  << "btnYes ran Menus::Map::Update's quit " << quitAt << " frames after its release, saved "
                  << "Gangstar2.sav (" << saved.size() << " bytes), and GSMainMenu::ctor showed the main menu "
                  << "with Continue.\n" << std::flush;
        if (driveRadioTest) {
            quitApplication();
            std::cout << smoke << ": the player entered a car, drove, changed the station twice, left and quit to "
                      << "the main menu.\n" << std::flush;
            return;
        }
        if (prisonTest && (applicationHud->hud.retroEffectElement.isVisible() ||
                           menu->menuHost().menuFXStack().widget(29)->isVisible()))
            throw std::runtime_error("Prison smoke: the prison's film is drawn over the main menu.");
        // The second session in the same process: Continue over the save the quit wrote.
        sessionContinue(saved);
        session = &applicationWorld->session();
        const auto secondAt = runSession("GS3DStuff in the second session",
                                         [&] { return session->gameState() != nullptr; });
        if (!applicationHud->hud.isVisible())
            throw std::runtime_error("GS3DStuff::ctor did not show the application HUD in the second session.");
        std::cout << "Quit-to-menu smoke: the second session switched to GS3DStuff " << secondAt
                  << " updates after step 12, with the application HUD shown again.\n" << std::flush;
        if (achievementTest) checkSessionAchievementsKept(achievementGame()); // OG-581
        if (prisonTest) {
            // The smoke only chooses the story script; its own SwitchContext (opcodes 109 / 110) does the rest,
            // inside ScriptManager::update.
            prisonState("Continue after the quit", true);
            auto& vm = session->host().scripts()->vm();
            const auto story = [&](uint32_t from, uint32_t to, int32_t context, const char* what) {
                vm.rewind(from);
                vm.setState(from, RetailScriptVm::State::locked, RetailScriptVm::anyContext);
                vm.setState(to, RetailScriptVm::State::running, RetailScriptVm::anyContext);
                frames(what, 200, [&] { return session->player()->context() == context; });
            };
            story(48, 47, 0, "script 47's way out of the prison");
            prisonState("script 47 left the prison", false);
            story(47, 46, 1, "script 46's way into the prison");
            prisonState("script 46 entered the prison", true);
            quitApplication();
            std::cout << smoke << ": the prison was entered, left and continued while two races waited.\n"
                      << std::flush;
            return;
        }
        quitApplication();
        std::cout << "Quit-to-menu smoke: Continue, the in-game menu's quit to the main menu and Continue again "
                     "ran in one process.\n" << std::flush;
    }

    void retailOpeningSmoke()
    {
        // OG-284: the opening smoke's load start (New Game: the fresh save directory has no
        // Continue) over the application's RetailWorldSession, then Application::Update frames of 33 ms.
        // The first stop of _Draw (drawState: OG-288's composed Application::_Draw) and of _Update
        // (ApplicationWorld::update: the HUD updatables, EventManager, CHudManager, the session's
        // StateMachine::update, MenuManager::update) are each recorded; after a draw stop the frames run _Update only, so the
        // load's own stop is recorded too (diagnostic only: production never skips a draw). Any stop
        // fails the smoke.
        update(0);
        if (!applicationWorld) throw std::runtime_error("The New Game built no RetailWorldSession.");
        auto& session = applicationWorld->session();
        std::string drawStop, updateStop;
        int32_t updates = 0, switchedAt = -1, lastStep = -1;
        // OG-286b: the 3D frames drawn (SessionFrameRenderer digests by update).
        size_t sessionFrames = 0;
        std::optional<uint64_t> sessionFrame37;
        std::optional<std::pair<int32_t, uint64_t>> lastSessionFrame;
        bool drawing = true;
        const auto drawsBefore = application->loadingScreen().completedDraws();
        for (; updates < 400; ++updates) {
            bool switched = false;
            // OG-286b: the device clock advances with the 33 ms frames (getRealTime differences are what
            // GS3DStuff::update and the virtual timer read), so the session frames are reproducible.
            smokeClock.advance(33);
            try {
                switched = applicationWorld->update(33);
            } catch (const std::exception& error) {
                updateStop = error.what();
                break;
            }
            if (switched && switchedAt < 0) switchedAt = updates + 1;
            const auto step = session.loading().step();
            if (step != lastStep) {
                std::cout << "Retail session update " << updates + 1 << ": GSLoading step " << step
                          << ", percent " << session.loading().percent()
                          << (session.gameState() ? ", GS3DStuff" : "") << ".\n" << std::flush;
                lastStep = step;
            }
            if (drawing && !switched) {
                try {
                    drawState();
                    if (sessionFrameResult.drawn) {
                        ++sessionFrames;
                        lastSessionFrame = {updates + 1, sessionFrameResult.digest};
                        if (updates + 1 == 37) sessionFrame37 = sessionFrameResult.digest;
                        std::cout << "Retail session 3D frame at update " << updates + 1 << ": "
                                  << sessionFrameResult.batchDraws << " batch, "
                                  << sessionFrameResult.cityMeshDraws << " city mesh, "
                                  << sessionFrameResult.actorMeshDraws << " actor mesh, "
                                  << sessionFrameResult.actorSkinDraws << " actor skin, "
                                  << sessionFrameResult.vertexDraws << " vertex, "
                                  << sessionFrameResult.bulletTraceDraws << " bullet trace draws, ";
                        if (sessionFrameResult.actorParticleDraws)
                            std::cout << sessionFrameResult.actorParticleDraws << " actor particle draws, ";
                        std::cout << "digest 0x" << std::hex
                                  << sessionFrameResult.digest << std::dec << ".\n" << std::flush;
                    }
                } catch (const std::exception& error) {
                    drawStop = error.what();
                    drawing = false;
                    std::cout << "Retail session draw stop at update " << updates + 1 << ": " << drawStop
                              << "\n" << std::flush;
                }
            }
        }
        // OG-405: the natural actor frames. The pinned frames' actor nodes are culled by the original too (the
        // opening cinematic's SceneCameras look at the city about 45 to 50 km from the Player, which script 17
        // places only at update 685; SCENE_MANAGER.md "OG-405"). OG-407: the frames after the pinned ones
        // (updates 401 to 686, actor culling answered by isCulled as always) run on through script 94's handoff
        // to script 17 (update 587: the HUD's Cash::drawCash formatAmount and MiniMap / Map::draw, now drawn)
        // to the Player's placement. Recorded: the first frame whose drawAll renders actor nodes on its own (a
        // SpawnPoint car the cinematic pan reaches at update 481: its 4 wheels and its shadow), the first frame
        // with actor skin draws, and updates 685 and 686 (script 17's MoveTo(Marker_C2M0_P, Player) at 685).
        std::optional<std::pair<int32_t, SessionFrameRenderer::Result>> naturalActorFrame, naturalSkinFrame;
        std::map<int32_t, SessionFrameRenderer::Result> playerFrames;
        // OG-407: the HUD frames that draw the MiniMap (MiniMap::draw2d 0x32a0f9's Map::draw 0x328c49
        // image), by update: the HUD draw list's size and FNV-1a digest (every RetailHudCommand field, floats
        // by their bits).
        struct HudFrame {
            size_t commands = 0;
            uint64_t digest = 0;
        };
        std::map<int32_t, HudFrame> minimapFrames;
        const auto hudFrameOf = [](const RetailHudDrawList& list) {
            HudFrame frame{list.size(), 0xcbf29ce484222325ull};
            const auto mix = [&](uint64_t value, int bytes) {
                for (int i = 0; i < bytes; ++i) {
                    frame.digest ^= (value >> (8 * i)) & 0xffu;
                    frame.digest *= 0x100000001b3ull;
                }
            };
            const auto bitsOf = [](float value) {
                uint32_t bits = 0;
                std::memcpy(&bits, &value, sizeof bits);
                return bits;
            };
            for (const auto& command : list) {
                mix(static_cast<uint8_t>(command.op), 1);
                for (const int32_t value : {command.frame, command.x, command.y, command.flags})
                    mix(static_cast<uint32_t>(value), 4);
                mix(command.tinted, 1);
                for (const uint32_t value : command.color) mix(value, 4);
                for (const int32_t value : command.clip) mix(static_cast<uint32_t>(value), 4);
                mix(command.transformed, 1);
                for (const float value : command.transform) mix(bitsOf(value), 4);
                mix(command.component, 2);
                for (const int32_t value : command.rectangle) mix(static_cast<uint32_t>(value), 4);
                mix(command.texture, 8);
            }
            return frame;
        };
        const auto printFrame = [](const char* what, int32_t update, const SessionFrameRenderer::Result& frame) {
            std::cout << "Retail session " << what << " at update " << update << ": " << frame.batchDraws
                      << " batch, " << frame.cityMeshDraws << " city mesh, " << frame.actorMeshDraws
                      << " actor mesh, " << frame.actorSkinDraws << " actor skin, " << frame.vertexDraws
                      << " vertex, " << frame.bulletTraceDraws << " bullet trace draws, digest 0x" << std::hex
                      << frame.digest << std::dec << ".\n" << std::flush;
        };
        if (drawing && drawStop.empty() && updateStop.empty()) {
            for (int32_t update = 401; update <= 686; ++update) {
                try {
                    smokeClock.advance(33);
                    if (applicationWorld->update(33))
                        throw std::logic_error("the update switched states");
                    drawState();
                } catch (const std::exception& error) {
                    drawStop = "update " + std::to_string(update) + " after the pinned frames: " + error.what();
                    break;
                }
                if (!sessionFrameResult.drawn) continue;
                const auto& hudDraw = applicationWorld->lastHudDraw();
                if (std::any_of(hudDraw.begin(), hudDraw.end(), [](const RetailHudCommand& command) {
                        return command.op == RetailHudCommand::Op::drawMapImage;
                    }))
                    minimapFrames[update] = hudFrameOf(hudDraw);
                if (!naturalActorFrame && (sessionFrameResult.actorMeshDraws || sessionFrameResult.actorSkinDraws))
                    naturalActorFrame = {update, sessionFrameResult};
                if (!naturalSkinFrame && sessionFrameResult.actorSkinDraws)
                    naturalSkinFrame = {update, sessionFrameResult};
                if (update >= 685) playerFrames[update] = sessionFrameResult;
            }
            if (naturalActorFrame)
                printFrame("natural actor frame", naturalActorFrame->first, naturalActorFrame->second);
            if (naturalSkinFrame)
                printFrame("natural actor skin frame", naturalSkinFrame->first, naturalSkinFrame->second);
            for (const auto& [update, frame] : playerFrames) printFrame("Player frame", update, frame);
            for (const auto& [update, frame] : minimapFrames)
                std::cout << "Retail session HUD MiniMap frame at update " << update << ": " << frame.commands
                          << " HUD draw commands, digest 0x" << std::hex << frame.digest << std::dec << ".\n"
                          << std::flush;
        }
        std::cout << "Retail session smoke: " << updates << " updates, GSLoading step "
                  << session.loading().step() << ", percent " << session.loading().percent()
                  << ", switched to GS3DStuff at update " << switchedAt << ", GSLoading draws completed "
                  << application->loadingScreen().completedDraws() - drawsBefore << ".\n"
                  << "Retail session draw stop: " << (drawStop.empty() ? std::string("none") : drawStop) << "\n"
                  << "Retail session update stop: " << (updateStop.empty() ? std::string("none") : updateStop)
                  << "\n" << std::flush;
        // The materials of the frames above, on the pipelines that drew them.
        if (sessionFrame && drawStop.empty() && updateStop.empty())
            verifyCityMaterialPixels(*sessionFrame, session.boundary().driver().fog);
        // OG-385: the quit sequence a WM_QUIT runs (quitApplication: Application::Quit's popState loop and
        // GS3DStuff::tearDown over the loaded session, MenuManager::tearDown, then the world's application
        // owners), after the recorded frames and before any recorded stop fails the smoke.
        const bool inGame = session.gameState() != nullptr;
        quitApplication();
        if (applicationWorld || menu)
            throw std::runtime_error("OG-385: the quit sequence left the world or the menu runtime.");
        std::cout << "Retail session quit: Application::Quit popped the session's states"
                  << (inGame ? " (GS3DStuff on top)" : "")
                  << " and tore the session down, then released the menu runtime and the world.\n"
                  << std::flush;
        if (!drawStop.empty() || !updateStop.empty())
            throw std::runtime_error("The retail session smoke stopped (see the recorded stops).");
        // OG-286b: the 3D frames (SessionFrameRenderer's command digests): the first frame with the
        // city mesh draws (update 37), the last frame and the count (updates 31 to 400 but the switch's 34).
        // OG-508: every 3D frame below is drawn through the CameraManager camera at the device screen's aspect
        // (569 / 320, GetScreenDimensions) where the earlier pins (OPENGANGSTAR_OG508_LEGACY_480) had 480 / 320's,
        // from load step 4's sorted compile stream (sWindowWidth 854 > 800: 110 batches, the OG-144 / OG-237
        // oracle's stream): the wider frustum moves each digest and brings the first actor frames into view
        // earlier.
        // OG-515: the runtime drawAll sorts too (sWindowWidth 854): CCustomSceneManager::drawAll 0x2d87a9 heapsorts
        // its solid and transparent lists, so a frame's city mesh, batch and actor draws come in SMaterial order
        // (actor entries through their word images, RetailWorldSessionBoundary::actorMaterialWords; the og515
        // drawAll sort oracle, port/build/reviews/OG-515/oracle). The command digests move where a frame holds two
        // or more sorted entries; the counts and updates do not. OPENGANGSTAR_OG515_UNSORTED_480=1 (diagnostic)
        // keeps the gate at 480 and restores OG-508's pins.
        const bool legacy480 = retailProcessDeviceScreen().legacy480;
        const bool unsorted480 = !legacy480 && retailOg515Unsorted480();
        const auto pin = [&](uint64_t legacy, uint64_t og508, uint64_t sorted) {
            return legacy480 ? legacy : unsorted480 ? og508 : sorted;
        };
        const uint64_t expectedSessionFrame37 =
            pin(0x109964b9a8b0e26bull, 0x3ec3ae3942740b22ull, 0x89baeaa01777872aull);
        const uint64_t expectedLastSessionFrame =
            pin(0x9b90eb437619d133ull, 0x10b09937e72340ebull, 0xb14d4d0a1323990full);
        constexpr size_t expectedSessionFrames = 369;
        std::cout << "Retail session 3D frames: " << sessionFrames << ", update 37 digest 0x" << std::hex
                  << sessionFrame37.value_or(0) << ", update "
                  << std::dec << (lastSessionFrame ? lastSessionFrame->first : 0) << " digest 0x" << std::hex
                  << (lastSessionFrame ? lastSessionFrame->second : 0) << std::dec << ".\n" << std::flush;
        if (sessionFrames != expectedSessionFrames || sessionFrame37 != expectedSessionFrame37 ||
            !lastSessionFrame || lastSessionFrame->first != 400 ||
            lastSessionFrame->second != expectedLastSessionFrame)
            throw std::runtime_error("The retail session's 3D frames differ from the pinned digests.");
        // OG-405: the first natural actor frame is update 481's (no actor draw in updates 401 to 480): 5 actor
        // mesh draws, no skin draw.
        const uint64_t expectedNaturalActorFrame =
            pin(0xd5fb6e8d1038d956ull, 0x3dd5f07403b298ebull, 0x53dcd41949853841ull);
        const int32_t expectedNaturalActorUpdate = legacy480 ? 481 : 485; // OG-508
        if (!naturalActorFrame || naturalActorFrame->first != expectedNaturalActorUpdate ||
            naturalActorFrame->second.actorMeshDraws != 5 || naturalActorFrame->second.actorSkinDraws ||
            naturalActorFrame->second.digest != expectedNaturalActorFrame)
            throw std::runtime_error("The retail session's first natural actor frame is not update " +
                                     std::to_string(expectedNaturalActorUpdate) +
                                     "'s pinned frame (5 actor mesh draws).");
        // OG-407: the first natural actor skin frame (the SpawnPoint car's CSkinnedMeshSceneNode body enters the
        // pan's frustum at update 665) and the Player frames after script 17's MoveTo(Marker_C2M0_P, Player) at
        // update 685: at 685 the Player's skin and char_juan render (2 skin draws) while its shadow-mesh keeps
        // the origin's absolute matrix and is culled; at 686 its shadow and the rest of its nodes render too
        // (SCENE_MANAGER.md "OG-405" / "OG-407"). These natural frames draw actor mesh and skin records through
        // the session's frame, which the retired OG-286c actor probe frame used to force.
        // OG-508: on the device screen's wider frustum the SpawnPoint car's body is in view at update 597, with 5
        // actor mesh draws.
        const uint64_t expectedNaturalSkinFrame =
            pin(0xf791145775232acbull, 0xdfcdb32f18dade70ull, 0x1e08530b9a084980ull);
        const int32_t expectedNaturalSkinUpdate = legacy480 ? 665 : 597;
        const size_t expectedNaturalSkinMeshDraws = legacy480 ? 10 : 5;
        if (!naturalSkinFrame || naturalSkinFrame->first != expectedNaturalSkinUpdate ||
            naturalSkinFrame->second.actorMeshDraws != expectedNaturalSkinMeshDraws ||
            naturalSkinFrame->second.actorSkinDraws != 1 ||
            naturalSkinFrame->second.digest != expectedNaturalSkinFrame)
            throw std::runtime_error("The retail session's first natural actor skin frame is not update " +
                                     std::to_string(expectedNaturalSkinUpdate) + "'s pinned frame (" +
                                     std::to_string(expectedNaturalSkinMeshDraws) +
                                     " actor mesh draws, 1 actor skin draw).");
        struct PlayerFrame {
            int32_t update;
            size_t actorMeshDraws, actorSkinDraws;
            uint64_t digest;
        };
        // OG-535: the sorted Player frames order char_all / gloweffects / car_texture by their load-order texture
        // identities (RetailTextureIdentities); OPENGANGSTAR_OG535_FIRST_SORT_IDENTITIES=1 restores OG-515's.
        const auto og535 = [](uint64_t firstSort, uint64_t loadOrder) {
            return retailOg535FirstSortIdentities() ? firstSort : loadOrder;
        };
        const std::array<PlayerFrame, 2> expectedPlayerFrames{
            {{685, 4, 2, pin(0x8f4db23eb01bff63ull, 0xf48149df1c46641full,
                             og535(0xbb9f7e8d1d0c4ad2ull, 0x155f14b6dde9575eull))},
             {686, 11, 2, pin(0x2ffb734b5d9ebf27ull, 0x13dd2bde9b2ea6cbull,
                              og535(0x47dd3fec48d69625ull, 0x38d7e961ed687bebull))}}};
        for (const auto& expected : expectedPlayerFrames) {
            const auto found = playerFrames.find(expected.update);
            if (found == playerFrames.end() || found->second.actorMeshDraws != expected.actorMeshDraws ||
                found->second.actorSkinDraws != expected.actorSkinDraws ||
                found->second.digest != expected.digest)
                throw std::runtime_error("The retail session's Player frame at update " +
                                         std::to_string(expected.update) + " differs from its pinned frame.");
        }
        // OG-407: the one HUD frame with the MiniMap in updates 401 to 686 is update 587's (script 94's
        // UnlockScript(17) frame, between the cinematics; the fade covers it on screen): its Cash::drawCash
        // formats through the application's StringManager and its MiniMap::draw2d draws Map::draw's image.
        constexpr uint64_t expectedMinimapHud = 0x2510b75b690d3d5aull;
        if (minimapFrames.size() != 1 || minimapFrames.begin()->first != 587 ||
            minimapFrames.begin()->second.commands != 18 ||
            minimapFrames.begin()->second.digest != expectedMinimapHud)
            throw std::runtime_error("The retail session's HUD MiniMap frames are not update 587's pinned frame "
                                     "(18 HUD draw commands).");
    }

    void run()
    {
        if (const char* soak = focusPauseTest ? std::getenv("OPENGANGSTAR_OG724_SOAK") : nullptr;
            soak && sscanf_s(soak, "%u:%u:%u", &awaySeed, &awayFrames, &awayOther) < 2)
            throw std::runtime_error("OPENGANGSTAR_OG724_SOAK is <seed>:<frames>[:1].");
        awayRandom.seed(awaySeed + 724);
        update(logoDuration);
        if (focusPauseTest) startupAwaySmoke();
        menu = std::make_unique<MenuRuntime>(*assets, splash->exports, application->strings(),
                                             &*applicationSound);
        application->bindMenu(&menu->menuManager(), &menu->menuHost()); // OG-319: MenuManager::getInstance
        menu->bindPreferences(&application->preferences()); // OG-395: Widgets::Volumes::OnEvent's save tail
        menu->bindPreferenceTarget(&application->preferences()); // OG-479: Controls / Show Tutorials stores
        menu->advance(1000.0 / 30);
        drawMainMenu("main");
        // A frame without a swapchain image (OG-648) is not drawn, and this one is shown only once: a run that dumps its
        // picture draws it again.
        for (int again = 0; picture.dumps && !vk.frameDrawn && again < 8; ++again) drawMainMenu("main");
        std::cout << "Presented the GameSWF menu through Vulkan.\n" << std::flush;
        if (focusPauseTest)
            for (int kind = 0; kind < 6; ++kind) {
                away("the main menu", AfterPause::same);
                menuFrames(5);
            }
        if (openingSmokeTest && sessionContinueTest && !continueFallbackTest) {
            // OG-474: the session's Continue over the save directory's Gangstar2.sav: the one the session wrote itself
            // in an earlier --opening-smoke-test run (Mission::start's SaveGame::SampleAndSave
            // through the session's RetailWorldSave), or the game data's shipped save that main.cpp copied there.
            sessionContinue(readSessionSave());
            quitApplication();
            std::cout << "Session Continue smoke: Continue restored the save directory's Gangstar2.sav through "
                         "ScriptManager::loadGame(false).\n" << std::flush;
            return;
        }
        if (openingSmokeTest && sessionContinueTest && continueFallbackTest) {
            continueFallbackSmoke();
            return;
        }
        if (savedOptionsTest) {
            // OG-647: a start over the Gangstar2.preferences main.cpp wrote (steering 0x200000, throttle 0x1c0000,
            // tutorials off, volumes 30 / 40): the options are in force on the main menu, and in the world Continue
            // opens, whose driving IHud then shows the two slides and their exit / attack buttons, not the pedals.
            const auto inForce = [&](const RetailHud& hud, const RetailAudio* sound, const char* where) {
                const auto shown = retailDrivingHudShow(hud.drivingFlags(), std::nullopt);
                const auto shows = [&](uint16_t slot) {
                    return std::count(shown.components.begin(), shown.components.end(), slot) != 0;
                };
                const bool tutorials = application->scriptManagerTutorials().tutorialsEnabled();
                std::cout << "Saved-options smoke: " << where << ": steering 0x" << std::hex << hud.steeringMode()
                          << ", throttle 0x" << hud.throttleMode() << ", driving flags 0x" << hud.drivingFlags()
                          << std::dec << ", tutorials " << tutorials;
                if (sound) std::cout << ", volumes " << sound->effectsVolume() << " / " << sound->musicVolume();
                std::cout << ".\n" << std::flush;
                if (hud.steeringMode() != 0x200000 || hud.throttleMode() != 0x1c0000 || tutorials ||
                    !shows(hudSlide80) || !shows(hudSlide84) || !shows(hudButton88) || !shows(hudButton92) ||
                    shows(hudButton60) || shows(hudButton64) || shows(hudButton96) || shows(hudButton100) ||
                    shown.accelerometer ||
                    (sound && (std::abs(sound->effectsVolume() - 0.3f) > 1e-6f || std::abs(sound->musicVolume() - 0.4f) > 1e-6f)))
                    throw std::runtime_error(std::string("Saved-options smoke: the saved options are not in force in ") +
                                             where + '.');
            };
            inForce(applicationHud->hud, &menu->soundManager(), "the main menu");
            if (driveRadioTest) {
                sessionStateSmoke();
            } else {
                sessionContinue(readSessionSave());
                runSession("GS3DStuff", [&] { return applicationWorld->session().gameState() != nullptr; });
                inForce(applicationHud->hud, &applicationWorld->soundManager(), "the retail session");
                quitApplication();
            }
            return;
        }
        if (openingSmokeTest && (quitToMenuTest || pauseResumeTest || missionStartTest || driveRadioTest || skipAimTest || prisonTest)) {
            sessionStateSmoke();
            return;
        }
        if (openingSmokeTest && scriptCheck) { // OG-748
            sessionContinue(readSessionSave());
            auto& session = applicationWorld->session();
            auto request = *scriptCheck;
            request.started = sessionScriptRuns(session, request.script);
            runSession("GS3DStuff", [&] { return session.gameState() != nullptr; });
            // OG-746: an officer who pulls the player out of his car (Character::throwOutDriver's stopDriving(14): PlayerTest
            // +372 14, 15, 16). The case arrest-seated must see it.
            std::string thrown;
            int pullOuts = 0;
            int32_t lastState = 0;
            const auto watchPullOut = [&] {
                const auto player = session.player();
                const int32_t state = player ? player->carState().carState : 0;
                if (state == lastState) return;
                if (state >= RetailPlayerCarState::thrownOut) thrown += ' ' + std::to_string(state);
                if (lastState == RetailPlayerCarState::thrownDone && state == 0 && !player->getVehicle()) {
                    ++pullOuts;
                    std::cout << "Script check: the player was pulled out of the car (states" << thrown << ").\n" << std::flush;
                }
                if (state < RetailPlayerCarState::thrownOut) thrown.clear();
                lastState = state;
            };
            runSessionScriptCheck({session, *touch, window, applicationHud->hud, *menu, applicationWorld->soundManager(),
                                   machine, applicationWorld->cameraManager(), [&] {
                                       smokeClock.advance(33);
                                       updateWorld(33);
                                       if (!applicationWorld)
                                           throw std::runtime_error("Script check: the run quit to the main menu.");
                                       watchPullOut();
                                   }},
                                  request, [&](bool on) { skipSmokeDraws = !on; },
                                  [&] { return sessionFrameResult.digest; });
            if (request.variant == "arrest-seated" && !pullOuts)
                throw std::runtime_error("Script check: nobody pulled the player out of the car.");
            quitApplication();
            return;
        }
        if (openingSmokeTest && carDamageTest) { // OG-536
            sessionContinue(readSessionSave());
            auto& session = applicationWorld->session();
            runSession("GS3DStuff", [&] { return session.gameState() != nullptr; });
            runSessionCarDamageSmoke({session, *touch, window, applicationHud->hud, *menu, applicationWorld->soundManager(),
                                      machine, applicationWorld->cameraManager(), [&] {
                                          smokeClock.advance(33);
                                          updateWorld(33);
                                      }},
                                     *sessionFrame);
            quitApplication();
            return;
        }
        if (openingSmokeTest && (sessionKeysTest || menuKeysTest || focusPauseTest)) {
            sessionKeysSmoke();
            return;
        }
        if (openingSmokeTest) {
            retailOpeningSmoke();
            return;
        }
    }
};
}

void runSessionSmokes(const SessionSmokeOptions& options, const SessionSmokeLoop& loop)
{
    SessionSmokes(options, loop).run();
}
